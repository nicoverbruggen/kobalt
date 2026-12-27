package org.kobalt.android;

import org.junit.Test;
import static org.junit.Assert.*;

public class ReadingTimeoutTest implements ReadingTimeout.Window {
    private final ReadingTimeout timeout = new ReadingTimeout(this);
    private long clock, due;
    private Runnable pending;
    private boolean keeping;
    private int changes;

    public ReadingTimeoutTest() { timeout.focus(true); }

    @Test public void focusChangesDoNotCountAsInput() {
        timeout.update(true, true, true, 2);
        advance(60_000);
        timeout.focus(false);
        assertFalse(keeping);
        assertNull(pending);
        timeout.input();
        timeout.focus(true);
        assertTrue(keeping);
        advance(60_000);
        assertFalse(keeping);
        timeout.focus(false);
        timeout.focus(true);
        assertFalse(keeping);
        timeout.input();
        assertTrue(keeping);
    }

    public long now() { return clock; }
    public void schedule(Runnable expiry, long delay) {
        assertNull(pending);
        assertTrue(delay > 0);
        pending = expiry;
        due = clock + delay;
    }
    public void cancel(Runnable expiry) {
        assertSame(pending, expiry);
        pending = null;
    }
    public void keepScreenOn(boolean keep) {
        assertNotEquals(keeping, keep);
        keeping = keep;
        ++changes;
    }

    private void advance(long milliseconds) {
        clock += milliseconds;
        if (pending != null && due <= clock) {
            Runnable expiry = pending;
            pending = null;
            expiry.run();
        }
    }

    @Test public void onlyInputExtendsTheDeadline() {
        for (int minutes : new int[]{2, 5, 15, 30}) {
            long duration = minutes * 60_000L;
            timeout.update(true, true, true, minutes);
            assertTrue(keeping);
            advance(duration - 1);
            timeout.input();
            advance(1);
            assertTrue(keeping);
            advance(duration - 2);
            timeout.update(true, true, true, minutes);
            assertTrue(keeping);
            advance(1);
            assertFalse(keeping);
            assertNull(pending);
            timeout.update(true, true, true, minutes);
            assertFalse(keeping);
            timeout.input();
            assertTrue(keeping);
            advance(duration);
            assertFalse(keeping);
        }
        assertEquals(16, changes);
    }

    @Test public void pauseLoadingMenusAndExitReleaseAndIgnoreInput() {
        for (boolean[] state : new boolean[][]{
                {false, true, true}, {true, false, true}, {true, true, false}}) {
            timeout.update(true, true, true, 2);
            assertTrue(keeping);
            advance(1000);
            timeout.update(state[0], state[1], state[2], 2);
            timeout.input();
            assertFalse(keeping);
            assertNull(pending);
            advance(200_000);
            timeout.update(true, true, true, 2);
            assertEquals(clock + 120_000, due);
        }
    }

    @Test public void systemTimeoutCancelsAndShorterIntervalReplacesLongerOne() {
        timeout.update(true, true, true, 30);
        timeout.update(true, true, true, 2);
        advance(120_000);
        assertFalse(keeping);
        timeout.input();
        timeout.update(true, true, true, 0);
        timeout.input();
        assertNull(pending);
        assertFalse(keeping);
        timeout.update(false, true, true, 0);
        timeout.update(true, true, true, 0);
        assertNull(pending);
        assertFalse(keeping);
    }
}
