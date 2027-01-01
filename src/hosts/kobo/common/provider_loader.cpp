#include "provider_loader.h"
#include "publication/publication.h"
#include "publication/resource_server.h"
#include "publication/zip_resource.h"
#include "publication/whole_book_memory.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QRegularExpression>
#include <QTemporaryDir>

namespace kobalt::native {
namespace {
void reportFailure(const char *stage)
{
    diagnostic("native-resource-failed", { { "stage", QString::fromUtf8(stage) } });
}

int readMember(const char *path, const char *name, void *receiver, KobaltMemberSink receive)
{
    if (!path || !name || !receive)
        return 0;
    if (qstrcmp(name, "META-INF/encryption.xml") == 0) {
        QFile file(QString::fromUtf8(path));
        Publication publication;
        QString error;
        if (!file.open(QIODevice::ReadOnly) || !publication.inspect(file, &error)
            || publication.protectedBook()
            || !publication.names().contains(QString::fromUtf8(name)))
            return 0;
    }
    ZipResource resource;
    if (!resource.open(QString::fromUtf8(path), QString::fromUtf8(name), Publication::maxResource))
        return 0;
    while (!resource.finished()) {
        const auto block = resource.next();
        if (!resource.valid())
            return 0;
        receive(receiver, block.constData(), uint32_t(block.size()));
    }
    return resource.valid();
}

const KobaltBookHost host{ QT_VERSION >> 16, reportFailure, readMember };

class Archive final : public ResourceArchive
{
public:
    explicit Archive(KobaltBookSource book) : book(book) { }

    ~Archive() override { book.close(book.context); }

    QNetworkReply *request(const QString &name) override
    {
        return static_cast<QNetworkReply *>(book.request(book.context, name.toUtf8().constData()));
    }

    bool canStreamPlainImage(const QString &name) const override
    {
        return book.plainImage && book.plainImage(book.context, name.toUtf8().constData());
    }

private:
    KobaltBookSource book;
};

class Endpoint final : public PublicationEndpoint
{
public:
    explicit Endpoint(KobaltBookSource book) : book(book) { }

    ~Endpoint() override { book.close(book.context); }

    int port() const override { return book.port; }

    bool active() const override { return book.active(book.context); }

private:
    KobaltBookSource book;
};

std::unique_ptr<PublicationEndpoint> openBook(const KobaltBookProvider &provider,
                                              const BookRequest &input, QString *error)
{
    const auto file = input.path.toUtf8();
    const auto id = input.identity.toUtf8();
    const KobaltBookRequest request{ file.constData(), id.constData(), input.volume,
                                     input.openingContext };
    KobaltBookSource book{};
    if (provider.available() && provider.open(&request, &book) && book.context && book.close) {
        if (book.port && book.active && !book.request) {
            auto endpoint = std::make_unique<Endpoint>(book);
            if (endpoint->active())
                return endpoint;
        } else if (!book.port && book.request) {
            auto archive = std::make_unique<Archive>(book);
            auto server = std::make_unique<ResourceServer>();
            if (server->open(input.path, [&] { return std::move(archive); }))
                return server;
        } else {
            book.close(book.context);
        }
    }
    if (error)
        *error = strings::get("error.cannot_start_the_native_publication_service");
    return {};
}
} // namespace

static bool validProviderId(const char *id)
{
    static const QRegularExpression validId(
            QStringLiteral("\\A[A-Za-z0-9][A-Za-z0-9._-]{0,95}\\z"));
    return id && validId.match(QString::fromLatin1(id)).hasMatch();
}

static BookProvider::DiskCache diskCachePolicy(KobaltProviderDiskCache *disk)
{
    switch (disk ? disk() : uint32_t(KOBALT_DISK_CACHE_DEFAULT)) {
    case KOBALT_DISK_CACHE_DEFAULT:
        return BookProvider::DiskCache::Default;
    case KOBALT_DISK_CACHE_ENABLE:
        return BookProvider::DiskCache::Enable;
    default:
        return BookProvider::DiskCache::Disable;
    }
}

static bool addDocument(BookProviders &registry, KobaltDocumentEntry *entry,
                        KobaltProviderCacheVersion *version, KobaltProviderDiskCache *disk)
{
    const auto *provider = entry(&host);
    if (!provider || provider->qtMajor != host.qtMajor || !validProviderId(provider->id)
        || !provider->mediaType || !provider->extension || !provider->convert)
        return false;
    const auto mime = QString::fromLatin1(provider->mediaType);
    const auto suffix = QString::fromLatin1(provider->extension);
    static const QRegularExpression textType(QStringLiteral("\\Atext/[a-z0-9.+-]+\\z"));
    static const QRegularExpression extension(QStringLiteral("\\A[a-z0-9]{1,32}\\z"));
    if (!textType.match(mime).hasMatch() || !extension.match(suffix).hasMatch()
        || registry.extensions().contains(suffix))
        return false;
    const auto convert = [provider](const QByteArray &input) {
        struct Output
        {
            QByteArray bytes;
            const qint64 limit = documentByteBudget();
            bool valid = true;
        } output;
        const auto append = [](void *context, const char *bytes, uint32_t size) {
            auto &out = *static_cast<Output *>(context);
            if (!bytes || size > uint32_t(out.limit - out.bytes.size()))
                out.valid = false;
            if (out.valid)
                out.bytes.append(bytes, int(size));
        };
        if (!provider->convert(input.constData(), uint32_t(input.size()), &output, append)
            || !output.valid)
            return QByteArray();
        return output.bytes;
    };
    return registry.add(
            { provider->id,
              BookAccess::Local,
              [mime, suffix](const BookRequest &request) {
                  return request.mediaType == mime
                          && request.path.endsWith("." + suffix, Qt::CaseInsensitive);
              },
              [convert](const BookRequest &request, BookInspection *inspection, QString *error) {
                  return openTextDocument(request, inspection, error, convert);
              },
              { suffix },
              {},
              BookProvider::Input::Document,
              version ? version() : 0,
              diskCachePolicy(disk) });
}

bool ProviderLoader::add(KobaltBookEntry *entry, KobaltBookMatch *match,
                         KobaltProviderCacheVersion *version, KobaltProviderDiskCache *disk)
{
    const auto *provider = entry ? entry(&host) : nullptr;
    if (!provider || provider->qtMajor != host.qtMajor || !validProviderId(provider->id)
        || !provider->available || !provider->open)
        return false;
    // The native ABI handles only books the host has classified for native
    // access. It never sees a plain file or receives a volume during matching.
    const bool added = registry.add(
            { provider->id,
              BookAccess::Native,
              [provider, match](const BookRequest &request) {
                  if (!provider->available())
                      return false;
                  if (!match)
                      return true;
                  const auto path = request.path.toUtf8();
                  const auto identity = request.identity.toUtf8();
                  const auto mediaType = request.mediaType.toUtf8();
                  const KobaltBookMetadata book{ path.constData(), identity.constData(),
                                                 mediaType.constData() };
                  return match(&book) != 0;
              },
              [provider](const BookRequest &request, BookInspection *, QString *error) {
                  return openBook(*provider, request, error);
              },
              {},
              {},
              BookProvider::Input::Epub,
              version ? version() : 0,
              diskCachePolicy(disk) });
    if (added)
        diagnostic("provider-registered", { { "id", QString::fromLatin1(provider->id) } });
    return added;
}

void ProviderLoader::load(const QString &configDir)
{
    // The provider interface is still under development and may change.
    // Providers in .adds/kobalt/providers/ can be developed and released
    // independently of Kobalt. The goal is to let users add support for
    // formats that are not natively supported by Kobalt today.
    const auto directory = QDir(configDir).filePath("providers");
    const QDir folder(directory);
    if (!folder.exists() || QFileInfo(directory).isSymLink())
        return;
    const auto files = folder.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot
                                                    | QDir::Readable | QDir::NoSymLinks,
                                            QDir::Name);
    const auto module = QStringLiteral("qt%1.so").arg(host.qtMajor);
    for (const auto &entry : files) {
        if (entry.fileName().endsWith(".disabled"))
            continue;
        // A provider directory can carry one module per firmware ABI. Never
        // load the other ABI, or search nested folders for more libraries.
        const auto file = entry.isDir() ? QFileInfo(QDir(entry.absoluteFilePath()), module) : entry;
        if (!file.fileName().endsWith(".so") || file.isSymLink() || !file.isFile()
            || !file.isReadable())
            continue;
        // USB can replace or delete the installed library while Nickel runs.
        // Map a private copy and unlink it once the loader owns the mapping.
        mainthread::blocking("copy native provider during startup");
        QTemporaryDir copy(QDir::temp().filePath("kobalt-provider-XXXXXX"));
        const auto path = copy.path() + "/provider.so";
        if (!copy.isValid() || file.size() <= 0 || file.size() > 16 * 1024 * 1024
            || !QFile::copy(file.absoluteFilePath(), path)) {
            diagnostic("provider-copy-failed", {}, DiagnosticSeverity::Warning);
            continue;
        }
        QLibrary library(path);
        library.setLoadHints(QLibrary::ResolveAllSymbolsHint);
        const auto entryPoint =
                reinterpret_cast<KobaltBookEntry *>(library.resolve("kobalt_book_provider_v1"));
        // A separate optional symbol keeps the original registration table
        // binary compatible with providers that only report availability.
        const auto match =
                reinterpret_cast<KobaltBookMatch *>(library.resolve("kobalt_book_supports_v1"));
        const auto document = reinterpret_cast<KobaltDocumentEntry *>(
                library.resolve("kobalt_document_provider_v1"));
        const auto version = reinterpret_cast<KobaltProviderCacheVersion *>(
                library.resolve("kobalt_provider_cache_version_v1"));
        const auto disk = reinterpret_cast<KobaltProviderDiskCache *>(
                library.resolve("kobalt_provider_disk_cache_v1"));
        if (!(document ? addDocument(registry, document, version, disk)
                       : add(entryPoint, match, version, disk))) {
            diagnostic("provider-rejected", {}, DiagnosticSeverity::Warning);
            library.unload();
            continue;
        }
        // QLibrary keeps the module loaded until explicit unload or process exit.
    }
}
} // namespace kobalt::native
