#pragma once

#include "publication_endpoint.h"
#include "publication.h"
#include "zip_resource.h"
#include <QDateTime>
#include "resource_source.h"
#include "source_lease.h"

namespace kobalt {
QByteArray providerCacheDigest(const QByteArray &digest, const QByteArray &providerKey);

// Snapshot from the same open file as the inspected archive. The worker
// checks it again before reusing the directory for a reading session.
struct BookInspection
{
    bool inspect(QFile &file, QString *error);
    bool matches(QFile &file) const;

    Publication publication;
    ZipResourceIndex index;
    QString path;
    QDateTime modified;
    qint64 size = 0;
    // Why the last inspection refused the file.
    OpeningResult result;
    QByteArray providerCacheKey{};
    // Local documents also retain the filename-based annotation key.
    QByteArray filenameFingerprint{};
};

struct InspectedSource : BookInspection
{
    QString chapterCacheDirectory;
    ResourceFactory resources;
    quint64 leaseGeneration = 0;
    bool allowDocumentCache = true;
};

// The factory owns values only. Each ZIP stream is opened, read and closed on
// the engine worker, with cancellation checked before every input block. A
// batch can share the archive file across streams until the pass ends.
ResourceFactory localResourceFactory(QString path, std::shared_ptr<SourceLease> lease,
                                     ZipResourceIndex index = {});

namespace native {
// Inspect the unencrypted archive before accepting the opening. The endpoint
// shares the index's file descriptor and uses no socket. Reuse an inspection
// only for the same file. An empty inspection receives the checked directory.
std::unique_ptr<PublicationEndpoint> openLocalPublication(const QString &path,
                                                          QString *error = nullptr,
                                                          BookInspection *inspection = nullptr);
} // namespace native
} // namespace kobalt
