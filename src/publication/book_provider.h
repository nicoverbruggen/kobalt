#pragma once
#include "publication_endpoint.h"
#include <QImage>
#include <QIODevice>
#include <QJsonObject>
#include <deque>
#include <functional>

namespace kobalt {
struct BookInspection;

// Access is decided by the host. A native request must never fall through to
// an ordinary file reader. A supplied media type takes precedence over a suffix.
enum class BookAccess { Local, Native };

struct BookRequest
{
    QString path;
    QString identity{};
    QString mediaType{};
    BookAccess access = BookAccess::Local;
    const void *volume = nullptr;
    const void *openingContext = nullptr;
    QString cacheDirectory{};
    std::shared_ptr<SourceLease> lease{};
    // Resolve a previous basename when recovering a renamed book. Hash the
    // normalized source with the old basename, never a neighbouring file.
    using LegacyDigest = std::function<QByteArray(const QString &)>;
    std::function<void(const QByteArray &, const LegacyDigest &)> documentInspected{};
    // Optional worker-side hint for keeping an existing position format.
    std::function<QString(const QByteArray &)> savedPosition{};
    bool migrateKoboCache = false;
    std::function<QString(const QString &, const QByteArray &, const QString &, qint64)>
            chapterCache{};
    // A My Words passage may still refer to chapters after a progress reset.
    bool chapterPassage = false;
};

// Preserve the compound suffix when a host renames a private copy.
QString bookSuffix(const QString &path);

// A scan reads only the metadata needed to display the book on the shelf.
struct BookPreview
{
    enum class Result { Ok, Protected, Unreadable, Deferred };
    Result result = Result::Unreadable;
    QString title, author, series;
    double seriesIndex = 0;
    QImage cover;
    QByteArray fingerprint;
    QJsonObject information{};
};

struct BookProvider
{
    QByteArray id;
    BookAccess access;
    // Match supplied media types, or all requests when no extensions are
    // declared. This callback must not read the file.
    std::function<bool(const BookRequest &)> supports;
    std::function<std::unique_ptr<native::PublicationEndpoint>(const BookRequest &,
                                                               BookInspection *, QString *)>
            open;
    // Lowercase suffixes without a leading dot. The optional preview reads the file on
    // the scan worker. Leave it empty to use Kobalt's package and cover reader.
    QStringList extensions{};
    std::function<BookPreview(QIODevice &, const QString &, QSize)> preview{};
    enum class Input { Epub, Document };
    Input input = Input::Epub;
    // Zero inherits the input format's cache policy, including for existing providers.
    quint32 cacheVersion = 0;
    enum class DiskCache { Default, Enable, Disable };
    DiskCache diskCache = DiskCache::Default;

    bool allowsDiskCache() const
    {
        return diskCache == DiskCache::Enable
                || (diskCache == DiskCache::Default && access == BookAccess::Local);
    }

    QByteArray cacheKey() const
    {
        return cacheVersion ? id + ':' + QByteArray::number(cacheVersion) : QByteArray();
    }

    bool isLocalEpub() const { return access == BookAccess::Local && input == Input::Epub; }
};

using DocumentConverter = std::function<QByteArray(const QByteArray &)>;
std::unique_ptr<native::PublicationEndpoint> openTextDocument(const BookRequest &request,
                                                              BookInspection *inspection,
                                                              QString *error,
                                                              const DocumentConverter &convert);

// Register before use. The first matching provider owns the opening. A null
// result from resolve means unsupported. A null endpoint is an opening failure.
class BookProviders
{
public:
    BookProviders();
    bool add(BookProvider provider);

    int count() const { return int(providers.size()); }

    bool hasNativeProvider() const;
    QStringList additionalIds() const;
    QStringList extensions() const;
    const BookProvider *resolve(const BookRequest &request) const;
    static const BookProviders &builtIn();

private:
    // Selections remain valid for the lifetime of the registry.
    std::deque<BookProvider> providers;
};
} // namespace kobalt
