package org.kobalt.android;

import android.content.ContentResolver;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.ActivityInfo;
import android.os.BatteryManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.text.format.DateFormat;
import android.view.WindowManager;
import android.util.Log;
import android.database.Cursor;
import android.database.ContentObserver;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.os.Build;
import android.view.View;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.KeyCharacterMap;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowInsetsAnimation;
import android.widget.Toast;
import org.qtproject.qt.android.bindings.QtActivity;
import java.io.File;
import java.io.InputStream;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ForkJoinPool;
import java.util.function.BiFunction;
import java.util.function.Function;

public class KobaltActivity extends QtActivity {
    private final ApkUpdate updates = new ApkUpdate(this);

    public String clockText() {
        return DateFormat.getTimeFormat(this).format(new Date());
    }

    public boolean updateWifiConnected() {
        android.net.ConnectivityManager manager = getSystemService(android.net.ConnectivityManager.class);
        android.net.NetworkCapabilities capabilities = manager.getNetworkCapabilities(manager.getActiveNetwork());
        return capabilities != null && capabilities.hasTransport(android.net.NetworkCapabilities.TRANSPORT_WIFI);
    }

    public void downloadUpdate(String url, String digest, long size, int version) {
        runOnUiThread(() -> updates.download(url, digest, size, version));
    }

    private static final int PICK_BOOK = 41;
    private static final int PICK_FOLDER = 42;
    private static final int PICK_RESOURCE_FOLDER = 50;
    private native void prepareDictionaries(String directory);
    private final ExecutorService importer = Executors.newSingleThreadExecutor();
    private final PickerDelivery picker = new PickerDelivery();
    private BooxDevice boox;
    private ScreenBrightness screenBrightness;
    private ScreenWarmth screenWarmth;
    private final ScreenWarmthLayer warmthLayer = new ScreenWarmthLayer();
    private volatile boolean warmthAvailable;
    private volatile boolean openingBookIntent;
    private boolean nativeLight;
    private volatile int systemBrightness = 50;
    private ContentObserver brightnessObserver;
    private final ExecutorService lightWriter = Executors.newSingleThreadExecutor();
    private BooxRefresh booxRefresh;
    private boolean resumed;
    private boolean presented, pageVisible;
    private int readingMinutes;
    private final Handler timeoutHandler = new Handler(Looper.getMainLooper());
    private final ReadingTimeout timeout = new ReadingTimeout(new ReadingTimeout.Window() {
        public long now() { return SystemClock.uptimeMillis(); }
        public void schedule(Runnable expiry, long delay) { timeoutHandler.postDelayed(expiry, delay); }
        public void cancel(Runnable expiry) { timeoutHandler.removeCallbacks(expiry); }
        public void keepScreenOn(boolean keep) {
            // Evaluation runs have their own permanent flag, including in the Library.
            if (getPackageName().equals("com.nicoverbruggen.kobalt.eval")) return;
            if (keep) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
    });
    private boolean reading = false, libraryDark = false;
    private boolean fullscreenPage;
    private boolean restoringLibrary;
    private volatile boolean readingGeometryReady = false;
    private volatile boolean libraryGeometryReady = false;
    private volatile long libraryContentSize;
    private int surfaceWidth, surfaceHeight;
    private int surfaceLeft, surfaceTop, surfaceRight, surfaceBottom, surfaceCorner;
    private int cameraLeft, cameraRight;
    private native void openBook(String path, long request, long generation, String sourceName);

    // Qt checks the generation again when its queued open reaches the reader.
    public boolean currentBookRequest(long generation) { return picker.current(generation); }
    public boolean finishBookRequest(long generation, boolean accept) {
        return picker.finishBook(generation, accept);
    }
    public boolean cancelPendingImport() { return picker.cancelImport(); }
    public void supersedeBookRequest() { picker.beginBook(); }
    private native boolean turnPage(int direction, int volumeKey);
    private int volumeButtons;
    public int volumeButtons() { return volumeButtons; }
    private native void folderChosen(String uri, String label);
    private native void surfaceResized(int width, int height, int left, int top, int right, int bottom, int corner,
                                       int cutoutLeft, int cutoutRight);
    private final HashSet<Integer> pageKeys = new HashSet<>();

    @Override public void setRequestedOrientation(int orientation) {
        // Framework orientation requests must not override the user's system policy.
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_FULL_USER);
    }

    private void updateReadingTimeout() {
        timeout.update(resumed, presented, pageVisible, readingMinutes);
    }

    public void setReadingTimeout(int minutes) {
        runOnUiThread(() -> { readingMinutes = minutes; updateReadingTimeout(); });
    }

    public void setReadingPageVisible(boolean visible) {
        runOnUiThread(() -> { pageVisible = visible; updateReadingTimeout(); });
    }

    // Fullscreen begins under the loader. Wait for the actual reader handoff.
    public void readerPresented() { presented = true; updateReadingTimeout(); }
    public void readerRetired() { presented = false; updateReadingTimeout(); }

    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        if (event.getActionMasked() != MotionEvent.ACTION_CANCEL) timeout.input();
        return super.dispatchTouchEvent(event);
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) timeout.input();
        return super.dispatchGenericMotionEvent(event);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        final boolean firstPress = event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0;
        if (firstPress) timeout.input();
        final int key = event.getKeyCode();
        final boolean next = key == KeyEvent.KEYCODE_VOLUME_DOWN || key == KeyEvent.KEYCODE_PAGE_DOWN;
        final boolean previous = key == KeyEvent.KEYCODE_VOLUME_UP || key == KeyEvent.KEYCODE_PAGE_UP;
        if (next || previous) {
            if (firstPress) {
                if (picker.ready() && turnPage(next ? 1 : -1, key == KeyEvent.KEYCODE_VOLUME_UP ? 1
                        : key == KeyEvent.KEYCODE_VOLUME_DOWN ? 2 : 0)) {
                    pageKeys.add(key);
                    return true;
                }
            } else if (pageKeys.contains(key)) {
                if (event.getAction() == KeyEvent.ACTION_UP) pageKeys.remove(key);
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    @Override public void onCreate(Bundle state) {
        // Qt can start its native thread in super.onCreate. Publish the launch intent and capabilities first.
        openingBookIntent = isBookIntent(getIntent());
        volumeButtons = (KeyCharacterMap.deviceHasKey(KeyEvent.KEYCODE_VOLUME_UP) ? 1 : 0)
            | (KeyCharacterMap.deviceHasKey(KeyEvent.KEYCODE_VOLUME_DOWN) ? 2 : 0);
        boox = new BooxDevice();
        nativeLight = boox.available();
        SharedPreferences brightness = getSharedPreferences("screen-brightness", MODE_PRIVATE);
        int savedBrightness;
        try { savedBrightness = brightness.getInt("level", -1); }
        catch (ClassCastException error) { savedBrightness = -1; }
        screenBrightness = new ScreenBrightness(savedBrightness, () -> systemBrightness,
                () -> runOnUiThread(this::applyScreenBrightness),
                level -> lightWriter.execute(() -> {
                    if (!brightness.edit().putInt("level", level).commit())
                        Log.w("KobaltBrightness", "Could not save screen brightness");
                }));
        if (!BooxDevice.isOnyx()) {
            SharedPreferences warmth = getSharedPreferences("screen-warmth", MODE_PRIVATE);
            int savedWarmth;
            try { savedWarmth = warmth.getInt("level", 0); }
            catch (ClassCastException error) { savedWarmth = 0; }
            screenWarmth = new ScreenWarmth(savedWarmth, () -> runOnUiThread(this::applyScreenWarmth),
                    level -> lightWriter.execute(() -> {
                        if (!warmth.edit().putInt("level", level).commit())
                            Log.w("KobaltWarmth", "Could not save screen warmth");
                    }));
        }
        booxRefresh = new BooxRefresh();
        super.onCreate(state);
        if (getPackageName().equals("com.nicoverbruggen.kobalt.eval"))
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        brightnessObserver = new ContentObserver(new Handler(Looper.getMainLooper())) {
            @Override public void onChange(boolean selfChange) { readSystemBrightness(); }
        };
        getContentResolver().registerContentObserver(
                Settings.System.getUriFor(Settings.System.SCREEN_BRIGHTNESS), false, brightnessObserver);
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_FULL_USER);
        View decor = getWindow().getDecorView();
        if (screenWarmth != null)
            decor.getViewTreeObserver().addOnGlobalLayoutListener(this::applyScreenWarmth);
        HashSet<WindowInsetsAnimation> barAnimations = new HashSet<>();
        if (Build.VERSION.SDK_INT >= 30) {
            decor.setWindowInsetsAnimationCallback(new WindowInsetsAnimation.Callback(
                    WindowInsetsAnimation.Callback.DISPATCH_MODE_CONTINUE_ON_SUBTREE) {
                @Override public void onPrepare(WindowInsetsAnimation animation) {
                    if ((animation.getTypeMask() & WindowInsets.Type.systemBars()) != 0) {
                        barAnimations.add(animation);
                        readingGeometryReady = false;
                        libraryGeometryReady = false;
                    }
                }
                @Override public WindowInsets onProgress(WindowInsets insets, List<WindowInsetsAnimation> running) {
                    return insets;
                }
                @Override public void onEnd(WindowInsetsAnimation animation) {
                    if (barAnimations.remove(animation) && barAnimations.isEmpty() && restoringLibrary)
                        decor.requestApplyInsets();
                }
            });
        }
        // Publish readiness only after Android has laid out the final insets.
        // Qt reads this snapshot from its own GUI thread.
        decor.getViewTreeObserver().addOnPreDrawListener(() -> {
            // Qt may still have the launch orientation's fullscreen dimensions.
            // Publish actual activity bounds once ready and whenever they change.
            final int width = decor.getWidth(), height = decor.getHeight();
            if (booxRefresh != null) booxRefresh.publish(decor, resumed && hasWindowFocus());
            if (Build.VERSION.SDK_INT < 30 && reading) {
                // Qt can reapply LAYOUT_STABLE after the first fullscreen frame.
                // Do not reflow an accepted page turn around the hidden bars.
                int flags = decor.getSystemUiVisibility();
                int corrected = legacyReadingFlags(flags);
                if (corrected != flags) {
                    readingGeometryReady = false;
                    decor.setSystemUiVisibility(corrected);
                    decor.requestApplyInsets();
                    return true;
                }
            }
            WindowInsets insets = decor.getRootWindowInsets();
            boolean hidden = false;
            boolean libraryBarsVisible = false;
            int left = 0, top = 0, right = 0, bottom = 0, corner = 0;
            int cutoutLeft = 0, cutoutRight = 0;
            if (insets != null) {
                // Android 12 reports rounded screen corners; footer text keeps clear of them.
                if (Build.VERSION.SDK_INT >= 31) {
                    for (int position : new int[] {android.view.RoundedCorner.POSITION_TOP_LEFT,
                            android.view.RoundedCorner.POSITION_TOP_RIGHT, android.view.RoundedCorner.POSITION_BOTTOM_LEFT,
                            android.view.RoundedCorner.POSITION_BOTTOM_RIGHT}) {
                        android.view.RoundedCorner rounded = insets.getRoundedCorner(position);
                        if (rounded != null) corner = Math.max(corner, rounded.getRadius());
                    }
                }
                // A combined visibility query is false as soon as either bar hides.
                if (Build.VERSION.SDK_INT >= 30) {
                    hidden = !insets.isVisible(WindowInsets.Type.statusBars())
                        && !insets.isVisible(WindowInsets.Type.navigationBars());
                } else {
                    android.view.DisplayCutout cutout = insets.getDisplayCutout();
                    hidden = insets.getSystemWindowInsetTop() <= (cutout == null ? 0 : cutout.getSafeInsetTop())
                        && insets.getSystemWindowInsetBottom() <= (cutout == null ? 0 : cutout.getSafeInsetBottom());
                }
                // BOOX gesture navigation can keep the navigation bar hidden even
                // after show(systemBars()). Wait for the status bar and use the
                // actual navigation inset, which can legitimately be zero.
                libraryBarsVisible = Build.VERSION.SDK_INT >= 30
                    ? insets.isVisible(WindowInsets.Type.statusBars()) : !hidden;
                if (Build.VERSION.SDK_INT >= 30) {
                    if (restoringLibrary && barAnimations.isEmpty() && !insets.isVisible(WindowInsets.Type.ime()))
                        restoreLibraryBars(insets, decor);
                    android.graphics.Insets safe = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                    left = safe.left; top = safe.top; right = safe.right; bottom = safe.bottom;
                    // Only the fullscreen reader can place controls beside a top cutout.
                    android.view.DisplayCutout cutout = insets.getDisplayCutout();
                    if (reading && hidden && width < height && left == 0 && right == 0
                            && cutout != null && top > 0 && top == cutout.getSafeInsetTop()
                            && insets.getInsets(WindowInsets.Type.systemBars()).top == 0
                            && cutout.getWaterfallInsets().top == 0) {
                        android.graphics.Rect bounds = cutout.getBoundingRectTop();
                        if (!bounds.isEmpty() && bounds.bottom <= top) {
                            cutoutLeft = bounds.left;
                            cutoutRight = bounds.right;
                        }
                    }
                } else {
                    left = insets.getSystemWindowInsetLeft(); top = insets.getSystemWindowInsetTop();
                    right = insets.getSystemWindowInsetRight(); bottom = insets.getSystemWindowInsetBottom();
                    android.view.DisplayCutout cutout = insets.getDisplayCutout();
                    if (cutout != null) {
                        left = Math.max(left, cutout.getSafeInsetLeft());
                        top = Math.max(top, cutout.getSafeInsetTop());
                        right = Math.max(right, cutout.getSafeInsetRight());
                        bottom = Math.max(bottom, cutout.getSafeInsetBottom());
                    }
                }
            }
            // The navigation bar can appear before the keyboard and outlast it,
            // even if the editor opens and closes between two draws. Only ignore
            // that bar over an already fullscreen page, never on a new surface.
            final boolean samePage = reading && width == surfaceWidth && height == surfaceHeight;
            final boolean keyboardOverBook = Build.VERSION.SDK_INT >= 30 && samePage && insets != null
                && (insets.isVisible(WindowInsets.Type.ime())
                    || (fullscreenPage && !hidden && !libraryBarsVisible && !isInMultiWindowMode()));
            if (!keyboardOverBook) fullscreenPage = reading && hidden;
            if (picker.ready() && !keyboardOverBook && width > 0 && height > 0 && (width != surfaceWidth || height != surfaceHeight
                    || left != surfaceLeft || top != surfaceTop || right != surfaceRight || bottom != surfaceBottom
                    || corner != surfaceCorner || cameraLeft != cutoutLeft || cameraRight != cutoutRight)) {
                surfaceWidth = width; surfaceHeight = height;
                surfaceLeft = left; surfaceTop = top; surfaceRight = right; surfaceBottom = bottom; surfaceCorner = corner;
                cameraLeft = cutoutLeft; cameraRight = cutoutRight;
                surfaceResized(width, height, left, top, right, bottom, corner, cutoutLeft, cutoutRight);
            }
            readingGeometryReady = reading && hidden && barAnimations.isEmpty();
            libraryGeometryReady = !reading && libraryBarsVisible && barAnimations.isEmpty();
            if (libraryGeometryReady) {
                libraryContentSize = ((long)Math.max(0, width - 2 * Math.max(left, right)) << 32)
                    | (Math.max(0, height - top - bottom) & 0xffffffffL);
            } else libraryContentSize = 0;
            return true;
        });
        immersive();
        receive(getIntent());
    }
    public boolean launchingBook() { return openingBookIntent; }
    private static boolean isBookIntent(Intent intent) {
        return intent != null && Intent.ACTION_VIEW.equals(intent.getAction());
    }
    @Override public void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        openingBookIntent = isBookIntent(intent);
        setIntent(intent);
        receive(intent);
    }
    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        timeout.focus(focus);
        if (!focus) { pageKeys.clear(); if (booxRefresh != null) booxRefresh.cancel(); }
        if (focus) {
            immersive();
            if (readerRefreshAvailable()) ForkJoinPool.commonPool().execute(BooxRefreshSettings::logFastMode);
            // Keep a focus target in touch mode. Otherwise Android can consume
            // the first Page Up/Down press just to establish keyboard focus.
            View content = findViewById(android.R.id.content);
            if (content != null) {
                content.setFocusableInTouchMode(true);
                if (!content.hasFocus()) content.requestFocus();
            }
        }
    }
    static int legacyReadingFlags(int flags) {
        int hidden = View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION;
        return (flags & hidden) == hidden ? flags & ~View.SYSTEM_UI_FLAG_LAYOUT_STABLE : flags;
    }

    private static final int LIGHT_BARS = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
            | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;

    static boolean libraryBarsNeedRestore(boolean bothVisible, int behavior, int appearance, boolean dark) {
        return !bothVisible || behavior == WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                || (appearance & LIGHT_BARS) != (dark ? 0 : LIGHT_BARS);
    }

    // Qt can reapply fullscreen or change icon contrast during rotation.
    // Retry once after layout. Never wait for a gesture bar to become visible.
    private void restoreLibraryBars(WindowInsets insets, View decor) {
        WindowInsetsController controller = getWindow().getInsetsController();
        if (controller == null) return;
        restoringLibrary = false;
        boolean bothVisible = insets.isVisible(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
        if (libraryBarsNeedRestore(bothVisible, controller.getSystemBarsBehavior(),
                controller.getSystemBarsAppearance(), libraryDark)) {
            showLibraryBars(controller);
            decor.requestApplyInsets();
        }
    }

    private void showLibraryBars(WindowInsetsController controller) {
        controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_DEFAULT);
        controller.show(WindowInsets.Type.systemBars());
        controller.setSystemBarsAppearance(libraryDark ? 0 : LIGHT_BARS, LIGHT_BARS);
    }

    private void immersive() {
        applyScreenBrightness();
        applyScreenWarmth();
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                if (reading) {
                    controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                    controller.hide(WindowInsets.Type.systemBars());
                } else showLibraryBars(controller);
            }
        } else {
            // LAYOUT_STABLE retains bar insets even after the bars hide on Android 9/10.
            // The opening handoff needs the actual hidden-bar insets, so use it only in the Library.
            getWindow().getDecorView().setSystemUiVisibility(reading ? View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                : View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | (libraryDark ? 0 : View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR));
        }
    }
    public void readerLibraryDark(boolean dark) {
        runOnUiThread(() -> { libraryDark = dark; if (!reading) immersive(); });
    }
    public void showStartup() { setReadingMode(false); }
    public void showReading() { setReadingMode(true); }
    private void setReadingMode(boolean active) {
        runOnUiThread(() -> {
            readingGeometryReady = false;
            libraryGeometryReady = false;
            restoringLibrary = !active && reading && Build.VERSION.SDK_INT >= 30;
            reading = active;
            immersive();
            if (restoringLibrary) getWindow().getDecorView().requestApplyInsets();
        });
    }
    public boolean readerGeometryReady() { return readingGeometryReady; }
    public boolean libraryGeometryReady() { return libraryGeometryReady; }
    public long libraryContentSize() { return libraryContentSize; }
    // Called only after Qt has loaded the native library and connected its UI.
    public int readerBattery() {
        Intent battery = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (battery == null) return -1;
        int level = battery.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
        int scale = battery.getIntExtra(BatteryManager.EXTRA_SCALE, -1);
        if (level < 0 || scale <= 0) return -1;
        int percent = Math.min(100, level * 100 / scale);
        return percent + (battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0 ? 256 : 0);
    }
    @Override protected void onResume() {
        super.onResume();
        readSystemBrightness();
        applyScreenBrightness();
        applyScreenWarmth();
        resumed = true;
        updateReadingTimeout();
        KosyncWork.setActive(this, true);
    }
    @Override protected void onPause() {
        resumed = false;
        updateReadingTimeout();
        KosyncWork.setActive(this, false);
        if (booxRefresh != null) booxRefresh.cancel();
        super.onPause();
    }
    public boolean shouldOfferBooxRefresh() {
        return readerRefreshAvailable() && BooxRefreshSettings.shouldOffer(getApplicationContext());
    }
    public void booxRefreshOfferShown() {
        BooxRefreshSettings.offerShown(getApplicationContext());
    }
    public void applyBooxRefreshSettings(String failure) {
        ForkJoinPool.commonPool().execute(() -> {
            // Some firmware stops the process immediately when the profile changes.
            if (readerRefreshAvailable() && BooxRefreshSettings.apply(getApplicationContext()))
                runOnUiThread(this::exitReader);
            else
                toast(failure);
        });
    }
    public boolean readerRefreshAvailable() { return booxRefresh != null && booxRefresh.available(); }
    public boolean readerPrepareRefresh(int[] regions, long cleanRequest) {
        return booxRefresh != null && booxRefresh.prepare(regions, cleanRequest);
    }
    private void applyScreenBrightness() {
        if (nativeLight || screenBrightness == null) return;
        WindowManager.LayoutParams attributes = getWindow().getAttributes();
        attributes.screenBrightness = reading ? screenBrightness.override() : -1.0f;
        getWindow().setAttributes(attributes);
    }
    private void applyScreenWarmth() {
        if (screenWarmth == null || isDestroyed()) return;
        warmthAvailable = warmthLayer.apply(getWindow().getDecorView(),
                reading ? screenWarmth.level() : 0);
    }

    private void readSystemBrightness() {
        systemBrightness = Math.round(Settings.System.getInt(getContentResolver(),
                Settings.System.SCREEN_BRIGHTNESS, 128) * 100.0f / 255);
    }
    public boolean readerLightAvailable() { return nativeLight ? boox.available() : screenBrightness != null; }
    public int readerLight(int operation, int type, int value) {
        if (nativeLight) {
            if (operation == 3) return 0;
            if (operation == 6 && type == ScreenWarmth.TYPE)
                return boox.light(0, type, 0) >= 0 ? 1 : -1;
            return boox.light(operation, type, value);
        }
        if (type == ScreenWarmth.TYPE) {
            // A view can be replaced between a gesture's preview and its cancellation.
            if (screenWarmth == null || (!warmthAvailable && (operation == 0 || operation == 1)))
                return -1;
            return screenWarmth.light(operation, value);
        }
        return screenBrightness == null ? -1 : screenBrightness.light(operation, type, value);
    }
    public int readerDensity() { return getResources().getDisplayMetrics().densityDpi; }
    public void readerReady() {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            showStartup();
            picker.markReady();
        });
    }
    public void chooseBook() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        // Providers can report FB2 as generic binary or XML. LibraryFiles
        // checks the filename and supported MIME fallbacks after selection.
        try { startActivityForResult(intent, PICK_BOOK); }
        catch (android.content.ActivityNotFoundException error) { toast("No document picker is installed."); }
    }
    public void chooseFolder() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        try { startActivityForResult(intent, PICK_FOLDER); }
        catch (android.content.ActivityNotFoundException error) { toast("No folder picker is installed."); }
    }
    private void releaseUnusedResourceGrant(String uri) {
        if (uri == null || uri.isEmpty()) return;
        android.content.SharedPreferences settings = getSharedPreferences("user-folders", MODE_PRIVATE);
        for (String kind : UserFolders.KINDS)
            if (uri.equals(settings.getString(kind, ""))) return;
        java.util.Set<String> owned = new java.util.HashSet<>(settings.getStringSet("owned-grants", java.util.Collections.emptySet()));
        if (!owned.remove(uri)) return; // A pre-existing Library grant is not ours to release.
        try { getContentResolver().releasePersistableUriPermission(Uri.parse(uri), Intent.FLAG_GRANT_READ_URI_PERMISSION); }
        catch (SecurityException ignored) { }
        settings.edit().putStringSet("owned-grants", owned).apply();
    }
    public void chooseResourceFolder(int kind, boolean clear) {
        if (kind < 0 || kind >= UserFolders.KINDS.length) return;
        String key = UserFolders.KINDS[kind];
        if (clear) {
            android.content.SharedPreferences settings = getSharedPreferences("user-folders", MODE_PRIVATE);
            String old = settings.getString(key, "");
            settings.edit().remove(key).remove(key + "-label").apply();
            releaseUnusedResourceGrant(old);
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        String old = getSharedPreferences("user-folders", MODE_PRIVATE).getString(key, "");
        if (!old.isEmpty()) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, Uri.parse(old));
        try { startActivityForResult(intent, PICK_RESOURCE_FOLDER + kind); }
        catch (android.content.ActivityNotFoundException error) { toast("No folder picker is installed."); }
    }
    public String resourceFolderLabel(int kind) {
        if (kind < 0 || kind >= UserFolders.KINDS.length) return "";
        return getSharedPreferences("user-folders", MODE_PRIVATE).getString(UserFolders.KINDS[kind] + "-label", "");
    }
    static java.util.List<UserFolders.Entry> listResourceFolder(Cursor cursor, Function<String, String> documentUri,
            BiFunction<Cursor, String, Object> extra) throws java.io.IOException {
        if (!completeListing(cursor, extra)) throw new java.io.IOException("Cannot read the selected folder");
        ArrayList<UserFolders.Entry> entries = new ArrayList<>();
        while (entries.size() < 2049 && cursor.moveToNext()) entries.add(new UserFolders.Entry(cursor.getString(0),
                documentUri.apply(cursor.getString(1)), DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2)),
                cursor.isNull(3) ? -1 : cursor.getLong(3), cursor.isNull(4) ? 0 : cursor.getLong(4)));
        return entries;
    }

    private static Object folderExtra(Cursor cursor, String key) {
        Bundle extras = cursor.getExtras();
        return DocumentsContract.EXTRA_LOADING.equals(key) ? extras.getBoolean(key) : extras.getString(key);
    }

    private static boolean completeListing(Cursor cursor, BiFunction<Cursor, String, Object> extra) {
        return cursor != null && !Boolean.TRUE.equals(extra.apply(cursor, DocumentsContract.EXTRA_LOADING))
                && extra.apply(cursor, DocumentsContract.EXTRA_ERROR) == null;
    }

    // Called on the reader opening worker after the previous reader has retired.
    public boolean refreshUserFolders() {
        boolean fontsChanged = false;
        UserFolders folders = new UserFolders(new File(getFilesDir(), "user-folders"));
        UserFolders.Source source = new UserFolders.Source() {
            public java.util.List<UserFolders.Entry> list(String key) throws java.io.IOException {
                Uri document = Uri.parse(key);
                String id = DocumentsContract.isTreeUri(document) && !key.contains("/document/")
                        ? DocumentsContract.getTreeDocumentId(document) : DocumentsContract.getDocumentId(document);
                Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(document, id);
                try (Cursor cursor = getContentResolver().query(children, new String[] {
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE,
                        DocumentsContract.Document.COLUMN_LAST_MODIFIED }, null, null, null)) {
                    return listResourceFolder(cursor,
                            child -> DocumentsContract.buildDocumentUriUsingTree(document, child).toString(),
                            KobaltActivity::folderExtra);
                }
            }
            public InputStream open(String key) throws java.io.IOException {
                return getContentResolver().openInputStream(Uri.parse(key));
            }
        };
        for (int kind = 0; kind < UserFolders.KINDS.length; ++kind) {
            try {
                String tree = getSharedPreferences("user-folders", MODE_PRIVATE).getString(UserFolders.KINDS[kind], "");
                boolean changed = folders.sync(kind, tree, source);
                if (kind == 1) fontsChanged = changed;
            } catch (Exception error) {
                toast("Could not refresh " + UserFolders.KINDS[kind] + ": " + error.getMessage());
            }
        }
        prepareDictionaries(new File(getFilesDir(), "user-folders/dictionaries").getPath());
        return fontsChanged;
    }
    @Override protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code == ApkUpdate.ALLOW_INSTALL) updates.install(false);
        if (code == PICK_BOOK && result == RESULT_OK && data != null) importBook(data);
        if (code >= PICK_RESOURCE_FOLDER && code < PICK_RESOURCE_FOLDER + UserFolders.KINDS.length
                && result == RESULT_OK && data != null && data.getData() != null) {
            Uri tree = data.getData();
            try {
                boolean hadGrant = false;
                for (android.content.UriPermission grant : getContentResolver().getPersistedUriPermissions())
                    hadGrant |= grant.getUri().equals(tree) && grant.isReadPermission();
                getContentResolver().takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                String label = folderLabel(tree);
                String key = UserFolders.KINDS[code - PICK_RESOURCE_FOLDER];
                android.content.SharedPreferences settings = getSharedPreferences("user-folders", MODE_PRIVATE);
                String old = settings.getString(key, "");
                java.util.Set<String> owned = new java.util.HashSet<>(settings.getStringSet("owned-grants", java.util.Collections.emptySet()));
                if (!hadGrant) owned.add(tree.toString());
                settings.edit().putString(key, tree.toString()).putStringSet("owned-grants", owned)
                        .putString(key + "-label", label == null ? tree.toString() : label).apply();
                releaseUnusedResourceGrant(old);
            } catch (Exception error) { toast("Kobalt could not keep access to this folder."); }
        }
        if (code == PICK_FOLDER && result == RESULT_OK && data != null && data.getData() != null) {
            Uri tree = data.getData();
            try {
                // Keep read access after restarts. The library reads books in place.
                getContentResolver().takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                android.content.SharedPreferences settings = getSharedPreferences("user-folders", MODE_PRIVATE);
                java.util.Set<String> owned = new java.util.HashSet<>(settings.getStringSet("owned-grants", java.util.Collections.emptySet()));
                if (owned.remove(tree.toString())) settings.edit().putStringSet("owned-grants", owned).apply();
            } catch (SecurityException error) {
                toast("Kobalt could not keep access to this folder.");
                return;
            }
            String label = folderLabel(tree);
            picker.folder(() -> folderChosen(tree.toString(), label == null ? "" : label));
        }
    }
    private String folderLabel(Uri tree) {
        return PickerDelivery.label(tree.getLastPathSegment(), () -> {
            try (Cursor cursor = getContentResolver().query(DocumentsContract.buildDocumentUriUsingTree(tree,
                    DocumentsContract.getTreeDocumentId(tree)), new String[] {DocumentsContract.Document.COLUMN_DISPLAY_NAME},
                    null, null, null)) {
                return cursor != null && cursor.moveToFirst() ? cursor.getString(0) : null;
            }
        });
    }
    public void releaseFolder(String uri) {
        android.content.SharedPreferences settings = getSharedPreferences("user-folders", MODE_PRIVATE);
        for (String kind : UserFolders.KINDS) {
            if (!uri.equals(settings.getString(kind, ""))) continue;
            java.util.Set<String> owned = new java.util.HashSet<>(settings.getStringSet("owned-grants", java.util.Collections.emptySet()));
            owned.add(uri);
            settings.edit().putStringSet("owned-grants", owned).apply();
            return;
        }
        try {
            getContentResolver().releasePersistableUriPermission(Uri.parse(uri), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) {
            // The grant is already gone.
        }
    }
    // Called from the library's scan thread. Returns name, document URI, size
    // and modification time for every book below the folder, or null when the
    // folder cannot be read. Hidden folders are skipped.
    public String[] listLibraryFolder(String treeUri) {
        try {
            Uri tree = Uri.parse(treeUri);
            ContentResolver resolver = getContentResolver();
            String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE,
                DocumentsContract.Document.COLUMN_LAST_MODIFIED};
            return listLibraryFolder(DocumentsContract.getTreeDocumentId(tree),
                    id -> resolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id),
                            columns, null, null, null),
                    id -> DocumentsContract.buildDocumentUriUsingTree(tree, id).toString(),
                    KobaltActivity::folderExtra);
        } catch (Exception error) {
            return null;
        }
    }

    // The JVM tests supply cursor extras without instantiating Android's Bundle.
    static String[] listLibraryFolder(String root, Function<String, Cursor> query,
            Function<String, String> documentUri, BiFunction<Cursor, String, Object> extra) {
        try {
            ArrayList<String> found = new ArrayList<>();
            ArrayDeque<String> folders = new ArrayDeque<>();
            folders.add(root);
            int visited = 0;
            while (!folders.isEmpty()) {
                // A partial listing must not delete books that were not reached.
                if (visited++ == 20000) return null;
                try (Cursor cursor = query.apply(folders.removeFirst())) {
                    if (!completeListing(cursor, extra)) return null;
                    while (cursor.moveToNext()) {
                        String id = cursor.getString(0), name = cursor.getString(1), type = cursor.getString(2);
                        // Hidden entries need no ID. Skipping an unknown or visible book could delete its Library row.
                        if (name == null || name.isEmpty()) return null;
                        if (name.startsWith(".")) continue;
                        // Without a type we cannot tell whether this row has children.
                        if (id == null || id.isEmpty() || type == null || type.isEmpty()) return null;
                        if (DocumentsContract.Document.MIME_TYPE_DIR.equals(type)) { folders.add(id); continue; }
                        if (LibraryFiles.extension(name).isEmpty()) continue;
                        found.add(documentUri.apply(id));
                        found.add(name);
                        found.add(Long.toString(cursor.isNull(3) ? 0 : cursor.getLong(3)));
                        found.add(Long.toString(cursor.isNull(4) ? 0 : cursor.getLong(4)));
                    }
                }
            }
            return found.toArray(new String[0]);
        } catch (Exception error) {
            return null;
        }
    }
    // Called from the scan thread. The caller owns and closes the descriptor.
    public int openLibraryDocument(String uri) {
        try {
            ParcelFileDescriptor descriptor = getContentResolver().openFileDescriptor(Uri.parse(uri), "r");
            return descriptor == null ? -1 : descriptor.detachFd();
        } catch (Exception error) {
            return -1;
        }
    }
    public String syncFilename(String path) {
        return getSharedPreferences("book-filenames", MODE_PRIVATE).getString(path, "");
    }
    private String documentName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) return cursor.getString(0);
        } catch (Exception error) {
            // Providers may omit names. Binary matching still works without one.
        }
        return null;
    }
    static void rememberImportFilename(SharedPreferences.Editor editor, String path, String name) {
        // A reimport can reuse a private path even when the new provider has no filename.
        if (name == null || name.isEmpty()) editor.remove(path).apply();
        else editor.putString(path, name).apply();
    }
    static boolean stageLibraryFilename(PickerDelivery picker, long generation,
            SharedPreferences.Editor editor, String path, String name) {
        // A folder path identifies the same document. A failed name query must not erase its last name.
        return picker.stageLibraryBook(generation, () -> {
            if (name != null && !name.isEmpty()) editor.putString(path, name).apply();
        });
    }
    // Copies a library book to the reader's cache path, unless the copy there
    // is current, then opens it. Only the open book is kept in the cache.
    public void openLibraryBook(String uri, String destination, long size, long modified, long request) {
        final long generation = picker.beginBook();
        importer.execute(() -> {
            try {
                Uri document = Uri.parse(uri);
                if (!LibraryFiles.cache(new File(destination), size, modified,
                        () -> getContentResolver().openInputStream(document), () -> picker.current(generation))) return;
                if (!stageLibraryFilename(picker, generation, getSharedPreferences("book-filenames", MODE_PRIVATE).edit(),
                        destination, documentName(document))) return;
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    picker.book(generation, () -> openBook(destination, request, generation, null));
                });
            } catch (Exception error) {
                runOnUiThread(() -> {
                    if (!picker.current(generation) || isDestroyed()) return;
                    toast("Could not open book. " + error.getMessage());
                    // An empty path returns the library from its loading view.
                    if (picker.ready()) openBook("", request, generation, null);
                });
            }
        });
    }
    private void receive(Intent intent) {
        if (isBookIntent(intent)) importBook(intent);
    }
    private void toast(String message) {
        runOnUiThread(() -> Toast.makeText(this, message, Toast.LENGTH_LONG).show());
    }
    private void importBook(Intent intent) {
        Uri uri = intent.getData();
        String intentType = intent.getType();
        if (uri == null || !"content".equals(uri.getScheme())) {
            toast("Open a book through Android's document picker.");
            return;
        }
        final long generation = picker.beginImport();
        importer.execute(() -> {
            if (!picker.current(generation)) return;
            try {
                String name = documentName(uri);
                String suffix = LibraryFiles.extension(name);
                String type = suffix.isEmpty() || suffix.equals(".txt")
                        ? PickerDelivery.label(null, () -> getContentResolver().getType(uri)) : null;
                // Load preferences on the importer. Qt only publishes the prepared
                // edit in memory, leaving the disk write to Android's apply().
                SharedPreferences.Editor editor = getSharedPreferences("book-filenames", MODE_PRIVATE).edit();
                LibraryFiles.Import copy = LibraryFiles.importBook(new File(getFilesDir(), "books"), name,
                        type, intentType,
                        () -> getContentResolver().openInputStream(uri), () -> picker.current(generation));
                if (copy == null) return;
                final String path = copy.file.getAbsolutePath();
                if (!picker.stageImport(generation, () -> rememberImportFilename(editor, path, name),
                        () -> importer.execute(copy::discard))) {
                    copy.discard();
                    return;
                }
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    picker.book(generation, () -> openBook(path, 0, generation, name));
                });
            } catch (Exception error) {
                runOnUiThread(() -> {
                    if (!picker.current(generation) || isDestroyed()) return;
                    toast("Could not open book. " + error.getMessage());
                    picker.book(generation, () -> openBook("", 0, generation, null));
                });
            }
        });
    }
    public void exitReader() { finishAndRemoveTask(); }
    @Override protected void onDestroy() {
        readerRetired();
        picker.destroy();
        if (brightnessObserver != null) getContentResolver().unregisterContentObserver(brightnessObserver);
        if (booxRefresh != null) booxRefresh.cancel();
        importer.shutdown(); // Drain cleanup for a cancelled private copy.
        lightWriter.shutdown();
        updates.close();
        super.onDestroy();
    }
}
