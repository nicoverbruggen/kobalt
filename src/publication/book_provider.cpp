#include "book_provider.h"
#include "support/document_title.h"
#include "local_resources.h"
#include "fiction_book.h"
#include "whole_book_memory.h"
#include "support/strings.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <utility>

namespace kobalt {
QString bookSuffix(const QString &path)
{
    return path.endsWith(".fb2.zip", Qt::CaseInsensitive) ? path.right(7)
                                                          : QFileInfo(path).suffix();
}

namespace {
bool supportsEpub(const BookRequest &request)
{
    return request.mediaType == QLatin1String("application/epub+zip")
            || request.mediaType == QLatin1String("application/x-kobo-epub+zip");
}

std::unique_ptr<native::PublicationEndpoint> openEpub(const BookRequest &request,
                                                      BookInspection *inspection, QString *error)
{
    return native::openLocalPublication(request.path, error, inspection);
}

using Format = ResourceCache::Format;

QByteArray readDocument(QIODevice &file, Format format, BookPreview::Result &result)
{
    const qint64 limit = documentByteBudget();
    const auto deferred = [&result] {
        result = BookPreview::Result::Deferred;
        return QByteArray();
    };
    QByteArray text;
    const auto size = file.size();
    if (size > limit)
        return deferred();
    if (file.isSequential() || size < 0) {
        while (!file.atEnd()) {
            const auto block = file.read(qMin(ResourceCache::blockBytes, limit + 1 - text.size()));
            if (block.isEmpty())
                return {};
            text += block;
            if (text.size() > limit)
                return deferred();
        }
    } else {
        text = file.read(size);
        if (!file.atEnd() || text.size() != size)
            return {};
    }
    if (text.isEmpty())
        return {};
    if (text.startsWith("\xef\xbb\xbf"))
        text.remove(0, 3);
    // A printed page break in plain text separates lines in the reflowed book.
    if (format == Format::PlainText)
        text.replace('\f', '\n');
    for (const auto byte : text) {
        if (uchar(byte) < 32 && byte != '\n' && byte != '\r' && byte != '\t')
            return {};
    }
    const auto decoded = QString::fromUtf8(text);
    if (decoded.trimmed().isEmpty() || decoded.toUtf8() != text)
        return {};
    return text;
}

BookPreview documentPreview(QIODevice &file, const QString &name, QSize maxCover,
                            ResourceCache::Format format)
{
    if (format == Format::FictionBook)
        return previewFictionBook(file, name, maxCover);
    BookPreview preview;
    const auto text = readDocument(file, format, preview.result);
    if (text.isEmpty())
        return preview.result == BookPreview::Result::Deferred ? preview : BookPreview{};
    preview.result = BookPreview::Result::Ok;
    if (preview.title.isEmpty())
        preview.title = documentTitle(name);
    preview.fingerprint = Publication::document(QFileInfo(name).fileName(), text).fingerprint();
    return preview;
}

class StandaloneDocument final : public native::PublicationEndpoint
{
public:
    StandaloneDocument(QString name, QByteArray bytes, ResourceCache::Format format)
        : name_(std::move(name)), bytes_(std::move(bytes)), format_(format)
    {
    }

    int port() const override { return 0; }

    bool active() const override { return true; }

    ResourceFactory resources(std::shared_ptr<SourceLease> lease) const override
    {
        // Only the inspected document is visible. A link or image
        // cannot ask the host to fetch a URL or open a neighbouring file.
        return [name = name_, bytes = bytes_, format = format_,
                lease = std::move(lease)](const QMap<QString, qint64> &, const QString &,
                                          std::shared_ptr<std::atomic_bool>) {
            ResourceCache::Access access;
            access.format = format;
            access.cancelled = [lease] { return !lease || lease->revoked(); };
            access.document = bytes;
            return std::make_shared<ResourceCache>(QStringList{ name }, std::move(access));
        };
    }

private:
    QString name_;
    QByteArray bytes_;
    ResourceCache::Format format_;
};

std::unique_ptr<native::PublicationEndpoint> openDocument(const BookRequest &request,
                                                          BookInspection *inspection,
                                                          QString *error, Format format,
                                                          const DocumentConverter &convert = {})
{
    if (inspection) {
        // The provider key is an input. All other fields describe this attempt.
        auto key = std::move(inspection->providerCacheKey);
        *inspection = {};
        inspection->providerCacheKey = std::move(key);
    }
    if (error)
        error->clear();
    QFile file(request.path);
    const QFileInfo info(file);
    QByteArray text;
    auto result = BookPreview::Result::Unreadable;
    std::unique_ptr<native::PublicationEndpoint> endpoint;
    if (file.open(QIODevice::ReadOnly)) {
        if (format == Format::FictionBook)
            endpoint = openFictionBook(file, request, inspection, text, result);
        else
            text = readDocument(file, format, result);
    }
    if (!text.isEmpty() && convert) {
        auto output = convert(text);
        QBuffer buffer(&output);
        text = buffer.open(QIODevice::ReadOnly) ? readDocument(buffer, format, result)
                                                : QByteArray();
    }
    if (!endpoint && text.isEmpty()) {
        const bool deferred = result == BookPreview::Result::Deferred;
        const auto *reason = deferred ? "error.publication_exceeds_the_memory_limit"
                                      : "error.cannot_read_the_publication";
        if (deferred && inspection)
            inspection->result = OpeningResult::failed(OpeningFailureKind::HostUnavailable, reason);
        if (error)
            *error = strings::get(reason);
        return {};
    }
    if (inspection) {
        inspection->path = request.path;
        inspection->modified = info.lastModified();
        inspection->size = info.size();
        if (!endpoint)
            inspection->publication = Publication::document(info.fileName(), text);
        if (format != Format::FictionBook && request.documentInspected) {
            const auto filenameDigest = [&](const QString &name) {
                QCryptographicHash hash(QCryptographicHash::Sha256);
                hash.addData(QByteArray("document\0", 9) + name.toUtf8() + '\0');
                hash.addData(text);
                return hash.result().toHex();
            };
            inspection->filenameFingerprint = filenameDigest(info.fileName());
            request.documentInspected(inspection->publication.fingerprint(), filenameDigest);
        }
    }
    if (endpoint)
        return endpoint;
    return std::make_unique<StandaloneDocument>(info.fileName(), std::move(text), format);
}

BookProvider documentProvider(const QByteArray &id, const QStringList &extensions, Format format)
{
    return { id,
             BookAccess::Local,
             {},
             [format](const BookRequest &request, BookInspection *inspection, QString *error) {
                 return openDocument(request, inspection, error, format);
             },
             extensions,
             [format](QIODevice &file, const QString &name, QSize size) {
                 return documentPreview(file, name, size, format);
             },
             BookProvider::Input::Document };
}
} // namespace

std::unique_ptr<native::PublicationEndpoint> openTextDocument(const BookRequest &request,
                                                              BookInspection *inspection,
                                                              QString *error,
                                                              const DocumentConverter &convert)
{
    return openDocument(request, inspection, error, Format::Markdown, convert);
}

BookProviders::BookProviders()
{
    add({ "epub", BookAccess::Local, supportsEpub, openEpub, { "epub", "epub3" } });
    add(documentProvider("markdown", { "md", "markdown" }, Format::Markdown));
    add(documentProvider("fb2", { "fb2", "fb2.zip" }, Format::FictionBook));
    add(documentProvider("txt", { "txt" }, Format::PlainText));
}

const BookProviders &BookProviders::builtIn()
{
    static const BookProviders registry;
    return registry;
}

bool BookProviders::add(BookProvider provider)
{
    if (provider.id.isEmpty() || (!provider.supports && provider.extensions.isEmpty())
        || !provider.open)
        return false;
    for (const auto &existing : providers) {
        if (existing.id == provider.id)
            return false;
    }
    providers.push_back(std::move(provider));
    return true;
}

bool BookProviders::hasNativeProvider() const
{
    for (const auto &provider : providers)
        if (provider.access == BookAccess::Native)
            return true;
    return false;
}

QStringList BookProviders::additionalIds() const
{
    // Every registry starts with the same built-in providers.
    QStringList ids;
    for (int i = builtIn().count(); i < count(); ++i)
        ids.append(QString::fromLatin1(providers[i].id));
    ids.sort();
    return ids;
}

QStringList BookProviders::extensions() const
{
    QStringList result;
    for (const auto &provider : providers)
        result.append(provider.extensions);
    result.removeDuplicates();
    return result;
}

const BookProvider *BookProviders::resolve(const BookRequest &request) const
{
    const auto suffix = bookSuffix(request.path);
    for (const auto &provider : providers) {
        if (provider.access != request.access)
            continue;
        if (request.mediaType.isEmpty() && !provider.extensions.isEmpty()) {
            if (provider.extensions.contains(suffix, Qt::CaseInsensitive))
                return &provider;
        } else if (provider.supports && provider.supports(request)) {
            return &provider;
        }
    }
    return nullptr;
}
} // namespace kobalt
