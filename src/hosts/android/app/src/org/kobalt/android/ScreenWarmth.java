package org.kobalt.android;

import java.util.function.IntConsumer;

/** Reader-only warmth. Preview changes are saved only when the control commits. */
final class ScreenWarmth {
    static final int TYPE = 6;
    private static final int MAXIMUM = 100;
    private volatile int level;
    private final Runnable changed;
    private final IntConsumer save;

    ScreenWarmth(int saved, Runnable changed, IntConsumer save) {
        level = valid(saved) ? saved : 0;
        this.changed = changed;
        this.save = save;
    }

    int level() { return level; }

    // Qt's reader thread changes the level. Android reads it when composing the frame.
    int light(int operation, int value) {
        switch (operation) {
        case 0: return level;
        case 1: return MAXIMUM;
        case 2:
            if (!valid(value)) return -1;
            if (value != level) {
                level = value;
                changed.run();
            }
            return level;
        case 3: return 1; // Supports one-percentage-point adjustment.
        case 6:
            save.accept(level);
            return 1;
        default: return -1;
        }
    }

    private static boolean valid(int value) { return value >= 0 && value <= MAXIMUM; }

    static float[] colorMatrix(int level) {
        float warmth = level / (float) MAXIMUM;
        // Attenuate green and blue, preserving black and the original alpha.
        return new float[] {
            1, 0, 0, 0, 0,
            0, 1 - .28f * warmth, 0, 0, 0,
            0, 0, 1 - .55f * warmth, 0, 0,
            0, 0, 0, 1, 0
        };
    }
}
