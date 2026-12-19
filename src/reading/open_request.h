#pragma once
#include "publication/resource_source.h"
#include "publication/source_lease.h"
#include "platform/api/position_codec.h"
#include <QMap>

namespace kobalt {
struct InspectedSource;

// Prepared by the host after its eligibility and source-open checks. The
// factory runs on the engine worker and owns values, never borrowed handles.
// Path is a materialized local archive used for revision/legacy hash checks.
struct OpenRequest
{
    QString identity, path;
    QSize size;
    QJsonObject saved;
    QString platformLocation;
    std::shared_ptr<SourceLease> lease;
    ResourceFactory resources;
    PositionCodec positions{};
    // Where parsed books may be kept between openings. Empty disables it.
    QString documentCachePath{};
    // A host may pin one opening without saving its appearance. Keep the raw
    // stored appearance separately so checkpoints retain absent keys too.
    QJsonObject temporaryAppearance{}, originalAppearance{};
    // Optional user CSS. Read on the engine worker for every opening.
    QString userStyleSheetPath{};
    // Applied after checking the saved publication fingerprint, before temporary appearance.
    QJsonObject appearanceDefaults{};
    // Original basename when the host materializes the book under another name.
    // Null uses path; explicitly empty means the source filename is unavailable.
    QString syncFilename{};
    // A host library can mark a book finished independently of its checkpoint.
    bool restartAtStart = false;
    // Optional icon directory. Read and rasterized once on the opening worker.
    QString customPinsPath{};
    // Optional StarDict folder. Prepare its indexes on the opening worker.
    QString dictionariesPath{};
    // The Kobo host reuses its original parsed-book cache path.
    bool migrateKoboDocumentCache = false;
    // Try after restoring local progress. An unresolvable point keeps that progress.
    QString exactHostPassage{};
    // Keep an existing local checkpoint as a fallback when a newer native location wins.
    QString localFallbackPosition{};
    bool needPackagePath = false;
    // A new window for the open book, such as after a text size change.
    // A finished book keeps its place instead of starting again.
    bool keepPosition = false;
    // Only the standalone last-book record needs a thumbnail.
    bool captureThumbnail = false;
    // The host checked this publication for this opening and lease.
    std::shared_ptr<const InspectedSource> inspected{};
    // A window calls firstPagePainted(). Headless sessions have no paint event.
    bool waitForFirstPaint = false;
};
} // namespace kobalt
