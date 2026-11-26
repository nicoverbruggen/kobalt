package org.kobalt.android;

import android.graphics.ColorMatrixColorFilter;
import android.graphics.Paint;
import android.view.TextureView;
import android.view.View;
import android.view.ViewGroup;
import java.util.WeakHashMap;

/** Applies warmth during Android composition, without copying the reader's frame. */
final class ScreenWarmthLayer {
    private final WeakHashMap<TextureView, Paint> tintedViews = new WeakHashMap<>();
    private int appliedLevel;
    private Paint paint;

    // Android UI thread only. A layout pass may have replaced a Qt texture.
    boolean apply(View root, int level) {
        if (level != appliedLevel) {
            appliedLevel = level;
            paint = level == 0 ? null : new Paint();
            if (paint != null)
                paint.setColorFilter(new ColorMatrixColorFilter(ScreenWarmth.colorMatrix(level)));
        }
        return tintTextures(root);
    }

    private boolean tintTextures(View view) {
        if (view instanceof TextureView && view.isHardwareAccelerated()) {
            TextureView texture = (TextureView)view;
            if (tintedViews.get(texture) != paint) {
                texture.setLayerPaint(paint);
                if (paint == null) tintedViews.remove(texture);
                else tintedViews.put(texture, paint);
            }
            return true;
        }
        boolean found = false;
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup)view;
            for (int i = 0; i < group.getChildCount(); ++i)
                found |= tintTextures(group.getChildAt(i));
        }
        return found;
    }
}
