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
        File imported = LibraryFiles.importBook(books, "book.epub", null, null, provider, () -> true).file;
        check(imported.getParentFile().equals(books), "Import is outside private storage");
        check(imported.getName().equals("1050bc7af6a6b19267319c8b56965ca7cbf63abedfa8079ab5c4eacbb6c407ac.epub"),
                "Wrong content key");
        check(imported.equals(LibraryFiles.importBook(books, null, "application/epub+zip", null, provider, () -> true).file), "Duplicate import");

        // Beta 12 stored every imported EPUB under the .epub path.
        LibraryFiles.Import reused = LibraryFiles.importBook(books, "book.epub3", null, null, provider, () -> true);
        check(imported.equals(reused.file), "Reimport lost the beta 12 book identity");
        File fresh = root.resolve("fresh").toFile();
        LibraryFiles.Import created = LibraryFiles.importBook(fresh, "book.EPUB3", "text/plain", null, provider, () -> true);
        File epub3 = created.file;
        check(epub3.getName().endsWith(".epub3") && Arrays.equals(bytes, Files.readAllBytes(epub3.toPath())),
                "Preserve the first EPUB3 import");
        check(epub3.equals(LibraryFiles.importBook(fresh, null, "application/octet-stream",
                "application/epub+zip", provider, () -> true).file),
                "A nameless reimport duplicated an EPUB3");
        check(books.list().length == 1 && fresh.list().length == 1, "Duplicate private EPUB");

        for (String suffix : new String[]{".md", ".markdown"}) {
            File legacy = root.resolve("legacy" + suffix).toFile();
            byte[] notes = "# Reading Notes\n\nA **chapter** about gardening.\n"
                    .getBytes(java.nio.charset.StandardCharsets.UTF_8);
            LibraryFiles.Source share = () -> new ByteArrayInputStream(notes);
            File saved = LibraryFiles.importBook(legacy, "Reading.Notes" + suffix, null, null,
                    share, () -> true).file;
            LibraryFiles.Import reopened = LibraryFiles.importBook(legacy, "Reading.Notes.txt",
                    null, "text/markdown", share, () -> true);
            check(saved.equals(reopened.file) && legacy.list().length == 1, "Reuse prior Markdown share");
            reopened.discard();
            check(saved.isFile(), "Keep the original on cancellation");
            File plain = LibraryFiles.importBook(legacy, "Reading.Notes.txt", "text/plain", null,
                    share, () -> true).file;
            check(plain.getName().endsWith(".txt") && !plain.equals(saved), "Keep plain text separate");
            check(saved.equals(LibraryFiles.importBook(legacy, "Reading.Notes.TXT", "text/x-markdown",
                    null, share, () -> true).file), "Provider MIME selects the matching Markdown copy");
            File changed = LibraryFiles.importBook(legacy, "Reading.Notes.txt", "text/markdown", null,
                    () -> new ByteArrayInputStream(new byte[]{65}), () -> true).file;
            check(changed.getName().endsWith(".txt") && !changed.equals(plain), "Keep changed text distinct");
        }

        // Check the limits without writing a gigabyte to the test directory.
        check(LibraryFiles.MAX_IMPORT_BYTES == (1L << 30), "Allow imports up to 1 GiB");

        for (String extension : new String[]{".Md", ".MARKDOWN"}) {
            byte[] content = ("# Morning " + extension).getBytes(java.nio.charset.StandardCharsets.UTF_8);
            LibraryFiles.Source noteSource = () -> new ByteArrayInputStream(content);
            File copy = LibraryFiles.importBook(books, "book" + extension, "text/plain", null,
                    noteSource, () -> true).file;
            check(Arrays.equals(content, Files.readAllBytes(copy.toPath())), "Keep the original content");
            check(copy.getName().endsWith(extension.toLowerCase(java.util.Locale.ROOT)), "Preserve the book type");
            String alias = extension.equals(".Md") ? "book.markdown" : null;
            LibraryFiles.Import again = LibraryFiles.importBook(books, alias, "text/markdown", null,
                    noteSource, () -> true);
            check(copy.equals(again.file), "Markdown reimport lost its original path");
            again.discard();
            check(copy.isFile(), "Cancelled reimport deleted the original Markdown book");
        }
        check(LibraryFiles.importExtension(null, "text/markdown").equals(".md"), "Nameless Markdown");
        check(LibraryFiles.importExtension(null, null, "text/x-markdown").equals(".md"), "Open With MIME fallback");
        check(LibraryFiles.importExtension(null, "text/markdown", "application/epub+zip").equals(".md"),
                "A supported provider type takes precedence");
        check(LibraryFiles.importExtension("notes.txt", "text/plain").equals(".txt"), "Plain text");
        for (String suffix : new String[]{".TXT", ".Fb2", ".Fb2.ZIP"}) {
            LibraryFiles.Import documentCopy = LibraryFiles.importBook(books, "a.b" + suffix, null, null,
                    () -> new ByteArrayInputStream(bytes), () -> true);
            check(documentCopy.file.getName().endsWith(suffix.toLowerCase(java.util.Locale.ROOT)), "Document suffix");
        }
        check(LibraryFiles.extension("other.zip").isEmpty(), "Generic archive");
        byte[] large = new byte[10 * 1024 * 1024 + 1];
        Arrays.fill(large, (byte) 'a');
        File importedNote = LibraryFiles.importBook(books, "long.markdown", null, null,
                () -> new ByteArrayInputStream(large), () -> true).file;
        check(importedNote.length() == large.length, "Markdown import truncated");
        Path cache = Files.createDirectory(root.resolve("library-cache"));
        Path previous = Files.write(cache.resolve("previous.epub"), bytes);
        Path note = Files.write(cache.resolve("older.markdown"), bytes);
        Path other = Files.write(cache.resolve("keep.bin"), bytes);
        File target = cache.resolve("book.epub").toFile();
        long date = 1700000000000L;
        Path folderNote = root.resolve("notes").resolve("large.md");
        Files.createDirectory(folderNote.getParent());
        check(LibraryFiles.cache(folderNote.toFile(), large.length, date,
                () -> new ByteArrayInputStream(large), () -> true) && Files.size(folderNote) == large.length,
                "Folder Markdown truncated");
        PickerDelivery picker = new PickerDelivery();
        check(LibraryFiles.importExtension("book.FB2", "text/xml").equals(".fb2"), "XML provider");
        LibraryFiles.Import rejected = LibraryFiles.importBook(books, "Bad.fb2", "application/octet-stream",
                null, () -> new ByteArrayInputStream(new byte[]{1, 2, 3}), () -> true);
        long rejection = picker.beginImport();
        check(picker.stageImport(rejection, () -> { throw new AssertionError("Accepted invalid book"); },
                rejected::discard) && picker.finishBook(rejection, false) && !rejected.file.exists(),
                "Failed validation discards the new private copy");
        String[] syncName = { "book.epub" };
        long direct = picker.beginImport();
        check(picker.stageImport(direct, () -> syncName[0] = "book.epub3", reused::discard), "Stage reimport");
        picker.book(direct, () -> { throw new AssertionError("Cancelled Open With arrived"); });
        check(picker.cancelImport() && !picker.current(direct), "Back did not cancel Open With");
        picker.markReady();
        check(imported.isFile() && syncName[0].equals("book.epub"), "Back changed the existing book");
        check(picker.stageImport(picker.beginImport(), null, created::discard), "Stage new import");
        long deferred = picker.beginImport();
        boolean[] discarded = { false };
        check(picker.stageImport(deferred, null, () -> discarded[0] = true), "Stage replacement");
        picker.book(deferred, () -> check(picker.current(deferred), "Replacement lost before close"));
        check(!discarded[0] && picker.finishBook(deferred, false) && discarded[0],
                "Keep Reading left a delivered copy behind");
        long latestImport = picker.beginImport();
        check(!picker.finishBook(deferred, false), "Old cancellation consumed newer import");
        check(!epub3.exists(), "Superseded private copy leaked");
        check(!picker.finishBook(direct, true) && picker.cancelImport(), "Stale delivery consumed a newer request");
        check(!picker.finishBook(latestImport, true), "Cancelled import reached Qt");
        long accepted = picker.beginImport();
        check(picker.stageImport(accepted, () -> syncName[0] = "book.epub3", reused::discard), "Stage delivery");
        check(picker.finishBook(accepted, true) && !picker.cancelImport(), "Back swallowed after delivery");
        check(syncName[0].equals("book.epub3"), "Accepted filename was lost");
        long denied = picker.beginBook();
        check(!picker.cancelImport(), "Direct import cancellation consumed a folder request");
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
        check(!Files.exists(note) && Files.exists(other), "Evict Markdown and keep unrelated files");
        check(Arrays.equals(Files.readAllBytes(imported.toPath()), bytes), "Cache evicted the private import");
        check(Arrays.equals(Files.readAllBytes(original), bytes), "The original book changed");
        try (var files = Files.walk(root)) {
            check(files.noneMatch(path -> path.toString().endsWith(".part")), "A partial copy leaked");
        }
    }
}
