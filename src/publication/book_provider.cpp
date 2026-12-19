#include "book_provider.h"
#include "local_resources.h"
#include "support/strings.h"
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <utility>

namespace kobalt {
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

// Blaze's Markdown importer holds the text and the generated markup in memory.
// Enforce its input limit before allocating either buffer.
QByteArray readMarkdown(QIODevice &file)
{
    constexpr int limit = maxTextDocumentBytes;
    const auto size = file.size();
    if (size > limit)
        return {};
    auto text = file.read(file.isSequential() || size < 0 ? limit + 1 : size);
    if (text.isEmpty() || text.size() > limit || !file.atEnd()
        || (!file.isSequential() && size >= 0 && text.size() != size))
        return {};
    if (text.startsWith("\xef\xbb\xbf"))
        text.remove(0, 3);
    for (const auto byte : text) {
        if (uchar(byte) < 32 && byte != '\n' && byte != '\r' && byte != '\t')
            return {};
    }
    const auto decoded = QString::fromUtf8(text);
    if (decoded.trimmed().isEmpty() || decoded.toUtf8() != text)
        return {};
    return text;
}

BookPreview markdownPreview(QIODevice &file, const QString &name, QSize)
{
    BookPreview preview;
    const auto text = readMarkdown(file);
    if (!text.isEmpty()) {
        const QFileInfo info(name);
        preview.result = BookPreview::Result::Ok;
        preview.title = info.completeBaseName();
        preview.fingerprint = Publication::document(info.fileName(), text).fingerprint();
    }
    return preview;
}

class MarkdownDocument final : public native::PublicationEndpoint
{
public:
    MarkdownDocument(QString name, QByteArray bytes)
        : name_(std::move(name)), bytes_(std::move(bytes))
    {
    }

    int port() const override { return 0; }

    bool active() const override { return true; }

    ResourceFactory resources(std::shared_ptr<SourceLease> lease) const override
    {
        // Only the inspected document is visible. A Markdown link or image
        // cannot ask the host to fetch a URL or open a neighbouring file.
        return [name = name_, bytes = bytes_,
                lease = std::move(lease)](const QMap<QString, qint64> &, const QString &,
                                          std::shared_ptr<std::atomic_bool>) {
            ResourceCache::Access access;
            access.format = ResourceCache::Format::Markdown;
            access.cancelled = [lease] { return !lease || lease->revoked(); };
            access.loader = [name, bytes](const QString &key, const ResourceCache::Sink &sink,
                                          QString *) {
                return key == name && sink(bytes.constData(), bytes.size());
            };
            return std::make_shared<ResourceCache>(QStringList{ name }, std::move(access));
        };
    }

private:
    QString name_;
    QByteArray bytes_;
};

std::unique_ptr<native::PublicationEndpoint>
openMarkdown(const BookRequest &request, BookInspection *inspection, QString *error)
{
    return openTextDocument(request, inspection, error, {});
}
} // namespace

std::unique_ptr<native::PublicationEndpoint> openTextDocument(const BookRequest &request,
                                                              BookInspection *inspection,
                                                              QString *error,
                                                              const DocumentConverter &convert)
{
    QFile file(request.path);
    const QFileInfo info(file);
    auto text = file.open(QIODevice::ReadOnly) ? readMarkdown(file) : QByteArray();
    if (!text.isEmpty() && convert) {
        auto output = convert(text);
        QBuffer buffer(&output);
        text = buffer.open(QIODevice::ReadOnly) ? readMarkdown(buffer) : QByteArray();
    }
    if (text.isEmpty()) {
        if (error)
            *error = strings::get("error.cannot_read_the_publication");
        return {};
    }
    if (inspection) {
        inspection->index = {};
        inspection->path = request.path;
        inspection->modified = info.lastModified();
        inspection->size = info.size();
        inspection->publication = Publication::document(info.fileName(), text);
    }
    return std::make_unique<MarkdownDocument>(info.fileName(), std::move(text));
}

BookProviders::BookProviders()
{
    add({ "epub", BookAccess::Local, supportsEpub, openEpub, { "epub", "epub3" } });
    add({ "markdown",
          BookAccess::Local,
          {},
          openMarkdown,
          { "md", "markdown" },
          markdownPreview,
          BookProvider::Input::Document });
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
    for (const auto &provider : providers) {
        if (provider.access != request.access)
            continue;
        if (request.mediaType.isEmpty() && !provider.extensions.isEmpty()) {
            if (provider.extensions.contains(QFileInfo(request.path).suffix(), Qt::CaseInsensitive))
                return &provider;
        } else if (provider.supports && provider.supports(request)) {
            return &provider;
        }
    }
    return nullptr;
}
} // namespace kobalt
