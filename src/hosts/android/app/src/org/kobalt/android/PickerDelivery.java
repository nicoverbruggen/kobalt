package org.kobalt.android;

import java.util.ArrayDeque;
import java.util.function.Supplier;

/** Holds picker results until the native Library is ready. */
final class PickerDelivery {
    private volatile long generation;
    private boolean importing;
    private Runnable accept, discard;
    private final ArrayDeque<Runnable> folders = new ArrayDeque<>();
    private Runnable book;
    private boolean ready;

    // The importer and Qt threads can start and check requests. Delivery
    // and readiness are confined to the Android UI thread.
    synchronized long beginBook() {
        if (discard != null) discard.run();
        accept = discard = null;
        importing = false;
        return ++generation;
    }
    synchronized long beginImport() {
        beginBook();
        importing = true;
        return generation;
    }
    boolean current(long request) { return generation == request; }

    // Folder opens also pass through finishBook, but own no private copy to discard.
    synchronized boolean stageLibraryBook(long request, Runnable accepted) {
        if (!current(request) || importing) return false;
        accept = accepted;
        return true;
    }

    // Queue cleanup before the next provider read can reuse the same private path.
    synchronized boolean stageImport(long request, Runnable accepted, Runnable cancelled) {
        if (!current(request) || !importing) return false;
        accept = accepted;
        discard = cancelled;
        return true;
    }

    // A direct import remains cancellable until Qt accepts the result, even
    // if the provider already finished and the callback is waiting for Qt.
    synchronized boolean finishBook(long request, boolean accepted) {
        if (!current(request)) return false;
        if (!accepted) return cancelImport();
        if (accept != null) accept.run();
        accept = discard = null;
        importing = false;
        return true;
    }
    synchronized boolean cancelImport() {
        if (!importing) return false;
        beginBook();
        return true;
    }
    boolean ready() { return ready; }

    void book(long request, Runnable publish) {
        if (!current(request)) return;
        if (ready) publish.run();
        else book = () -> { if (current(request)) publish.run(); };
    }

    void folder(Runnable publish) {
        if (ready) publish.run();
        else folders.add(publish);
    }

    void markReady() {
        ready = true;
        while (!folders.isEmpty()) folders.remove().run();
        Runnable publish = book;
        book = null;
        if (publish != null) publish.run();
    }

    void destroy() {
        beginBook();
        ready = false;
        folders.clear();
        book = null;
    }

    static String label(String fallback, Supplier<String> read) {
        try {
            String label = read.get();
            if (label != null) return label;
        } catch (RuntimeException ignored) {
            // Display names are optional. Keep the selected URI and grant.
        }
        return fallback;
    }
}
