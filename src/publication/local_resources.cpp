#include "support/diagnostics.h"
#include "local_resources.h"

#include "image_policy.h"
#include "publication.h"
#include "support/strings.h"
#include "zip_resource.h"

#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

namespace kobalt {
QByteArray providerCacheDigest(const QByteArray &digest, const QByteArray &providerKey)
{
    return QCryptographicHash::hash(digest + ":provider:" + providerKey, QCryptographicHash::Sha256)
            .toHex();
}

namespace {
class LocalResources
{
public:
    QString path, systemFont;
    QMap<QString, qint64> sizes;
    std::shared_ptr<SourceLease> lease;
    std::shared_ptr<std::atomic_bool> contentRejected;
    // ResourceCache access runs serially on the engine worker.
    ZipResourceIndex index;
    qint64 requests = 0, failures = 0, readNs = 0, sinkNs = 0, xmlNs = 0;

    bool cancelled() const { return !lease || lease->revoked(); }

    QJsonObject statistics() const
    {
        return qt::object({ { "requests", double(requests) },
                            { "request_failures", double(failures) },
                            { "request_ms", double(readNs) / 1000000.0 },
                            { "resource_sink_ms", double(sinkNs) / 1000000.0 },
                            { "resource_xml_ms", double(xmlNs) / 1000000.0 } });
    }

    bool read(const QString &name, const ResourceCache::Sink &sink, QString *error,
              QSize *dimensions = nullptr, ResourceCache::MemberCrc *member = nullptr,
              const ResourceCache::Transfer *request = nullptr)
    {
        QElapsedTimer timer;
        timer.start();
        ++requests;
        const bool ok = transfer(name, sink, error, dimensions, member, request);
        readNs += timer.nsecsElapsed();
        if (!ok) {
            ++failures;
        }
        return ok;
    }

private:
    bool transfer(const QString &name, const ResourceCache::Sink &sink, QString *error,
                  QSize *dimensions, ResourceCache::MemberCrc *member,
                  const ResourceCache::Transfer *request)
    {
        auto fail = [&](const char *reason) {
            if (error && error->isEmpty()) {
                *error = strings::get(reason);
            }
            return false;
        };
        if (cancelled()) {
            return fail("error.reading_session_closed");
        }
        if (!sizes.contains(name)) {
            return fail("error.could_not_load_a_book_resource");
        }
        const bool image = imageFileName(name);
        if (image && sizes.value(name) > ResourceCache::budgetBytes) {
            const auto placeholder = imagePlaceholder({}, systemFont);
            return !cancelled() && sink(placeholder.constData(), placeholder.size());
        }
        ZipResource stream;
        if (request && request->batch) {
            auto &file = request->batch->archive;
            const bool reused = file.isOpen();
            if (!reused) {
                file.setFileName(path);
                if (!file.open(QIODevice::ReadOnly)) {
                    reportDescriptorExhaustion("book-open");
                    return fail("error.could_not_load_a_book_resource");
                }
            }
            // ZipResource still checks the inspected file identity and
            // validates each member's local header, size and CRC.
            if (file.fileName() != path
                || !stream.open(file, name, index, ResourceCache::budgetBytes)
                || (reused && !index.matchesPath(path)))
                return fail("error.could_not_load_a_book_resource");
        } else if (!stream.open(path, name, index, ResourceCache::budgetBytes)) {
            return fail("error.could_not_load_a_book_resource");
        }
        if (stream.size() != sizes.value(name)) {
            return fail("error.a_book_resource_changed_during_reading");
        }
        QElapsedTimer deadline;
        deadline.start();
        const bool validateXml =
                name.endsWith(".opf", Qt::CaseInsensitive) || name == "META-INF/container.xml";
        QXmlStreamReader xml;
        auto deliver = [&](const QByteArray &bytes) {
            QElapsedTimer work;
            work.start();
            const bool delivered = !cancelled() && sink(bytes.constData(), bytes.size());
            sinkNs += work.nsecsElapsed();
            if (!delivered) {
                return false;
            }
            if (validateXml) {
                work.restart();
                xml.addData(bytes);
                while (!xml.atEnd()) {
                    xml.readNext();
                }
                xmlNs += work.nsecsElapsed();
                if (xml.hasError()
                    && xml.error() != QXmlStreamReader::PrematureEndOfDocumentError) {
                    if (contentRejected) {
                        contentRejected->store(true);
                    }
                    return fail(strings::key("error.publication_package_xml_is_invalid"));
                }
            }
            return true;
        };
        // The stream checks the member's bytes against the CRC-32 of the
        // archive directory. The cache takes that value when it receives
        // those bytes, and not a placeholder in their place.
        const auto vouch = [&] {
            if (member) {
                member->known = true;
                member->crc = stream.crc();
            }
        };
        QByteArray prefix;
        bool inspected = !image;
        if (inspected)
            vouch();
        while (stream.valid() && !stream.finished()) {
            if (cancelled()) {
                return fail("error.reading_session_closed");
            }
            if (request && request->current && !request->current())
                return false;
            if (deadline.elapsed()
                >= (request ? request->timeoutMs : ResourceCache::initialTimeoutMs)) {
                return fail("error.native_publication_transfer_timed_out");
            }
            const auto bytes = stream.next();
            if (!stream.valid()) {
                return fail("error.could_not_load_a_book_resource");
            }
            if (!inspected) {
                prefix += bytes;
                const auto header = inspectImageHeader(prefix);
                if (header.action == ImageHeader::More) {
                    continue;
                }
                if (dimensions) {
                    if (header.action == ImageHeader::Keep) {
                        *dimensions = header.size;
                    }
                    return !cancelled();
                }
                if (header.action == ImageHeader::Replace) {
                    const auto placeholder = imagePlaceholder(header.size, systemFont);
                    return !cancelled() && sink(placeholder.constData(), placeholder.size());
                }
                inspected = true;
                vouch();
                if (!deliver(prefix)) {
                    return false;
                }
                prefix.clear();
            } else if (!bytes.isEmpty() && !deliver(bytes)) {
                return false;
            }
        }
        if (cancelled()) {
            return fail("error.reading_session_closed");
        }
        if (!stream.valid() || !stream.finished()) {
            return fail("error.could_not_load_a_book_resource");
        }
        if (member && member->retainPacked && index.inspected() && !image
            && (name.endsWith(".xhtml", Qt::CaseInsensitive)
                || name.endsWith(".html", Qt::CaseInsensitive)))
            member->packed = stream.packedPayload();
        if (!inspected && !prefix.isEmpty()) {
            vouch();
            if (!deliver(prefix))
                return false;
        }
        if (validateXml && (xml.hasError() || xml.tokenType() != QXmlStreamReader::EndDocument)) {
            if (contentRejected) {
                contentRejected->store(true);
            }
            return fail(strings::key("error.publication_package_xml_is_invalid"));
        }
        return true;
    }
};
} // namespace

bool BookInspection::inspect(QFile &file, QString *error)
{
    const QFileInfo info(file);
    path = file.fileName();
    modified = info.lastModified();
    size = info.size();
    return publication.inspect(file, error, &result, &index);
}

bool BookInspection::matches(QFile &file) const
{
    const QFileInfo current(file);
    return path == file.fileName() && size == current.size() && modified == current.lastModified()
            && (index.empty() || index.matches(file));
}

ResourceFactory localResourceFactory(QString path, std::shared_ptr<SourceLease> lease,
                                     ZipResourceIndex index)
{
    return [path = std::move(path), index = std::move(index),
            lease = std::move(lease)](const QMap<QString, qint64> &sizes, const QString &systemFont,
                                      std::shared_ptr<std::atomic_bool> contentRejected) {
        auto access = std::make_shared<LocalResources>();
        access->path = path;
        access->index = index;
        access->systemFont = systemFont;
        access->sizes = sizes;
        access->lease = lease;
        access->contentRejected = std::move(contentRejected);
        auto load = [access](const QString &name, const ResourceCache::Sink &sink, QString *error,
                             ResourceCache::MemberCrc *member,
                             const ResourceCache::Transfer &request) {
            return access->read(name, sink, error, nullptr, member, &request);
        };
        auto probe = [access](const QString &name) {
            if (!imageFileName(name) || name.endsWith(".svg", Qt::CaseInsensitive)
                || access->sizes.value(name) < 256 * 1024
                || access->sizes.value(name) > ResourceCache::budgetBytes) {
                return QSize();
            }
            QSize dimensions;
            QString error;
            access->read(name, [](const char *, qint64) { return true; }, &error, &dimensions);
            return dimensions;
        };
        auto cache = std::make_shared<ResourceCache>(
                sizes.keys(),
                ResourceCache::Access{ {},
                                       [access] { return access->cancelled(); },
                                       [access] { return access->statistics(); },
                                       std::move(probe) });
        auto verify = [access](const QString &name, const QByteArray &packed) {
            QElapsedTimer timer;
            timer.start();
            ++access->requests;
            ZipResource stream;
            const bool match = !access->cancelled()
                    && stream.open(access->path, name, access->index) && stream.samePayload(packed)
                    && !access->cancelled();
            access->readNs += timer.nsecsElapsed();
            return match;
        };
        cache->setCheckedLoader(std::move(load), std::move(verify));
        return cache;
    };
}

namespace native {
namespace {
class LocalPublication final : public PublicationEndpoint
{
public:
    explicit LocalPublication(const BookInspection &inspection)
        : path_(inspection.path), index_(inspection.index)
    {
    }

    int port() const override { return 0; }

    bool active() const override { return true; }

    ResourceFactory resources(std::shared_ptr<SourceLease> lease) const override
    {
        return localResourceFactory(path_, std::move(lease), index_);
    }

private:
    QString path_;
    ZipResourceIndex index_;
};
} // namespace

std::unique_ptr<PublicationEndpoint> openLocalPublication(const QString &path, QString *error,
                                                          BookInspection *inspection)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        reportDescriptorExhaustion("book-open");
        return {};
    }
    BookInspection local;
    auto &checked = inspection ? *inspection : local;
    if (checked.index.empty()) {
        if (!checked.inspect(file, error))
            return {};
    } else if (!checked.matches(file)) {
        if (error)
            *error = strings::get("error.cannot_read_the_publication");
        return {};
    }
    return std::make_unique<LocalPublication>(checked);
}
} // namespace native
} // namespace kobalt
