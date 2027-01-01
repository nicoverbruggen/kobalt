#include "book_metadata.h"
#include "publication/fiction_book.h"
#include "publication/local_resources.h"
#include "publication/metadata_direction.h"
#include "publication/book_cover.h"
#include "publication/publication.h"
#include "publication/zip_resource.h"
#include <QDir>
#include <QImageReader>
#include <QUrl>
#include <QXmlStreamReader>
#include <utility>

namespace kobalt::library {
QImage readShelfCover(const QString &path)
{
    QImageReader reader(path);
    const auto size = reader.size();
    return size.isValid() && size.width() <= 1024 && size.height() <= 1024 ? reader.read()
                                                                           : QImage();
}

namespace {
constexpr qint64 xmlLimit = 2 * 1024 * 1024, imageLimit = 8 * 1024 * 1024;

QByteArray member(QIODevice &source, const Publication &publication, const QString &name,
                  qint64 limit)
{
    if (publication.sizes().value(name, -1) < 0 || publication.sizes().value(name) > limit)
        return {};
    ZipResource stream;
    if (!stream.open(source, name, limit))
        return {};
    QByteArray bytes;
    while (stream.valid() && !stream.finished())
        bytes += stream.next();
    return stream.valid() && stream.finished() ? bytes : QByteArray();
}

// A package path relative to the package document, without escaping the archive.
QString resolve(const QString &package, const QString &href)
{
    const auto decoded = QUrl::fromPercentEncoding(href.section('#', 0, 0).toUtf8());
    if (decoded.isEmpty() || decoded.contains(':'))
        return {};
    const auto base = package.contains('/') ? package.section('/', 0, -2) + '/' : QString();
    const auto path = QDir::cleanPath(base + decoded);
    return path.startsWith("../") || path == ".." || path.startsWith('/') ? QString() : path;
}

QString clean(QString text)
{
    return text.simplified().left(1024);
}

struct Package
{
    QString title, author, coverHref, series;
    QJsonObject information;
    double seriesIndex = 0;
};

QString fieldDirection(const QXmlStreamAttributes &attributes, const QString &inherited)
{
    const auto value = attributes.value("dir");
    if (value == QStringLiteral("rtl"))
        return QStringLiteral("r");
    if (value == QStringLiteral("ltr"))
        return QStringLiteral("l");
    return value == QStringLiteral("auto") ? QString() : inherited;
}

double position(const QString &text)
{
    bool ok = false;
    const double value = text.trimmed().toDouble(&ok);
    return ok && value > 0 && value < 1e6 ? value : 0;
}

Package readPackage(const QByteArray &bytes)
{
    Package result;
    QXmlStreamReader xml(bytes);
    QString coverId, calibreSeries, calibreIndex;
    QString packageDirection, creatorDirections;
    QStringList authors;
    bool inMetadata = false, packageMetadataRead = false;
    // EPUB 3 collections: their names, types and positions by id.
    QMap<QString, QString> collections, collectionTypes, positions;
    QStringList collectionOrder;
    QMap<QString, QString> hrefs;
    while (!xml.atEnd()) {
        xml.readNext();
        // Entity expansion can multiply a small document; refuse it.
        if (xml.tokenType() == QXmlStreamReader::DTD
            || xml.tokenType() == QXmlStreamReader::EntityReference)
            return {};
        if (inMetadata && xml.isEndElement() && xml.name() == QStringLiteral("metadata")) {
            inMetadata = false;
            packageMetadataRead = true;
        }
        if (!xml.isStartElement())
            continue;
        const auto name = xml.name().toString();
        const auto attributes = xml.attributes();
        if (name == "package") {
            packageDirection = fieldDirection(attributes, {});
        } else if (name == "metadata" && !packageMetadataRead) {
            inMetadata = true;
        } else if (inMetadata && name == "title"
                   && xml.namespaceUri() == QStringLiteral("http://purl.org/dc/elements/1.1/")) {
            const auto direction = fieldDirection(attributes, packageDirection);
            const auto text = clean(xml.readElementText(QXmlStreamReader::IncludeChildElements));
            if (result.title.isEmpty() && !text.isEmpty()) {
                result.title = text;
                if (!direction.isEmpty())
                    result.information.insert("titleDirection", direction);
            }
        } else if (inMetadata && name == "creator"
                   && xml.namespaceUri() == QStringLiteral("http://purl.org/dc/elements/1.1/")) {
            const auto direction = fieldDirection(attributes, packageDirection);
            const auto text = clean(xml.readElementText(QXmlStreamReader::IncludeChildElements));
            if (!text.isEmpty()) {
                authors.append(text);
                creatorDirections += direction.isEmpty() ? QStringLiteral("a") : direction;
            }
        } else if (name == "meta" && attributes.value("name") == QStringLiteral("cover")) {
            coverId = attributes.value("content").toString();
        } else if (name == "meta" && attributes.value("name") == QStringLiteral("calibre:series")) {
            calibreSeries = clean(attributes.value("content").toString());
        } else if (name == "meta"
                   && attributes.value("name") == QStringLiteral("calibre:series_index")) {
            calibreIndex = attributes.value("content").toString();
        } else if (name == "meta"
                   && attributes.value("property") == QStringLiteral("belongs-to-collection")) {
            const auto id = attributes.value("id").toString();
            const auto text = clean(xml.readElementText(QXmlStreamReader::IncludeChildElements));
            if (!id.isEmpty() && !text.isEmpty()) {
                collections.insert(id, text);
                collectionOrder.append(id);
            }
        } else if (name == "meta" && attributes.value("refines").startsWith(QLatin1Char('#'))) {
            const auto id = attributes.value("refines").mid(1).toString();
            const auto property = attributes.value("property");
            if (property == QStringLiteral("collection-type"))
                collectionTypes.insert(
                        id, xml.readElementText(QXmlStreamReader::IncludeChildElements).trimmed());
            else if (property == QStringLiteral("group-position"))
                positions.insert(id, xml.readElementText(QXmlStreamReader::IncludeChildElements));
        } else if (name == "item") {
            const auto href = attributes.value("href").toString();
            hrefs.insert(attributes.value("id").toString(), href);
            // EPUB 3 marks the cover in the manifest itself.
            if (attributes.value("properties").toString().split(' ').contains("cover-image"))
                result.coverHref = href;
        }
    }
    if (xml.hasError())
        return {};
    result.author = authors.join(", ");
    if (creatorDirections.contains('l') || creatorDirections.contains('r'))
        result.information.insert("authorText",
                                  directedCreators(authors, creatorDirections).left(1024));
    // A collection marked as a set is not a series.
    for (const auto &id : collectionOrder)
        if (collectionTypes.value(id, QStringLiteral("series")) == QStringLiteral("series")) {
            result.series = collections.value(id);
            result.seriesIndex = position(positions.value(id));
            break;
        }
    if (result.series.isEmpty() && !calibreSeries.isEmpty()) {
        result.series = calibreSeries;
        result.seriesIndex = position(calibreIndex);
    }
    if (result.coverHref.isEmpty() && !coverId.isEmpty())
        result.coverHref = hrefs.value(coverId);
    if (result.coverHref.isEmpty())
        for (auto it = hrefs.begin(); it != hrefs.end(); ++it)
            if (it.key().compare("cover", Qt::CaseInsensitive) == 0
                || it.key().compare("cover-image", Qt::CaseInsensitive) == 0)
                result.coverHref = it.value();
    return result;
}

bool validTransferEpub(QIODevice &source)
{
    Publication publication;
    QString error;
    if (!publication.inspect(source, &error) || publication.protectedBook())
        return false;
    const auto package = Publication::packagePath(
            member(source, publication, "META-INF/container.xml", xmlLimit));
    if (package.isEmpty())
        return false;
    // Shelf metadata tolerates incomplete books. For an upload, require a
    // well-formed package with a spine pointing to actual content. Avoid
    // decoding covers or loading chapters while the upload is pending.
    QXmlStreamReader xml(member(source, publication, package, xmlLimit));
    QSet<QString> items;
    QString section;
    bool content = false;
    int depth = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD() || xml.isEntityReference())
            return false;
        if (xml.isEndElement())
            --depth;
        if (!xml.isStartElement())
            continue;
        ++depth;
        if (depth == 1 && xml.name() != QStringLiteral("package"))
            return false;
        if (depth == 2)
            section = xml.name().toString();
        if (depth != 3)
            continue;
        if (section == "manifest" && xml.name() == QStringLiteral("item")) {
            const auto id = xml.attributes().value("id").toString();
            const auto path = resolve(package, xml.attributes().value("href").toString());
            if (!id.isEmpty() && publication.sizes().value(path) > 0)
                items.insert(id);
        } else if (section == "spine" && xml.name() == QStringLiteral("itemref")
                   && items.contains(xml.attributes().value("idref").toString())) {
            content = true;
        }
    }
    return content && !xml.hasError();
}

} // namespace

const QStringList &localBookExtensions()
{
    // Opt formats into Wi-Fi explicitly. Match the compound KePub suffix first.
    static const QStringList extensions{ ".kepub.epub", ".epub", ".epub3", ".fb2",
                                         ".fb2.zip",    ".txt",  ".md",    ".markdown" };
    return extensions;
}

int bookExtensionStart(const QString &name)
{
    for (const auto &suffix : localBookExtensions())
        if (name.endsWith(suffix, Qt::CaseInsensitive))
            return int(name.size() - suffix.size());
    return -1;
}

BookPreview::Result inspectTransferBook(QIODevice &source, const QString &name,
                                        const std::atomic_bool *cancelled)
{
    using Result = BookPreview::Result;
    const auto *provider = BookProviders::builtIn().resolve({ name });
    if (!provider)
        return Result::Unreadable;
    if (provider->isLocalEpub())
        return validTransferEpub(source) ? Result::Ok : Result::Unreadable;
    return provider->preview ? readBookMetadata(source, name, {}, cancelled).result
                             : Result::Unreadable;
}

BookMetadata readBookMetadata(QIODevice &source, const QString &name, QSize maxCover,
                              const std::atomic_bool *cancelled, BookInspection *failure)
{
    const auto *provider = BookProviders::builtIn().resolve({ name });
    if (cancelled && provider && provider->id == "fb2")
        return previewFictionBook(source, name, maxCover, cancelled);
    if (provider && provider->preview)
        return provider->preview(source, name, maxCover);
    return readBookMetadata(source, maxCover, failure);
}

BookMetadata readBookMetadata(QIODevice &source, QSize maxCover, BookInspection *failure)
{
    BookMetadata metadata;
    Publication publication;
    if (!publication.inspect(source, nullptr, failure ? &failure->result : nullptr)
        || publication.protectedBook()) {
        if (publication.protectedBook())
            metadata.result = BookMetadata::Result::Protected;
        if (failure) {
            failure->size = source.size();
            failure->publication = std::move(publication);
        }
        return metadata;
    }
    return readBookMetadata(source, publication, maxCover);
}

BookMetadata readBookMetadata(QIODevice &source, const Publication &publication, QSize maxCover)
{
    BookMetadata metadata;
    const auto package = Publication::packagePath(
            member(source, publication, "META-INF/container.xml", xmlLimit));
    if (package.isEmpty())
        return metadata;
    const auto document = member(source, publication, package, xmlLimit);
    if (document.isEmpty())
        return metadata;
    const auto parsed = readPackage(document);
    metadata.result = BookMetadata::Result::Ok;
    metadata.title = parsed.title;
    metadata.author = parsed.author;
    metadata.information = parsed.information;
    metadata.series = parsed.series;
    metadata.seriesIndex = parsed.seriesIndex;
    const auto cover = resolve(package, parsed.coverHref);
    if (!cover.isEmpty())
        metadata.cover = decodeCover(member(source, publication, cover, imageLimit), maxCover);
    return metadata;
}
} // namespace kobalt::library
