package org.kobalt.android;

/** Owned by the activity's UI thread. Only one expiry callback is outstanding. */
final class ReadingTimeout implements Runnable {
    interface Window {
        long now();
        void schedule(Runnable expiry, long delay);
        void cancel(Runnable expiry);
        void keepScreenOn(boolean keep);
    }

    private final Window window;
    private long interval, deadline;
    private boolean focused, keeping;

    ReadingTimeout(Window window) {
        this.window = window;
    }

    void update(boolean resumed, boolean presented, boolean pageVisible, int minutes) {
        long next = resumed && presented && pageVisible ? minutes * 60_000L : 0;
        if (next == interval) return;
        interval = next;
        deadline = next == 0 ? 0 : window.now() + next;
        if (keeping) window.cancel(this);
        run();
    }

    // A transient overlay must not restart an expired reading interval.
    void focus(boolean value) {
        if (focused == value) return;
        focused = value;
        if (keeping) window.cancel(this);
        run();
    }

    void input() {
        if (!focused || interval == 0) return;
        deadline = window.now() + interval;
        // A gesture can deliver many moves. Let the pending callback check the new deadline.
        if (!keeping) run();
    }

    @Override public void run() {
        long remaining = deadline - window.now();
        boolean keep = focused && remaining > 0;
        if (keep != keeping) {
            keeping = keep;
            window.keepScreenOn(keep);
        }
        if (keep) window.schedule(this, remaining);
    }
}
