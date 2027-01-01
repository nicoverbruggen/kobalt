package org.kobalt.android;

import android.content.SharedPreferences;
import android.database.Cursor;
import android.provider.DocumentsContract;
import android.view.View;
import android.view.WindowInsetsController;
import java.io.ByteArrayInputStream;
import java.io.File;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import static org.junit.Assert.*;

public class AndroidLifecycleTest {
    @Test public void libraryBarsNeedRestoreChecksVisibilityBehaviorAndContrast() {
        int normal = WindowInsetsController.BEHAVIOR_DEFAULT;
        int fullscreen = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;
        int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
        assertTrue(KobaltActivity.libraryBarsNeedRestore(false, normal, light, false));
        assertTrue(KobaltActivity.libraryBarsNeedRestore(true, fullscreen, light, false));
        assertTrue(KobaltActivity.libraryBarsNeedRestore(true, normal, 0, false));
        assertTrue(KobaltActivity.libraryBarsNeedRestore(true, normal, light, true));
        assertFalse(KobaltActivity.libraryBarsNeedRestore(true, normal, light, false));
        assertFalse(KobaltActivity.libraryBarsNeedRestore(true, normal, 0, true));
    }

    @Test public void legacyFullscreenDoesNotReserveHiddenBarsAfterQtRestoresItsFlags() {
        int expanded = View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE;
        int reading = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
        assertEquals(reading, KobaltActivity.legacyReadingFlags(reading | View.SYSTEM_UI_FLAG_LAYOUT_STABLE));
        assertEquals(reading, KobaltActivity.legacyReadingFlags(reading));
        assertEquals(expanded, KobaltActivity.legacyReadingFlags(expanded));
        assertEquals(expanded | View.SYSTEM_UI_FLAG_FULLSCREEN,
                KobaltActivity.legacyReadingFlags(expanded | View.SYSTEM_UI_FLAG_FULLSCREEN));
    }

    private static SharedPreferences.Editor filenameEditor(List<String> edits) {
        return (SharedPreferences.Editor) Proxy.newProxyInstance(
                SharedPreferences.Editor.class.getClassLoader(), new Class<?>[]{SharedPreferences.Editor.class},
                (proxy, method, args) -> {
                    switch (method.getName()) {
                        case "putString": edits.add(args[0] + "=" + args[1]); return proxy;
                        case "remove": edits.add("remove " + args[0]); return proxy;
                        case "apply": edits.add("apply"); return null;
                        default: throw new AssertionError(method.getName());
                    }
                });
    }

    @Test public void onlyAnAcceptedReimportChangesTheSyncFilename() {
        List<String> edits = new ArrayList<>();
        SharedPreferences.Editor editor = filenameEditor(edits);
        PickerDelivery picker = new PickerDelivery();
        for (String missing : new String[]{null, ""}) {
            edits.clear();
            KobaltActivity.rememberImportFilename(editor, "book", "Original.epub");
            Runnable accept = () -> KobaltActivity.rememberImportFilename(editor, "book", missing);
            long request = picker.beginImport();
            assertTrue(picker.stageImport(request, accept, null));
            assertTrue(picker.cancelImport());
            assertEquals(List.of("book=Original.epub", "apply"), edits);

            request = picker.beginImport();
            assertTrue(picker.stageImport(request, accept, null));
            assertTrue(picker.finishBook(request, true));
            assertEquals(List.of("book=Original.epub", "apply", "remove book", "apply"), edits);
        }
    }

    @Test public void unchangedFolderBookKeepsItsNameWhenTheProviderOmitsIt() throws Exception {
        TemporaryFolder cache = new TemporaryFolder();
        cache.create();
        try {
            File book = new File(cache.getRoot(), "cached.epub");
            String path = book.getAbsolutePath();
            PickerDelivery picker = new PickerDelivery();
            List<String> edits = new ArrayList<>();
            SharedPreferences.Editor editor = filenameEditor(edits);
            long first = picker.beginBook();
            assertTrue(LibraryFiles.cache(book, 3, 1700000000000L, () -> new ByteArrayInputStream(new byte[3]),
                    () -> picker.current(first)));
            assertTrue(KobaltActivity.stageLibraryFilename(picker, first, editor, path, "Original.epub"));
            assertTrue(picker.finishBook(first, true));
            for (String missing : new String[]{null, ""}) {
                long reopen = picker.beginBook();
                assertTrue(LibraryFiles.cache(book, book.length(), book.lastModified(),
                        () -> { throw new AssertionError("Reopened the provider stream"); },
                        () -> picker.current(reopen)));
                assertTrue(KobaltActivity.stageLibraryFilename(picker, reopen, editor, path, missing));
                assertTrue(picker.finishBook(reopen, true));
                assertEquals(List.of(path + "=Original.epub", "apply"), edits);
            }
        } finally {
            cache.delete();
        }
    }

    @Test public void supersededFolderOpensCannotChangeTheFilename() {
        PickerDelivery picker = new PickerDelivery();
        List<String> edits = new ArrayList<>();
        SharedPreferences.Editor editor = filenameEditor(edits);
        long querying = picker.beginBook();
        long pending = picker.beginBook();
        assertFalse(KobaltActivity.stageLibraryFilename(picker, querying, editor, "book", null));
        assertTrue(KobaltActivity.stageLibraryFilename(picker, pending, editor, "book", "Stale.epub"));
        long latest = picker.beginBook();
        assertFalse(picker.finishBook(pending, true));
        assertTrue(edits.isEmpty());
        assertTrue(KobaltActivity.stageLibraryFilename(picker, latest, editor, "book", "New.epub"));
        assertTrue(edits.isEmpty());
        assertTrue(picker.finishBook(latest, true));
        assertEquals(List.of("book=New.epub", "apply"), edits);
    }

    @Test public void earlyFolderResultsReachTheReadyLibraryOnce() {
        PickerDelivery picker = new PickerDelivery();
        List<String> received = new ArrayList<>();
        picker.folder(() -> received.add("early"));
        assertTrue(received.isEmpty());
        picker.markReady();
        picker.markReady();
        picker.folder(() -> received.add("ready"));
        assertEquals(List.of("early", "ready"), received);
    }

    @Test public void readinessDoesNotOpenASupersededImport() {
        PickerDelivery picker = new PickerDelivery();
        List<String> opened = new ArrayList<>();
        long first = picker.beginBook();
        picker.book(first, () -> opened.add("first"));
        long second = picker.beginBook();
        picker.markReady();
        picker.book(first, () -> opened.add("old callback"));
        assertTrue(opened.isEmpty());
        picker.book(second, () -> opened.add("second"));
        assertEquals(List.of("second"), opened);
    }

    @Test public void readinessOpensACurrentImportAndDestroyClearsPendingResults() {
        PickerDelivery picker = new PickerDelivery();
        List<String> received = new ArrayList<>();
        long first = picker.beginBook();
        picker.book(first, () -> received.add("first"));
        picker.markReady();
        assertEquals(List.of("first"), received);

        picker.destroy();
        long second = picker.beginBook();
        picker.book(second, () -> received.add("second"));
        picker.folder(() -> received.add("folder"));
        picker.destroy();
        assertFalse(picker.current(second));
        picker.markReady();
        assertEquals(List.of("first"), received);
    }

    @Test public void aMissingProviderLabelDoesNotRejectTheFolder() {
        assertEquals("Books", PickerDelivery.label("tree-id", () -> "Books"));
        assertEquals("tree-id", PickerDelivery.label("tree-id", () -> null));
        assertEquals("tree-id", PickerDelivery.label("tree-id", () -> {
            throw new SecurityException("Provider did not return a display name");
        }));
    }

    @Test public void aNonNullLoadingCursorRejectsTheFolderListing() {
        List<String> read = new ArrayList<>();
        Cursor cursor = listingCursor(read);
        String[] result = KobaltActivity.listLibraryFolder("tree", id -> cursor, id -> id,
                (providerCursor, key) -> {
                    assertSame(cursor, providerCursor);
                    return DocumentsContract.EXTRA_LOADING.equals(key) ? Boolean.TRUE : null;
                });
        assertNull(result);
        assertEquals(List.of("close"), read);
    }

    @Test public void aProviderErrorRejectsTheListingButACompleteEmptyFolderSucceeds() {
        List<String> read = new ArrayList<>();
        Cursor cursor = listingCursor(read);
        assertNull(KobaltActivity.listLibraryFolder("tree", id -> cursor, id -> id,
                (providerCursor, key) -> DocumentsContract.EXTRA_ERROR.equals(key) ? "Unavailable" : null));
        assertEquals(List.of("close"), read);

        read.clear();
        assertArrayEquals(new String[0], KobaltActivity.listLibraryFolder("tree", id -> cursor, id -> id,
                (providerCursor, key) -> null));
        assertEquals(List.of("moveToNext", "close"), read);
    }

    @Test public void onlyCompleteResourceListingsCanReplaceTheCache() throws Exception {
        List<String> read = new ArrayList<>();
        try (Cursor cursor = listingCursor(read)) {
            assertThrows(java.io.IOException.class, () -> KobaltActivity.listResourceFolder(cursor, id -> id,
                    (c, key) -> DocumentsContract.EXTRA_LOADING.equals(key) ? Boolean.TRUE : null));
            assertThrows(java.io.IOException.class, () -> KobaltActivity.listResourceFolder(cursor, id -> id,
                    (c, key) -> DocumentsContract.EXTRA_ERROR.equals(key) ? "Unavailable" : null));
            assertTrue(read.isEmpty());
            assertTrue(KobaltActivity.listResourceFolder(cursor, id -> id, (c, key) -> null).isEmpty());
            assertEquals(List.of("moveToNext"), read);
        }
    }

    @Test public void folderListingRecognizesBookSuffixesEvenWithGenericMimeTypes() {
        String[] names = {"Note.mD", "Text.txt", "Book.EPUB3", "Draft.MARKDOWN", ".hidden.md"};
        assertArrayEquals(new String[]{"0", "Note.mD", "0", "0", "1", "Text.txt", "0", "0", "2", "Book.EPUB3", "0", "0",
                "3", "Draft.MARKDOWN", "0", "0"}, KobaltActivity.listLibraryFolder(
                "tree", id -> bookCursor(new String[]{"0", "1", "2", "3", "4"}, names),
                id -> id, (c, key) -> null));
    }

    @Test public void aHiddenRowNeedsNoDocumentId() {
        for (String missing : new String[]{null, ""}) {
            assertArrayEquals(new String[]{"first", "A.epub", "0", "0"},
                    KobaltActivity.listLibraryFolder("tree",
                            id -> bookCursor(new String[]{"first", missing}, new String[]{"A.epub", ".nomedia"}),
                            id -> id, (c, key) -> null));
        }
    }

    @Test public void incompleteDocumentRowsDoNotRemoveBooksFromTheLibrary() {
        for (String missing : new String[]{null, ""}) {
            assertNull(KobaltActivity.listLibraryFolder("tree",
                    id -> bookCursor(new String[]{"first", missing}, new String[]{"A.epub", "B.epub"}),
                    id -> id, (c, key) -> null));
            assertNull(KobaltActivity.listLibraryFolder("tree",
                    id -> bookCursor(new String[]{"first", "second"}, new String[]{"A.epub", missing}),
                    id -> id, (c, key) -> null));
        }
    }

    @Test public void missingFolderTypeCannotMakeANestedBookDisappear() {
        assertArrayEquals(new String[]{"book", "Nested.epub", "0", "0"},
                nestedListing(DocumentsContract.Document.MIME_TYPE_DIR));
        assertNull(nestedListing(null));
        assertNull(nestedListing(""));
    }

    private static String[] nestedListing(String type) {
        return KobaltActivity.listLibraryFolder("root", id -> "root".equals(id)
                ? bookCursor(new String[]{"folder"}, new String[]{"Shelf"}, type)
                : bookCursor(new String[]{"book"}, new String[]{"Nested.epub"}),
                id -> id, (c, key) -> null);
    }

    private static Cursor bookCursor(String[] ids, String[] names) {
        return bookCursor(ids, names, "application/octet-stream");
    }

    private static Cursor bookCursor(String[] ids, String[] names, String type) {
        int[] row = {-1};
        return (Cursor) Proxy.newProxyInstance(Cursor.class.getClassLoader(),
                new Class<?>[] {Cursor.class}, (proxy, method, args) -> {
                    switch (method.getName()) {
                        case "moveToNext": return ++row[0] < names.length;
                        case "getString":
                            int column = (Integer) args[0];
                            if (column == 0) return ids[row[0]];
                            return column == 1 ? names[row[0]] : type;
                        case "isNull": return true;
                        case "close": return null;
                        default: throw new AssertionError(method.getName());
                    }
                });
    }

    private static Cursor listingCursor(List<String> read) {
        return (Cursor) Proxy.newProxyInstance(Cursor.class.getClassLoader(),
                new Class<?>[] {Cursor.class}, (proxy, method, args) -> {
                    String name = method.getName();
                    read.add(name);
                    if ("close".equals(name)) return null;
                    if ("moveToNext".equals(name)) return false;
                    throw new AssertionError("Unexpected cursor call: " + name);
                });
    }

    @Test public void anAmbiguousSurfaceSnapshotDoesNotSelectATarget() {
        BooxRefresh.SurfaceSearch<String> initial = new BooxRefresh.SurfaceSearch<>();
        assertNull(initial.only());
        assertTrue(initial.add("old surface"));
        assertEquals("old surface", initial.only());
        assertFalse(initial.add("new surface"));
        assertNull(initial.only());

        BooxRefresh.SurfaceSearch<String> subsequent = new BooxRefresh.SurfaceSearch<>();
        assertTrue(subsequent.add("new surface"));
        assertEquals("new surface", subsequent.only());
    }
}
