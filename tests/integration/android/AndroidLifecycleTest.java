package org.kobalt.android;

import android.database.Cursor;
import android.provider.DocumentsContract;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;
import static org.junit.Assert.*;

public class AndroidLifecycleTest {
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
        int[] row = {-1};
        Cursor cursor = (Cursor) Proxy.newProxyInstance(Cursor.class.getClassLoader(),
                new Class<?>[] {Cursor.class}, (proxy, method, args) -> {
                    switch (method.getName()) {
                        case "moveToNext": return ++row[0] < names.length;
                        case "getString":
                            int column = (Integer) args[0];
                            if (column == 0) return Integer.toString(row[0]);
                            return column == 1 ? names[row[0]] : "application/octet-stream";
                        case "isNull": return true;
                        case "close": return null;
                        default: throw new AssertionError(method.getName());
                    }
                });
        assertArrayEquals(new String[]{"0", "Note.mD", "0", "0", "2", "Book.EPUB3", "0", "0",
                "3", "Draft.MARKDOWN", "0", "0"}, KobaltActivity.listLibraryFolder(
                "tree", id -> cursor, id -> id, (c, key) -> null));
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
