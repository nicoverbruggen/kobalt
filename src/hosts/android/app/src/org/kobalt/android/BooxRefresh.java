package org.kobalt.android;

import android.graphics.Rect;
import android.os.Build;
import android.util.Log;
import android.view.Surface;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import java.lang.reflect.Method;
import java.util.concurrent.ForkJoinPool;
import org.lsposed.hiddenapibypass.HiddenApiBypass;

/** Attach BOOX refresh metadata to the buffer Qt is about to submit. */
final class BooxRefresh {
    private Method addEpdc;
    private volatile Method applyGCOnce;
    private volatile Cleanup pending;
    private int gu, regal, gc;
    private volatile boolean available;
    private volatile Target target;
    private static final class Target {
        final Surface surface;
        final int x, y, width, height;
        Target(SurfaceView view) {
            surface = view.getHolder().getSurface();
            int[] origin = new int[2];
            view.getLocationOnScreen(origin);
            x = origin[0]; y = origin[1]; width = view.getWidth(); height = view.getHeight();
        }
    }
    BooxRefresh() {
        if (!"ONYX".equalsIgnoreCase(Build.MANUFACTURER) && !"ONYX".equalsIgnoreCase(Build.BRAND)) return;
        try {
            // The second exemption covers only BOOX's added Surface method.
            if (!HiddenApiBypass.addHiddenApiExemptions("Landroid/onyx/", "Landroid/view/Surface;->addEpdc([I)V")) return;
            Class<?> modes = Class.forName("android.onyx.ViewUpdateHelper");
            gu = modes.getField("UI_GU_MODE").getInt(null);
            regal = modes.getField("UI_REGAL_MODE").getInt(null);
            gc = modes.getField("UI_GC_MODE").getInt(null);
            if (gu == 0 || regal == 0 || gc == 0 || gu == regal || gu == gc || regal == gc) return;
            addEpdc = Surface.class.getMethod("addEpdc", int[].class);
            try {
                applyGCOnce = modes.getMethod("applyGCOnce");
            } catch (ReflectiveOperationException | RuntimeException | LinkageError error) {
                Log.i("KobaltBOOX", "One-shot cleanup unavailable, using Surface metadata only");
            }
            available = true;
            Log.i("KobaltBOOX", "Refresh uses Surface.addEpdc for regions, full clean via " + (applyGCOnce == null ? "Surface.addEpdc" : "applyGCOnce"));
        } catch (ReflectiveOperationException | RuntimeException | LinkageError error) {
            Log.w("KobaltBOOX", "Refresh controls unavailable", error);
        }
    }
    boolean available() { return available; }
    static final class SurfaceSearch<T> {
        private T match;
        private boolean ambiguous;
        boolean add(T surface) {
            if (match != null) ambiguous = true;
            match = surface;
            return !ambiguous;
        }
        T only() { return ambiguous ? null : match; }
    }
    private boolean findSurface(View root, SurfaceSearch<SurfaceView> search) {
        if (!root.isShown()) return true;
        if (root.getClass().getName().equals("org.qtproject.qt.android.QtSurface"))
            return search.add((SurfaceView)root);
        if (root instanceof ViewGroup) {
            ViewGroup group = (ViewGroup)root;
            for (int i = 0; i < group.getChildCount(); ++i)
                if (!findSurface(group.getChildAt(i), search)) return false;
        }
        return true;
    }
    // Android UI thread publishes immutable geometry; Qt never reads View state.
    void publish(View root, boolean active) {
        if (!available || !active) { cancel(); return; }
        try {
            // Qt may show old and replacement surfaces in the same pre-draw.
            // Wait for a sole target, as when its view is absent.
            SurfaceSearch<SurfaceView> search = new SurfaceSearch<>();
            findSurface(root, search);
            SurfaceView view = search.only();
            target = view != null && view.isAttachedToWindow() && view.getWidth() > 0 && view.getHeight() > 0
                    ? new Target(view) : null;
        } catch (RuntimeException | LinkageError error) {
            target = null;
            available = false;
            Log.w("KobaltBOOX", "Refresh surface unavailable", error);
        }
    }
    private static final class Cleanup {
        final Surface surface;
        final long id;
        boolean invoked;
        volatile boolean ready;
        Cleanup(Surface surface, long id) { this.surface = surface; this.id = id; }
    }

    // EinkWise can replace a full-surface GC. The optional one-shot call waits
    // for SurfaceFlinger, so let the existing frame queue retry while it runs.
    // Only full cleans use it. Strong page turns must stay regional.
    private boolean cleanupReady(Target current, Method once, long id) {
        Cleanup previous = pending;
        if (previous != null && previous.id == id && previous.surface == current.surface) {
            if (!previous.ready) return false;
            pending = null;
            // Qt already flushed the initial paint. Adding Surface GC on
            // this retry would flash twice when the firmware honors both.
            if (previous.invoked) return true;
        }
        Cleanup request = new Cleanup(current.surface, id);
        pending = request;
        ForkJoinPool.commonPool().execute(() -> {
            try {
                Target active = target;
                if (pending == request && active != null && active.surface == request.surface
                        && request.surface.isValid()) {
                    once.invoke(null);
                    request.invoked = true;
                }
            } catch (ReflectiveOperationException | RuntimeException | LinkageError error) {
                applyGCOnce = null;
                Log.w("KobaltBOOX", "One-shot cleanup failed, keeping Surface metadata", error);
            } finally {
                request.ready = true;
            }
        });
        return false;
    }

    // Qt GUI thread, synchronously before paint/flush. Surface.addEpdc takes its
    // native lock and the firmware consumes this metadata when queuing the buffer.
    boolean prepare(int[] regions, long cleanRequest) {
        Target current = target;
        if (!available || current == null || !current.surface.isValid()) return false;
        if (regions == null || regions.length % 5 != 0) return false;
        try {
            int[] entries;
            if (cleanRequest != 0) {
                Method once = applyGCOnce;
                if (once != null) return cleanupReady(current, once, cleanRequest);
                pending = null;
                entries = new int[]{0, 0, current.width, current.height, gc};
            } else {
                entries = new int[regions.length];
                int count = 0;
                for (int i = 0; i < regions.length; i += 5) {
                    int kind = regions[i + 4];
                    if (kind < 0 || kind > 2) return false;
                    // Entries use left/top/right/bottom, in physical screen pixels.
                    Rect area = new Rect(regions[i], regions[i + 1], regions[i + 2], regions[i + 3]);
                    area.offset(-current.x, -current.y);
                    if (!area.intersect(0, 0, current.width, current.height)) continue;
                    entries[count++] = area.left;
                    entries[count++] = area.top;
                    entries[count++] = area.right;
                    entries[count++] = area.bottom;
                    entries[count++] = kind == 2 ? gc : kind == 1 ? regal : gu;
                }
                if (count == 0) return false;
                if (count != entries.length) entries = java.util.Arrays.copyOf(entries, count);
            }
            addEpdc.invoke(current.surface, (Object)entries);
            return true;
        } catch (ReflectiveOperationException | RuntimeException | LinkageError error) {
            available = false;
            target = null;
            Log.w("KobaltBOOX", "Refresh metadata failed", error);
            return false;
        }
    }
    void cancel() { target = null; pending = null; }
}
