#pragma once
// Packaging for synthetic EPUBs. A test supplies its chapters and resources,
// which hold the scenario; epub() adds the mimetype, container and package
// document, and memoryResources() serves the files to the engine. Tests whose
// package document is itself the subject keep writing it by hand.
#include "engine/blaze/adapter/engine_document.h"
#include "publication/resource_cache.h"
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <atomic>
#include <memory>
#include <utility>

namespace kobalt::test {
using BookFiles = QMap<QString, QByteArray>;

struct EpubPackage
{
    EpubPackage(QByteArray title = {}, QByteArray language = {})
        : title(std::move(title)), language(std::move(language))
    {
    }

    QByteArray title;
    QByteArray language;
    QByteArray version = "2.0";
    // Chapter paths in reading order. Empty: the only XHTML file.
    QStringList spine;
    // Attributes of the spine element, such as page-progression-direction='rtl'.
    QByteArray spineAttributes;
};

// Unique for the plain file names tests use. Paths that differ only in
// punctuation, or names that start with a digit, need a hand-written package.
inline QByteArray epubItemId(const QString &path)
{
    return QString(path).replace(QRegularExpression("[^A-Za-z0-9]"), "-").toUtf8();
}

inline QByteArray epubMediaType(const QString &path)
{
    const auto name = path.toLower();
    if (name.endsWith(".xhtml") || name.endsWith(".html"))
        return "application/xhtml+xml";
    if (name.endsWith(".svg"))
        return "image/svg+xml";
    if (name.endsWith(".png"))
        return "image/png";
    if (name.endsWith(".jpg") || name.endsWith(".jpeg"))
        return "image/jpeg";
    if (name.endsWith(".gif"))
        return "image/gif";
    if (name.endsWith(".css"))
        return "text/css";
    if (name.endsWith(".otf"))
        return "font/otf";
    if (name.endsWith(".ttf"))
        return "font/ttf";
    if (name.endsWith(".ncx"))
        return "application/x-dtbncx+xml";
    return "application/octet-stream";
}

// Adds the mimetype, the container and book.opf, which lists every file in
// path order.
inline BookFiles epub(BookFiles files, const EpubPackage &package = {})
{
    QByteArray manifest, spine;
    QStringList chapters = package.spine;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        manifest += "<item id='" + epubItemId(it.key()) + "' href='" + it.key().toUtf8()
                + "' media-type='" + epubMediaType(it.key()) + "'/>";
        if (package.spine.isEmpty() && epubMediaType(it.key()) == "application/xhtml+xml")
            chapters.append(it.key());
    }
    // Several chapters need their reading order.
    if (package.spine.isEmpty() && chapters.size() != 1)
        qFatal("epub(): name the spine of a book without exactly one chapter");
    for (const auto &chapter : chapters)
        if (!files.contains(chapter))
            qFatal("epub(): the spine names a missing file: %s", qPrintable(chapter));
    for (const auto &chapter : chapters)
        spine += "<itemref idref='" + epubItemId(chapter) + "'/>";
    QByteArray metadata;
    if (!package.title.isEmpty())
        metadata += "<title>" + package.title + "</title>";
    if (!package.language.isEmpty())
        metadata += "<language>" + package.language + "</language>";
    files["mimetype"] = "application/epub+zip";
    files["META-INF/container.xml"] =
            "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'>"
            "<rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/>"
            "</rootfiles></container>";
    files["book.opf"] = "<package xmlns='http://www.idpf.org/2007/opf' version='" + package.version
            + "'>"
            + (metadata.isEmpty() ? QByteArray("<metadata/>")
                                  : "<metadata>" + metadata + "</metadata>")
            + "<manifest>" + manifest + "</manifest><spine"
            + (package.spineAttributes.isEmpty() ? QByteArray() : ' ' + package.spineAttributes)
            + ">" + spine + "</spine></package>";
    return files;
}

inline QMap<QString, qint64> resourceSizes(const BookFiles &files)
{
    QMap<QString, qint64> sizes;
    for (auto it = files.cbegin(); it != files.cend(); ++it)
        sizes[it.key()] = it.value().size();
    return sizes;
}

// Serves the files from memory, as a ZIP reader would.
inline std::shared_ptr<ResourceCache> memoryResources(const BookFiles &files)
{
    return std::make_shared<ResourceCache>(
            files.keys(),
            [files](const QString &name, const ResourceCache::Sink &sink, QString *) {
                const auto bytes = files.value(name);
                return sink(bytes.constData(), bytes.size());
            },
            std::make_shared<std::atomic_bool>(false));
}
} // namespace kobalt::test
