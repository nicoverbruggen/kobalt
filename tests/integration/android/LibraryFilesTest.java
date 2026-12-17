package org.kobalt.android;

import java.io.*;
import java.nio.file.*;
import java.util.Arrays;

public final class LibraryFilesTest {
    private static void check(boolean value, String message) {
        if (!value) throw new AssertionError(message);
    }

    public static void main(String[] args) throws Exception {
        Path root = Paths.get(args[0]);
        Path original = Files.copy(Paths.get(args[1]), root.resolve("source.epub"));
        byte[] bytes = Files.readAllBytes(original);
        LibraryFiles.Source provider = () -> Files.newInputStream(original);
        File books = root.resolve("books").toFile();
        File imported = LibraryFiles.importBook(books, provider, () -> true);
        check(imported.getParentFile().equals(books), "Import is outside private storage");
        check(imported.getName().equals("1050bc7af6a6b19267319c8b56965ca7cbf63abedfa8079ab5c4eacbb6c407ac.epub"),
                "Wrong content key");
        check(imported.equals(LibraryFiles.importBook(books, provider, () -> true)), "Duplicate import");

        Path cache = Files.createDirectory(root.resolve("library-cache"));
        Path previous = Files.write(cache.resolve("previous.epub"), bytes);
        File target = cache.resolve("book.epub").toFile();
        long date = 1700000000000L;
        PickerDelivery picker = new PickerDelivery();
        picker.markReady();
        long denied = picker.beginBook();
        try {
            LibraryFiles.cache(target, bytes.length, date, () -> {
                throw new SecurityException("Grant revoked");
            }, () -> picker.current(denied));
            throw new AssertionError("Denied provider read succeeded");
        } catch (SecurityException expected) {
            check(!target.exists() && Files.exists(previous), "Grant loss replaced the previous cache");
        }

        // Back arrives while the provider finishes its last read, before publication.
        long pending = picker.beginBook();
        LibraryFiles.Source delayed = () -> new ByteArrayInputStream(bytes) {
            @Override public int read(byte[] buffer, int offset, int count) {
                int n = super.read(buffer, offset, count);
                if (n == -1) picker.beginBook();
                return n;
            }
        };
        check(!LibraryFiles.cache(target, bytes.length, date, delayed, () -> picker.current(pending)),
                "The cancelled copy still replaced the cache");
        picker.book(pending, () -> { throw new AssertionError("Stale delivery after Back"); });
        check(!target.exists() && Files.exists(previous), "Cancellation lost the previous copy");

        long retry = picker.beginBook();
        check(LibraryFiles.cache(target, bytes.length, date, provider, () -> picker.current(retry)),
                "Restored provider did not open");
        check(!Files.exists(previous) && Arrays.equals(Files.readAllBytes(target.toPath()), bytes),
                "Retry did not publish the restored book");
        LibraryFiles.Source unexpectedRead = () -> {
            throw new AssertionError("Unchanged document was copied again");
        };
        // A queued cache hit can become stale before the worker gets to it.
        Files.write(previous, bytes);
        long latest = picker.beginBook();
        boolean stale = LibraryFiles.cache(target, bytes.length, date, unexpectedRead, () -> picker.current(retry));
        check(Files.exists(previous) && target.isFile(), "Cancelled cache hit evicted another book");
        check(!stale, "Cancelled cache hit was delivered");
        check(LibraryFiles.cache(target, bytes.length, date, unexpectedRead, () -> picker.current(latest)),
                "Cache miss");
        check(!Files.exists(previous), "Current cache hit did not clean up the previous book");
        check(Arrays.equals(Files.readAllBytes(imported.toPath()), bytes), "Cache evicted the private import");
        check(Arrays.equals(Files.readAllBytes(original), bytes), "The original book changed");
        try (var files = Files.walk(root)) {
            check(files.noneMatch(path -> path.toString().endsWith(".part")), "A partial copy leaked");
        }
    }
}
