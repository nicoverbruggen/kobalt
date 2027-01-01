package org.kobalt.android;

import android.content.Context;
import android.os.Bundle;
import android.util.Log;
import java.io.IOException;
import java.lang.reflect.Method;
import java.util.Collections;
import java.util.List;
import org.json.JSONException;
import org.json.JSONObject;

/** Apply the reader's own EinkWise profile after explicit confirmation. */
final class BooxRefreshSettings {
    private static final String TAG = "KobaltBOOX";
    private static final String ONYX = "android.onyx.optimization.";
    private static final int THEME = 1;

    private static final String PREFERENCES = "boox-refresh";
    private static final String SHOWN = "offer-shown";

    static void offerShown(Context context) {
        context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE).edit().putBoolean(SHOWN, true).apply();
    }

    private static boolean preferred(JSONObject app) throws JSONException {
        JSONObject activity = app.getJSONObject("globalActivityConfig");
        JSONObject refresh = activity.getJSONObject("refreshConfig");
        return app.getBoolean("enable") && !app.getBoolean("supportEAC")
                && !activity.getBoolean("enable") && !refresh.getBoolean("enable")
                && refresh.getInt("updateMode") == 5 && refresh.getInt("turbo") == 0
                && "refresh_mode_1".equals(refresh.optString("refreshModeIndex"))
                && "regal_plus".equals(refresh.optString("refreshModeAlias"));
    }

    static boolean needsOffer(String pkg, int active, JSONObject theme, JSONObject live)
            throws JSONException {
        JSONObject app = theme.getJSONObject("appConfig");
        if (!pkg.equals(theme.getString("pkg")) || !pkg.equals(app.getString("pkgName"))
                || !pkg.equals(live.getString("pkgName")) || !app.getBoolean("enable")
                || !live.getBoolean("enable") || theme.getInt("themeType") != THEME
                || active < 1 || active > 3)
            return false;
        boolean saved = preferred(app);
        boolean effective = preferred(live);
        return active != THEME || !saved || !effective;
    }

    static boolean shouldOffer(Context context) {
        try {
            if (context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE).getBoolean(SHOWN, false))
                return false;
            String pkg = context.getPackageName();
            Class<?> manager = Class.forName(ONYX + "EACAppThemeManager");
            Class<?> helper = Class.forName(ONYX + "EInkHelper");
            // Do not propose a change on firmware without the corresponding setters.
            Class.forName(ONYX + "BaseMMKV").getDeclaredMethod("saveValue", String.class, String.class);
            manager.getDeclaredMethod("setActiveThemeType", String.class, int.class);
            helper.getMethod("applyAppConfigToService", List.class, Bundle.class);
            int active = (Integer)manager.getMethod("getActiveThemeType", String.class).invoke(null, pkg);
            List<?> live = (List<?>)helper.getMethod("getAppConfigFromService", List.class)
                    .invoke(null, Collections.singletonList(pkg));
            if (live == null || live.size() != 1) return false;
            boolean offer = needsOffer(pkg, active, readerTheme(pkg), new JSONObject((String)live.get(0)));
            Log.i(TAG, "Active BOOX theme " + active + ", offer refresh settings=" + offer);
            return offer;
        } catch (ReflectiveOperationException | JSONException | RuntimeException | LinkageError error) {
            Log.w(TAG, "BOOX refresh settings unavailable", error);
            return false;
        }
    }

    private static JSONObject readerTheme(String pkg) throws ReflectiveOperationException, JSONException {
        Class<?> manager = Class.forName(ONYX + "EACAppThemeManager");
        List<?> themes = (List<?>)manager.getMethod("loadThemes", String.class).invoke(null, pkg);
        for (Object entry : themes) {
            JSONObject theme = new JSONObject((String)entry);
            if (theme.getInt("themeType") != THEME) continue;
            JSONObject app = theme.getJSONObject("appConfig");
            if (!pkg.equals(theme.getString("pkg")) || !pkg.equals(app.getString("pkgName"))
                    || !app.getBoolean("enable"))
                throw new JSONException("Unexpected BOOX theme");

            return theme;
        }
        throw new JSONException("Missing BOOX reader theme");
    }

    static boolean apply(Context context) {
        try {
            String pkg = context.getPackageName();
            JSONObject theme = readerTheme(pkg);
            JSONObject app = theme.getJSONObject("appConfig");
            // Match the working Dev profile without reading another application's settings.
            JSONObject activity = app.getJSONObject("globalActivityConfig");
            JSONObject refresh = activity.getJSONObject("refreshConfig");
            refresh.put("enable", false).put("refreshModeAlias", "regal_plus")
                    .put("refreshModeIndex", "refresh_mode_1").put("updateMode", 5)
                    .put("turbo", 0).put("animationDuration", 20).put("antiFlicker", 10)
                    .put("gcInterval", 20).put("supportRegal", false).put("useGCForNewSurface", false);
            activity.put("enable", false);
            app.put("supportEAC", false);
            theme.put("changed", true);
            String profile = app.toString();
            // Use BOOX's own store selection. Direct MMKV calls are blocked in the app.
            Method write = Class.forName(ONYX + "BaseMMKV")
                    .getDeclaredMethod("saveValue", String.class, String.class);
            write.setAccessible(true);
            Class<?> manager = Class.forName(ONYX + "EACAppThemeManager");
            Method select = manager.getDeclaredMethod("setActiveThemeType", String.class, int.class);
            select.setAccessible(true);
            Method active = manager.getMethod("getActiveThemeType", String.class);
            Method publish = Class.forName(ONYX + "EInkHelper")
                    .getMethod("applyAppConfigToService", List.class, Bundle.class);

            write.invoke(null, "eac_theme_" + pkg + "@theme_type_" + THEME, theme.toString());
            write.invoke(null, "eac_app_" + pkg, profile);
            select.invoke(null, pkg, THEME);
            if (!Integer.valueOf(THEME).equals(active.invoke(null, pkg)))
                throw new IOException("BOOX theme selection did not persist");
            Bundle options = new Bundle();
            options.putInt("args_operation_flag", 0);
            Log.i(TAG, "Selected BOOX reader theme for " + pkg + ", applying to service");
            publish.invoke(null, Collections.singletonList(profile), options);
            return true;
        } catch (ReflectiveOperationException | JSONException | IOException | RuntimeException | LinkageError error) {
            Log.w(TAG, "BOOX reader theme change failed", error);
            return false;
        }
    }
}
