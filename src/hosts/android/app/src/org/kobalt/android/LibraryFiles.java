package org.kobalt.android;

import java.io.*;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.function.BooleanSupplier;

// The importer owns both kinds of copy. Only a folder book can evict the cache.
final class LibraryFiles {
    private static final long MAX_BOOK_BYTES = 128L * 1024 * 1024;
    interface Source { InputStream open() throws IOException; }

    static boolean cache(File target, long size, long modified, Source source, BooleanSupplier current)
            throws IOException {
        if (!current.getAsBoolean()) return false;
        File folder = target.getParentFile();
        if (folder == null || (!folder.isDirectory() && !folder.mkdirs())) throw new IOException("Cannot create the book cache");
        if (modified <= 0 || !target.isFile() || target.length() != size || target.lastModified() != modified) {
            File temporary = File.createTempFile("library-", ".part", folder);
            try {
                if (!copy(source, temporary, null, current)) return false;
                // A provider can replace a document with an older one.
                temporary.setLastModified(Math.max(0L, modified));
                if (!current.getAsBoolean()) return false;
                if (!temporary.renameTo(target)) throw new IOException("Cannot save this book");
            } finally {
                temporary.delete();
            }
        }
        File[] others = folder.listFiles();
        if (others != null) {
            for (File other : others) {
                if (other.equals(target) || !other.getName().endsWith(".epub")) continue;
                if (!current.getAsBoolean()) return false;
                other.delete();
            }
        }
        return current.getAsBoolean();
    }

    static File importBook(File books, Source source, BooleanSupplier current)
            throws IOException, NoSuchAlgorithmException {
        if (!books.isDirectory() && !books.mkdirs()) throw new IOException("Cannot create book storage");
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        File temporary = File.createTempFile("import-", ".part", books);
        try {
            if (!copy(source, temporary, hash, current)) return null;
            StringBuilder key = new StringBuilder();
            for (byte value : hash.digest()) key.append(String.format(java.util.Locale.ROOT, "%02x", value & 255));
            File destination = new File(books, key + ".epub");
            if (!destination.exists() && !temporary.renameTo(destination)) throw new IOException("Cannot save this document");
            return destination;
        } finally {
            temporary.delete();
        }
    }

    // Private imports have a size limit and a content hash. Folder copies use provider metadata.
    private static boolean copy(Source source, File temporary, MessageDigest hash, BooleanSupplier current)
            throws IOException {
        try (InputStream input = source.open(); FileOutputStream output = new FileOutputStream(temporary)) {
            if (input == null) throw new IOException(hash == null ? "Cannot read this book" : "Cannot read this document");
            byte[] buffer = new byte[65536];
            long total = 0;
            int count;
            while ((count = input.read(buffer)) != -1) {
                if (!current.getAsBoolean()) return false;
                if (hash != null) {
                    total += count;
                    if (total > MAX_BOOK_BYTES) throw new IOException("EPUB exceeds the 128 MiB import limit");
                    hash.update(buffer, 0, count);
                }
                output.write(buffer, 0, count);
            }
            if (hash != null && total == 0) throw new IOException("This document is empty");
            output.getFD().sync();
        }
        // A provider can block on the final read or close while the user presses Back.
        return current.getAsBoolean();
    }
}
