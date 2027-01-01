package org.kobalt.android;

import java.io.*;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.function.BooleanSupplier;

// The importer owns both kinds of copy. Only a folder book can evict the cache.
final class LibraryFiles {
    static final long MAX_IMPORT_BYTES = 1024L * 1024 * 1024;
    interface Source { InputStream open() throws IOException; }

    static String extension(String name) {
        if (name == null) return "";
        int dot = name.lastIndexOf('.');
        if (dot <= 0) return "";
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        if (lower.length() > 8 && lower.endsWith(".fb2.zip")) return ".fb2.zip";
        String suffix = lower.substring(lower.lastIndexOf('.'));
        switch (suffix) {
            case ".txt": case ".fb2": case ".md": case ".markdown": case ".epub": case ".epub3": return suffix;
            default: return "";
        }
    }

    private static boolean markdownType(String type) {
        return "text/markdown".equals(type) || "text/x-markdown".equals(type);
    }

    static String importExtension(String name, String... types) throws IOException {
        String suffix = extension(name);
        if (!suffix.isEmpty()) return suffix;
        for (String type : types) {
            if (markdownType(type)) return ".md";
            if ("application/x-fictionbook+xml".equals(type)) return ".fb2";
            if ("application/epub+zip".equals(type)) return ".epub";
        }
        if (name == null || name.isEmpty())
            for (String type : types)
                if ("text/plain".equals(type)) return ".txt";
        throw new IOException("Choose an EPUB, Markdown, FB2, FB2.ZIP or TXT file.");
    }

    static boolean cache(File target, long size, long modified, Source source, BooleanSupplier current)
            throws IOException {
        if (!current.getAsBoolean()) return false;
        File folder = target.getParentFile();
        if (folder == null || (!folder.isDirectory() && !folder.mkdirs())) throw new IOException("Cannot create the book cache");
        if (modified <= 0 || !target.isFile() || target.length() != size || target.lastModified() != modified) {
            File temporary = File.createTempFile("library-", ".part", folder);
            try {
                if (!copy(source, temporary, null, 0, current)) return false;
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
                if (other.equals(target) || extension(other.getName()).isEmpty()) continue;
                if (!current.getAsBoolean()) return false;
                other.delete();
            }
        }
        return current.getAsBoolean();
    }

    static final class Import {
        final File file;
        private final boolean created;

        Import(File file, boolean created) {
            this.file = file;
            this.created = created;
        }

        void discard() {
            if (created) file.delete();
        }
    }

    static Import importBook(File books, String name, String type, String intentType, Source source, BooleanSupplier current)
            throws IOException, NoSuchAlgorithmException {
        String suffix = importExtension(name, type, intentType);
        if (!books.isDirectory() && !books.mkdirs()) throw new IOException("Cannot create book storage");
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        File temporary = File.createTempFile("import-", ".part", books);
        try {
            if (!copy(source, temporary, hash, MAX_IMPORT_BYTES, current)) return null;
            StringBuilder key = new StringBuilder();
            for (byte value : hash.digest()) key.append(String.format(java.util.Locale.ROOT, "%02x", value & 255));
            // Earlier readers used the Markdown MIME type for shares named *.txt.
            // Reuse that private path only when the content and type both match.
            if (suffix.equals(".txt") && (markdownType(type) || markdownType(intentType))) {
                for (String extension : new String[]{".md", ".markdown"}) {
                    File previous = new File(books, key + extension);
                    if (previous.isFile()) return new Import(previous, false);
                }
            }
            File destination = new File(books, key + suffix);
            if (destination.isFile()) return new Import(destination, false);
            // Progress and annotations follow the private path. Beta 12 always used .epub.
            String alternate = markdown(suffix)
                    ? (suffix.equals(".md") ? ".markdown" : ".md")
                    : suffix.equals(".epub") ? ".epub3" : suffix.equals(".epub3") ? ".epub" : suffix;
            File alias = new File(books, key + alternate);
            if (alias.isFile()) return new Import(alias, false);
            if (!temporary.renameTo(destination)) throw new IOException("Cannot save this document");
            return new Import(destination, true);
        } finally {
            temporary.delete();
        }
    }

    private static boolean markdown(String suffix) {
        return suffix.equals(".md") || suffix.equals(".markdown");
    }

    // A folder document can grow between the scan and the provider read.
    private static boolean copy(Source source, File temporary, MessageDigest hash, long limit, BooleanSupplier current)
            throws IOException {
        try (InputStream input = source.open(); FileOutputStream output = new FileOutputStream(temporary)) {
            if (input == null) throw new IOException(hash == null ? "Cannot read this book" : "Cannot read this document");
            byte[] buffer = new byte[65536];
            long total = 0;
            int count;
            while ((count = input.read(buffer)) != -1) {
                if (!current.getAsBoolean()) return false;
                total += count;
                if (limit > 0 && total > limit) throw new IOException("Imported files must be 1 GiB or smaller.");
                if (hash != null) hash.update(buffer, 0, count);
                output.write(buffer, 0, count);
            }
            if (hash != null && total == 0) throw new IOException("This document is empty");
            output.getFD().sync();
        }
        // A provider can block on the final read or close while the user presses Back.
        return current.getAsBoolean();
    }
}
