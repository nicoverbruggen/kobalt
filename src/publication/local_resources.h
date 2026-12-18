#pragma once

#include "publication_endpoint.h"
#include "publication.h"
#include <QDateTime>
#include "resource_source.h"
#include "source_lease.h"

namespace kobalt {
// Snapshot from the same open file as the inspected archive. The worker
// checks it again before reusing the directory for a reading session.
struct BookInspection
{
    Publication publication;
    QString path;
    QDateTime modified;
    qint64 size = 0;
};

struct InspectedSource : BookInspection
{
    ResourceFactory resources;
    quint64 leaseGeneration = 0;
};

// The factory owns values only. Each ZIP stream is opened, read and closed on
// the engine worker, with cancellation checked before every input block.
ResourceFactory localResourceFactory(QString path, std::shared_ptr<SourceLease> lease);

namespace native {
// Inspect the unencrypted archive before accepting the opening. The endpoint
// owns no socket or open file; its resources use the existing cache contract.
std::unique_ptr<PublicationEndpoint> openLocalPublication(const QString &path,
                                                          QString *error = nullptr,
                                                          BookInspection *inspection = nullptr);
} // namespace native
} // namespace kobalt
