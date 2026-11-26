package org.kobalt.android;

import org.junit.Test;
import static org.junit.Assert.*;

public class ScreenWarmthTest {
    @Test public void cancellingWarmthKeepsSavedValueAndBrightnessPolicy() {
        int[] saved = {30};
        int[] previews = {0};
        ScreenWarmth warmth = new ScreenWarmth(saved[0], () -> ++previews[0],
                level -> saved[0] = level);
        ScreenBrightness brightness = new ScreenBrightness(-1, () -> 42, () -> {}, level -> fail());

        assertEquals(70, warmth.light(2, 70));
        assertEquals(30, warmth.light(2, 30));
        assertEquals(2, previews[0]);
        assertEquals(30, saved[0]);
        assertEquals(-1f, brightness.override(), 0f);
        assertEquals(42, brightness.light(0, 7, 0));
    }

    @Test public void remembersCommittedWarmthIncludingNeutral() {
        int[] saved = {-1};
        ScreenWarmth warmth = new ScreenWarmth(saved[0], () -> {}, level -> saved[0] = level);
        assertEquals(0, warmth.light(0, 0));
        assertEquals(100, warmth.light(1, 0));
        assertEquals(1, warmth.light(3, 0));
        assertEquals(-1, warmth.light(2, 101));
        assertEquals(63, warmth.light(2, 63));
        assertEquals(1, warmth.light(6, 0));
        warmth = new ScreenWarmth(saved[0], () -> {}, level -> saved[0] = level);
        assertEquals(63, warmth.level());
        assertEquals(0, warmth.light(2, 0));
        assertEquals(1, warmth.light(6, 0));
        assertEquals(0, saved[0]);
    }

    @Test public void matrixWarmsWhiteAndPreservesBlackAndAlpha() {
        assertArrayEquals(new float[] {
            1, 0, 0, 0, 0,
            0, 1, 0, 0, 0,
            0, 0, 1, 0, 0,
            0, 0, 0, 1, 0
        }, ScreenWarmth.colorMatrix(0), 0f);
        float[] warm = ScreenWarmth.colorMatrix(100);
        float[] half = ScreenWarmth.colorMatrix(50);
        assertEquals(1f, warm[0], 0f);
        assertTrue(warm[12] < warm[6] && warm[6] < half[6] && warm[12] < half[12]);
        assertEquals(0f, warm[4], 0f);
        assertEquals(0f, warm[9], 0f);
        assertEquals(0f, warm[14], 0f);
        assertEquals(1f, warm[18], 0f);
        assertEquals(0f, warm[19], 0f);
    }
}
