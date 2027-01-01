#include "opening_job.h"
#include "dictionaries/stardict.h"
#include "appearance_settings.h"
#include "engine/engine_activity.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "sync/kosync.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QUrl>

namespace kobalt {
namespace {
QByteArray readUserStyleSheet(const QString &path)
{
    if (path.isEmpty() || !QFileInfo(path).isFile()) {
        return {};
    }
    // Bound memory on small devices. A missing or unusable stylesheet never
    // prevents reading, and an empty file intentionally disables custom CSS.
    constexpr qint64 maximumBytes = 256 * 1024;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maximumBytes) {
        return {};
    }
    const auto bytes = file.read(maximumBytes + 1);
    if (file.error() != QFile::NoError || bytes.size() > maximumBytes || bytes.contains('\0')) {
        return {};
    }
    return bytes;
}

void publishCover(const OpeningJob &job, OpeningState &state)
{
    if (!job.coverReady || !state.thumbnail.isNull() || job.cancelled())
        return;
    auto image = job.engine->coverImage({ 2048, 2048 });
    if (image.isNull())
        return;
    job.coverReady(image);
    // Keep the small copy for the last-book record without decoding twice.
    state.thumbnail = image.scaled(120, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

void restartBook(const OpeningJob &job, OpeningState &state)
{
    if (!job.engine->goToFraction(0))
        state.outcome = OpeningResult::failed(OpeningFailureKind::InvalidContent,
                                              strings::key("error.could_not_find_that_passage"));
}

void locate(const OpeningJob &job, OpeningState &state, const QString &location)
{
    QString error;
    const auto target = job.engine->goToPlatformNearest(job.positions, location, &error);
    if (target == Engine::PositionTarget::Unavailable) {
        state.outcome = OpeningResult::failed(job.positions ? OpeningFailureKind::InvalidContent
                                                            : OpeningFailureKind::HostUnavailable,
                                              "opening.platform-position", error);
    } else if (target != Engine::PositionTarget::Exact) {
        state.outcome.nativePositionFallback = true;
        state.positionSource = target == Engine::PositionTarget::Chapter ? "chapter" : "book";
        diagnostic("native-position-fallback",
                   { { "target", state.positionSource },
                     { "error_code", diagnosticErrorCode(error) },
                     { "chapter", job.positions.chapterStart(location) } });
        if (state.savedMatches && !job.localFallbackPosition.isEmpty()
            && job.engine->goTo(job.localFallbackPosition,
                                job.saved.value("note_reference").toString()))
            state.positionSource = "local-fallback";
    }
}

// Recheck readable content through the fresh authorized server
// when the text itself is not read again. Never treat a matching
// archive hash as an access decision.
bool readable(OpeningState &state)
{
    if (state.resources->readBounded(state.probe, ResourceCache::budgetBytes).isEmpty()
        || !state.resources->error().isEmpty()) {
        state.outcome = OpeningResult::failed(
                OpeningFailureKind::Io,
                strings::key("error.nickel_did_not_supply_readable_publication_text"));
        return false;
    }
    return true;
}

// Asks the host for the book's resources and decides whether the layout that
// the engine kept from the previous opening still fits them.
void bindResources(OpeningJob &job, OpeningState &state)
{
    const auto &engine = job.engine;
    state.resources = job.factory(state.publication.sizes(), job.systemFont, state.contentRejected);
    if (state.resources && job.inspected)
        state.resources->setProviderCachePolicy(job.inspected->providerCacheKey,
                                                job.inspected->allowDocumentCache);
    if (!state.resources)
        state.outcome = OpeningResult::failed(OpeningFailureKind::HostUnavailable,
                                              strings::key("error.cannot_read_the_publication"));
    const auto userStyleSheet = readUserStyleSheet(job.userStyleSheetPath);
    // A deferred image failure or changed user CSS requires a fresh
    // layout, even when the publication and appearance are unchanged. A
    // read that stopped because the last session closed, such as a chapter
    // that background work opened ahead, does not: rebinding drops the
    // documents that read through the closed access and clears the error.
    state.retainedHit = state.resources && !job.retainedHash.isEmpty()
            && job.retainedHash == state.digest
            && (engine->resourceError().isEmpty() || engine->resourcesCancelled())
            && engine->userStyleSheet() == userStyleSheet;
    engine->setUserStyleSheet(userStyleSheet);
    // Cold opening normalizes missing, old or invalid appearance fields.
    // Reuse only the settings that produced this retained layout.
    if (!appearance::same(job.saved, job.retainedSettings))
        state.retainedHit = false;
    for (const auto &name : state.publication.names()) {
        if ((state.resources && state.resources->format() != ResourceCache::Format::Epub)
            || ((name.endsWith(".xhtml", Qt::CaseInsensitive)
                 || name.endsWith(".html", Qt::CaseInsensitive))
                && state.publication.sizes().value(name, -1) != 0)) {
            state.probe = name;
            break;
        }
    }
    if (state.retainedHit) {
        if (state.probe.isEmpty())
            state.retainedHit = false;
        else
            readable(state);
    }
    if (state.retainedHit && state.outcome.ready()
        && !engine->rebindResources(state.resources, state.publication.sizes()))
        state.retainedHit = false;
}
} // namespace

OpeningResult OpeningJob::interrupted() const
{
    return OpeningResult::failed(lease && lease->end() == SourceLease::End::Revoked
                                         ? OpeningFailureKind::Revoked
                                         : OpeningFailureKind::Cancelled,
                                 strings::key("error.opening_interrupted"));
}

static bool inspectArchive(const OpeningJob &job, OpeningState &state)
{
    if (!job.inspected)
        return state.publication.inspect(state.file, nullptr, &state.outcome);

    // The host prepared the viewport on the GUI thread between worker jobs.
    // Refuse to use that directory for a different file or opening attempt.
    const auto &prior = *job.inspected;
    if (!job.lease || prior.leaseGeneration != job.lease->generation()
        || !prior.matches(state.file)) {
        state.outcome = OpeningResult::failed(OpeningFailureKind::Io,
                                              strings::key("error.cannot_read_the_publication"));
        return false;
    }
    state.publication = job.inspected->publication;
    return true;
}

void inspectSource(OpeningJob &job, OpeningState &state)
{
    auto &file = state.file;
    file.setFileName(job.path);
    if (job.cancelled())
        state.outcome = job.interrupted();
    else if (!job.factory)
        state.outcome = OpeningResult::failed(OpeningFailureKind::HostUnavailable,
                                              strings::key("error.opening_interrupted"));
    else if (!file.open(QIODevice::ReadOnly))
        state.outcome = OpeningResult::failed(OpeningFailureKind::Io,
                                              strings::key("error.cannot_read_the_publication"));
    else if (!inspectArchive(job, state))
        return;
    else if (!file.seek(0))
        state.outcome = OpeningResult::failed(OpeningFailureKind::Io,
                                              strings::key("error.cannot_read_the_publication"));
    else {
        state.directoryMs = state.timer.elapsed();
        state.digest = state.publication.fingerprint();
        state.syncDigest = kosync::documentDigest(file);
        state.savedMatches = job.saved.value("fingerprint").toString().toLatin1() == state.digest;
        // States saved before the fingerprint hold the SHA-256 of the whole
        // file. Hash it once so that they keep their position and typography.
        const auto legacy = job.saved.contains("fingerprint")
                ? QByteArray()
                : job.saved.value("sha256").toString().toLatin1();
        if (!legacy.isEmpty()) {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            const auto length = file.size();
            int previousPercent = -1;
            while (!file.atEnd() && !job.cancelled()) {
                const auto chunk = file.read(ResourceCache::blockBytes);
                if (chunk.isEmpty()) {
                    state.outcome = OpeningResult::failed(
                            OpeningFailureKind::Io,
                            strings::key("error.cannot_read_the_publication"));
                    break;
                }
                hash.addData(chunk);
                const int percent = int(file.pos() * 100 / length);
                if (percent != previousPercent) {
                    job.report(OpeningStage::Content, percent);
                    previousPercent = percent;
                }
            }
            if (job.cancelled())
                state.outcome = job.interrupted();
            else if (state.outcome.ready())
                state.savedMatches = hash.result().toHex() == legacy;
        }
        job.report(OpeningStage::Content, 100);
        state.hashMs = state.timer.elapsed() - state.directoryMs;
    }
}

void mergeSavedState(OpeningJob &job, OpeningState &state)
{
    auto &saved = job.saved;
    const auto bionic = saved.value("bold_reading");
    const auto dark = saved.value("dark_mode");
    const auto inpageFootnotes = saved.value("inpage_footnotes");
    const auto hideNonlinear = saved.value("hide_nonlinear_fragments");
    const auto normalization = appearance::normalizationSettings(saved);
    const auto landscapeColumns = saved.value("two_columns_landscape");
    const auto chapterStartsSpread = saved.value("chapter_starts_spread");
    const auto columnSpacing = saved.value("column_spacing_percent");
    const auto wordSpacing = saved.value("word_spacing");
    const auto paragraphSpacing = saved.value("paragraph_spacing");
    const auto paragraphIndent = saved.value("paragraph_indent");
    const auto skipOpeningIndent = saved.value("paragraph_indent_skip_opening");
    const auto tracking = saved.value("justification_tracking");
    const auto smartJustification = saved.value("smart_justification");
    const auto keepFootnotesTogether = saved.value("keep_footnotes_together");
    const auto hanging = saved.value("hanging_punctuation");
    const auto ruledLines = saved.value("ruled_lines");
    const auto ruledShade = saved.value("ruled_lines_shade");
    const auto ruledWidth = saved.value("ruled_lines_width");
    const auto ruledOffset = saved.value("ruled_lines_offset");
    const auto widowsOrphans = saved.value("widows_orphans");
    if (!state.savedMatches)
        saved = {};
    saved["bold_reading"] = bionic;
    saved["dark_mode"] = dark;
    saved["hide_nonlinear_fragments"] = hideNonlinear;
    saved["inpage_footnotes"] = inpageFootnotes;
    for (const auto *key : appearance::normalizationKeys)
        saved[key] = normalization.value(key);
    saved["two_columns_landscape"] = landscapeColumns;
    saved["chapter_starts_spread"] = chapterStartsSpread;
    saved["column_spacing_percent"] = columnSpacing;
    saved["word_spacing"] = wordSpacing;
    saved["paragraph_spacing"] = paragraphSpacing;
    saved["paragraph_indent"] = paragraphIndent;
    saved["paragraph_indent_skip_opening"] = skipOpeningIndent;
    saved["justification_tracking"] = tracking;
    saved["smart_justification"] = smartJustification;
    saved["keep_footnotes_together"] = keepFootnotesTogether;
    saved["hanging_punctuation"] = hanging;
    saved["ruled_lines"] = ruledLines;
    saved["ruled_lines_shade"] = ruledShade;
    saved["ruled_lines_width"] = ruledWidth;
    saved["ruled_lines_offset"] = ruledOffset;
    saved["widows_orphans"] = widowsOrphans;
    appearance::migrateLineSpacing(saved);
    if (!job.appearanceDefaults.isEmpty()) {
        appearance::applyBookDefaults(saved, job.appearanceDefaults);
    }
    if (!job.pinnedAppearance.isEmpty())
        appearance::copy(saved, job.pinnedAppearance);
    state.restart = !job.keepPosition
            && (job.restartAtStart || !saved.value("finished_position").toString().isEmpty());
    // Keep the saved position until the document loads: it selects
    // the DOM version used by existing bookmarks and annotations.
    if (state.restart)
        saved.remove("imported_native_location");
    state.initial = !state.restart && saved.value("position").toString().isEmpty()
            ? job.nativeLocation
            : QString();
    if (state.restart)
        state.positionSource = "restart";
    else if (!state.initial.isEmpty())
        state.positionSource = "native";
    else if (!saved.value("position").toString().isEmpty())
        state.positionSource = "local";
}

static void restoreHostPassage(const OpeningJob &job, OpeningState &state)
{
    if (job.restartAtStart || job.exactHostPassage.isEmpty())
        return;
    if (job.engine->goToPlatform(job.positions, job.exactHostPassage, nullptr))
        state.positionSource = "host-passage";
    else
        state.outcome.nativePositionFallback = true;
}

void openRetained(OpeningJob &job, OpeningState &state)
{
    const auto &engine = job.engine;
    job.notifyReuse();
    publishCover(job, state);
    const auto modelStart = state.timer.elapsed();
    if (!engine->applyAppearance(kobalt::appearance::Patch(job.saved), job.size))
        state.outcome =
                OpeningResult::failed(OpeningFailureKind::InvalidContent,
                                      strings::key("error.cannot_restore_the_retained_appearance"));
    else if (state.restart)
        restartBook(job, state);
    else if (!state.initial.isEmpty())
        locate(job, state, state.initial);
    else if (!job.saved.value("position").toString().isEmpty())
        state.outcome = engine->restoreSavedPosition(job.saved.value("position").toString(),
                                                     job.saved.value("note_reference").toString());
    else
        // Mark as unread clears both positions, but the retained layout still has a page.
        restartBook(job, state);
    if (state.outcome.ready() && !job.cancelled()) {
        restoreHostPassage(job, state);
        job.report(OpeningStage::Ready, 0);
        state.frame = capture(*engine, job.positions, false, job.markup, job.markupGeneration,
                              job.printed, diagnosticsActive() ? &state.captureTimes : nullptr);
        state.frame.author = engine->author();
        if (job.captureThumbnail)
            state.frame.cover =
                    state.thumbnail.isNull() ? engine->coverImage({ 120, 180 }) : state.thumbnail;
        job.report(OpeningStage::Ready, 100);
    }
    state.modelMs = state.timer.elapsed() - modelStart;
}

void openCold(OpeningJob &job, OpeningState &state)
{
    const auto &engine = job.engine;
    auto &outcome = state.outcome;
    // A cached book reads no text from Nickel either. A parsed book
    // reads the probed resource from memory afterwards.
    const bool mayCache = state.resources->diskCacheAllowed() && !job.documentCachePath.isEmpty()
            && !state.probe.isEmpty();
    if (mayCache && (!readable(state) || job.cancelled()))
        return;
    const bool cached = mayCache
            && (!job.migrateKoboDocumentCache
                || storage::prepareDocumentCache(
                        { QFileInfo(job.documentCachePath).absolutePath() },
                        [&job] { return job.cancelled(); }));
    // Scope disposable data only. Reading progress and sync still identify
    // the same publication when a provider changes its cache version.
    QByteArray policy(KOBALT_LAYOUT_POLICY);
    auto cacheDigest = state.digest;
    if (job.inspected && !job.inspected->providerCacheKey.isEmpty()) {
        const auto suffix = ":provider:" + job.inspected->providerCacheKey;
        policy += suffix; // Also keys saved page counts.
        cacheDigest = providerCacheDigest(state.digest, job.inspected->providerCacheKey);
    }
    engine->setDocumentCache(cached ? job.documentCachePath : QString(), cacheDigest, policy,
                             state.file.size());
    const auto modelStart = state.timer.elapsed();
    job.report(OpeningStage::Text, 0);
    // Select the native chapter during import. Only locate() below decides
    // whether the position is exact or needs a fallback.
    auto settings = job.saved;
    settings.remove("initial_chapter_path");
    if (!state.initial.isEmpty() && state.initial.size() <= 8192 && job.positions)
        settings["initial_chapter_path"] =
                QUrl::fromPercentEncoding(job.positions.chapterStart(state.initial).toUtf8());
    if (outcome.ready()
        && engine->openResources(
                state.resources, state.publication.sizes(), job.size, settings, nullptr,
                job.progress, &outcome, [&job, &state] { publishCover(job, state); },
                job.notifyReuse, [lease = job.lease] { return lease->revoked(); })
        && !job.cancelled()) {
        if (state.restart)
            restartBook(job, state);
        else if (!state.initial.isEmpty())
            locate(job, state, state.initial);
        if (outcome.ready()) {
            restoreHostPassage(job, state);
            job.report(OpeningStage::Ready, 0);
            state.frame = capture(*engine, job.positions, false, job.markup, job.markupGeneration,
                                  job.printed, diagnosticsActive() ? &state.captureTimes : nullptr);
            state.frame.author = engine->author();
            if (job.captureThumbnail)
                state.frame.cover = state.thumbnail.isNull() ? engine->coverImage({ 120, 180 })
                                                             : state.thumbnail;
            job.report(OpeningStage::Ready, 100);
        }
    }
    state.modelMs = state.timer.elapsed() - modelStart;
}

void logOpeningPhases(const OpeningJob &job, const OpeningState &state)
{
    const auto &outcome = state.outcome;
    if (outcome.ready())
        diagnostic("opening-position",
                   { { "source", state.positionSource },
                     { "recovered", outcome.recoveredPosition },
                     { "saved_matches", state.savedMatches } });
    const bool cached = !state.retainedHit && outcome.ready() && job.engine->openedFromCache();
    const bool reused = cached && state.frame.resources.value("model_layout_reused").toBool();
    diagnostic("opening-phases",
               { { "directory_ms", double(state.directoryMs) },
                 { "hash_ms", double(state.hashMs) },
                 { "model_load_ms", double(state.modelMs) },
                 { "capture", state.captureTimes },
                 { "retained_book_hit", state.retainedHit },
                 { "document_cache_hit", cached },
                 { "layout_reused", reused } });
    diagnostic("open-end",
               { { "elapsed_ms", state.timer.nsecsElapsed() / 1e6 },
                 { "failed", !outcome.ready() },
                 { "error_code",
                   outcome.failure() ? QString::fromLatin1(outcome.failure()->reason.constData())
                                     : QString() } });
}

OpeningOutput runOpening(OpeningJob &job)
{
    OpeningState state;
    auto &outcome = state.outcome;
    state.timer.start();
    diagnostic("open-start");
    inspectSource(job, state);
    if (outcome.ready()) {
        // Source positions belong to one publication fingerprint. A replacement
        // can supply a current native position, otherwise it opens at the start.
        const bool obsoletePosition = !state.savedMatches
                && !job.saved.value("position").toString().isEmpty()
                && (job.saved.contains("fingerprint") || job.saved.contains("sha256"));
        mergeSavedState(job, state);
        job.engine->deferOpeningScans = job.waitForFirstPaint;
        job.engine->mainTextMarks = job.saved.value("main_text_marks").toObject();
        bindResources(job, state);
        if (state.retainedHit && outcome.ready())
            openRetained(job, state);
        else if (outcome.ready())
            openCold(job, state);
        if (outcome.ready() && obsoletePosition)
            outcome.recoveredPosition = true;
        if (outcome.ready() && job.needPackagePath)
            outcome.packagePath = Publication::packagePath(state.resources->readOptional(
                    QStringLiteral("META-INF/container.xml"), 2 * 1024 * 1024));
        // From here only the engine keeps the resources, if it opened them.
        state.resources.reset();
    }
    // Opening still requires a readable publication before we accept the book.
    if (outcome.ready() && !state.frame.notice().isEmpty())
        outcome = OpeningResult::failed(OpeningFailureKind::Io, "opening.resource-read",
                                        state.frame.notice());
    if (!outcome.ready() && state.contentRejected->load())
        outcome.rememberContentRejection();
    if (job.cancelled())
        outcome = job.interrupted();
    logOpeningPhases(job, state);
    OpeningOutput output;
    if (outcome.ready() && !job.cancelled()) {
        output.customPins = storage::readCustomPins(job.customPinsPath);
        if (!job.dictionariesPath.isEmpty())
            FolderDictionaries::prepare(job.dictionariesPath, [&job] { return job.cancelled(); });
        if (job.cancelled())
            outcome = job.interrupted();
    }
    output.frame = std::move(state.frame);
    output.outcome = outcome;
    output.digest = state.digest;
    output.syncDigest = state.syncDigest;
    output.savedMatches = state.savedMatches;
    return output;
}
} // namespace kobalt
