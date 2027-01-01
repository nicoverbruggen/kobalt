#include "hosts/kobo/common/progress_policy.h"
#include "reader_inputs.h"
#include "book_fixtures.h"
#include "check.h"
#include "reading/reading_book.h"
#include "reading/appearance_settings.h"
#include "settings/session_timeout.h"
#include "settings/text_presets.h"
#include "app/messages/opening_message.h"
#include "reading/reader_session.h"
#include "storage/reader_storage.h"
#include "storage/bookmark_store.h"
#include "storage/highlight_store.h"
#include "storage/record_writer.h"
#include "storage/profile_database.h"
#include "support/diagnostics.h"
#include <atomic>
#include <optional>
#include <QSqlQuery>
#include "publication/native_resources.h"
#include "publication/local_resources.h"
#include "support/qt_compat.h"
#include "publication/resource_server.h"
#include "plain_archive.h"
#include <QEventLoop>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTimer>
#include <QThread>
#include <utility>

using namespace kobalt;

namespace {
QJsonObject persistedBook(QJsonObject state)
{
    for (const auto *key : appearance::layoutKeys)
        state.remove(key);
    for (const auto *key : appearance::marginKeys)
        state.remove(key);
    for (const auto *key : { "chapter_title",
                             "chapter_page",
                             "chapter_pages",
                             "page",
                             "pages",
                             "next_page",
                             "text_font_face",
                             "embedded_font_count",
                             "cached_pages",
                             "continues_before",
                             "continues_after",
                             "book_fraction",
                             "rough_page",
                             "rough_pages",
                             "rough_item_page",
                             "rough_item_pages",
                             "rough_pages_estimated",
                             "rough_item_pages_estimated",
                             "chapter_load_ms",
                             "slice_start",
                             "whole_book_ready",
                             "whole_book_failed",
                             "whole_book_memory_limited" })
        state.remove(key);
    return state;
}

void waitUntil(const std::function<bool()> &ready)
{
    if (ready())
        return;
    QEventLoop loop;
    QTimer poll, timeout;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (ready())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop,
                     [] { require(false, "ReadingBook check timed out"); });
    poll.start(1);
    timeout.start(60000);
    loop.exec();
}

void tick(int milliseconds = 10)
{
    QEventLoop loop;
    qt::later(milliseconds, &loop, [&] { loop.quit(); });
    loop.exec();
}

struct Calls
{
    int reads = 0, writes = 0, observed = 0, stopped = 0, destroyed = 0, markedReading = 0;
    bool writable = true, transition = false, changed = true, failWrite = false, signalled = false;
    bool finished = false;
    NativeSaveResult failure = NativeSaveResult::unverified("synthetic write failure");
    QString location;
    ReadingProgress current{ "store-id", "chapter.xhtml#one", 1, 1, true };
    ReadingEstimates estimate;
    ReadingActivity writtenActivity, observedActivity, stoppedActivity;
    bool providesEstimates = false;
    std::function<NativeSyncPolicy()> syncPolicy;
    std::function<void(const ReadingProgress &)> bookmarkReply;
    NativeActivityResult openingResult = NativeActivityResult::NotRequired;
};

class Bridge : public ReadingBridge
{
public:
    explicit Bridge(Calls &calls) : calls(calls) { }

    ~Bridge() override { ++calls.destroyed; }

    bool deviceTransition() const override { return calls.transition; }

    bool writable() const override { return calls.writable && !calls.transition; }

    ProgressReconciler::Normalization positionNormalization() const override
    {
        return nickel::acceptsPositionNormalization;
    }

    bool allowsUnmappedPosition() const override
    {
        return nickel::allowsUnmappedPosition(calls.current.book);
    }

    NativeSyncPolicy nativeSyncPolicy() const override
    {
        return calls.syncPolicy ? calls.syncPolicy() : nickel::nativeSyncPolicy(calls.current.book);
    }

    void requestBookmark(std::function<void(const ReadingProgress &)> receive) override
    {
        calls.bookmarkReply = std::move(receive);
    }

    ReadingProgress read(QString *) const override
    {
        ++calls.reads;
        return calls.current;
    }

    bool takeChange() override { return std::exchange(calls.changed, false); }

    bool signalsChanges() const override { return calls.signalled; }

    NativeSaveResult write(const ReadingProgress &expected, const QString &location, double,
                           bool finished, const ReadingActivity &activity) override
    {
        ++calls.writes;
        calls.writtenActivity = activity;
        calls.finished = finished;
        calls.location = location;
        require(expected == calls.current, "Bridge received a stale expected baseline");
        if (calls.failWrite) {
            return calls.failure;
        }
        if (!location.isEmpty())
            calls.current.location = location;
        ++calls.current.modified;
        calls.current.status = finished ? 2 : 1;
        return NativeSaveResult::verified(calls.current, location.isEmpty());
    }

    NativeActivityResult markReading() override
    {
        ++calls.markedReading;
        return calls.openingResult;
    }

    void finishReading(std::function<void(NativeActivityResult)> done) override
    {
        stopReading();
        done(NativeActivityResult::NotRequired);
    }

    void observeReading(const ReadingActivity &activity) override
    {
        calls.observedActivity = activity;
        ++calls.observed;
    }

    bool estimates(const ReadingActivity &, ReadingEstimates *result) override
    {
        *result = calls.estimate;
        return calls.providesEstimates;
    }

    void stopReading(const ReadingActivity &activity) override
    {
        calls.stoppedActivity = activity;
        stopReading();
    }

    void stopReading() override { ++calls.stopped; }

private:
    Calls &calls;
};
} // namespace

// Checks the reading-book session: saved fields, background saves, image views, finish state, reading time and history.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    {
        // Replay the Clara BW report: 307 seconds of reading included 223
        // seconds of kernel standby that CLOCK_MONOTONIC did not count.
        qint64 boot = 44661;
        ReadingTimer timer([&] { return boot; });
        require(!timer.isValid() && timer.elapsed() == 0, "Reading timer started before reading");
        timer.start();
        boot = 352003;
        require(timer.usesHostClock() && timer.elapsed() == 307342,
                "Reading timer lost standby time from the Clara BW report");
        const auto first = timer.elapsed();
        timer.invalidate();
        boot += 600000;
        require(!timer.isValid() && timer.elapsed() == 0, "Paused reading timer kept counting");
        timer.start();
        boot += 60000;
        require(first + timer.elapsed() == 367342, "Resuming counted deliberate sleep");
        boot = -1;
        require(timer.elapsed() == 60000, "A failed clock read changed the accumulated duration");
        boot = 352003 + 600000 + 90000;
        require(timer.elapsed() == 90000,
                "Reading clock did not recover in its original time domain");
        boot -= 1000;
        require(timer.elapsed() == 90000, "A backward clock sample reduced reading time");
        timer.start();
        boot += 1000;
        require(timer.elapsed() == 1000, "A new segment retained the previous duration");
        boot = -1;
        timer.start();
        require(!timer.usesHostClock() && timer.elapsed() >= 0,
                "An unavailable boot clock did not select the segment fallback");
        boot = 1000000000;
        require(!timer.usesHostClock() && timer.elapsed() < 60000,
                "A recovering clock changed origins halfway through a fallback segment");
    }
    require(argc == 2, "Expected a synthetic EPUB");
    const auto path = QString::fromLocal8Bit(argv[1]);
    native::ResourceServer server;
    require(server.open(path, [path] { return native::openPlainArchive(path); }),
            "Cannot open synthetic publication");
    QTemporaryDir temporary;
    require(temporary.isValid(), "Cannot create state directory");
    storage::Paths paths{ temporary.path() };
    const auto open = [&](QSize size = QSize(758, 900), const QJsonObject &state = QJsonObject(),
                          const QString &identity = QStringLiteral("test-book"),
                          PositionCodec positions = {}, bool restart = false,
                          std::unique_ptr<ReaderSession> session = {}, bool *reused = nullptr,
                          const QString &exactHostPassage = {}, bool reload = false,
                          bool waitForFirstPaint = false) {
        if (!session)
            session =
                    std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
        bool ready = false;
        auto lease = std::make_shared<SourceLease>();
        OpenRequest request{ identity,
                             path,
                             size,
                             state,
                             {},
                             lease,
                             nativeResourceFactory(path, server.port(), lease) };
        request.positions = positions;
        request.exactHostPassage = exactHostPassage;
        request.restartAtStart = restart;
        request.keepPosition = reload;
        request.waitForFirstPaint = waitForFirstPaint;
        if (restart)
            request.platformLocation = "invalid-finished-native-location";
        session->open(
                std::move(request),
                [&](const OpeningResult &result) {
                    require(result.ready(), qPrintable(openingMessage(result)));
                    ready = true;
                },
                {}, {},
                [reused] {
                    if (reused)
                        *reused = true;
                });
        waitUntil([&] { return ready; });
        return session;
    };
    if (qgetenv("KOBALT_CHAPTER_MODE") == "2") {
        // Front matter precedes Body and Appendix, which share the last spine item.
        const auto bookPath = QFileInfo(path).dir().filePath("boundary-anchors.epub");
        const QString identity = "hybrid-boundaries";
        const auto openHybrid = [&](const QJsonObject &state) {
            auto session =
                    std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
            auto lease = std::make_shared<SourceLease>();
            OpenRequest request{ identity,
                                 bookPath,
                                 QSize(758, 900),
                                 state,
                                 {},
                                 lease,
                                 localResourceFactory(bookPath, lease) };
            request.waitForFirstPaint = !state.isEmpty();
            bool ready = false;
            session->open(std::move(request), [&](OpeningResult result) {
                require(result.ready(), qPrintable(openingMessage(result)));
                ready = true;
            });
            waitUntil([&] { return ready; });
            return session;
        };
        QJsonObject saved;
        int pages = 0;
        {
            auto session = openHybrid({});
            require(session->goToChapter(3), "Cannot reach Body");
            waitUntil([&] { return !session->busy(); });
            session->requestPagination();
            waitUntil([&] { return session->state().value("whole_book_ready").toBool(); });
            pages = session->bookPages();
            require(pages > session->mainPages() && session->mainPages() > 0
                            && !session->bookPagesEstimated(),
                    "Expected an exact count including front matter");
            const auto hash = session->sourceHash();
            const storage::Paths hybridPaths{ temporary.filePath("hybrid") };
            ReadingBook book(std::move(session), hybridPaths.bookState(identity), hybridPaths,
                             identity, hash, nullptr, {}, {});
            QJsonObject snapshot;
            require(book.checkpoint(&snapshot), "Cannot save the whole-book measurement");
            saved = storage::readBookState(hybridPaths, identity).object;
            require(saved.value("whole_body_font").isObject(),
                    "Background pagination did not reach the book checkpoint");
        }
        saved.remove("main_text_hints");
        auto reopened = openHybrid(saved);
        require(reopened->state().value("whole_body_font") == saved.value("whole_body_font"),
                "Hybrid did not restore the whole-book measurement before first paint");
        require(reopened->bookPages() == pages && !reopened->bookPagesEstimated(),
                "Reopening lost the exact physical page total");
        require(reopened->mainPagesEstimated(),
                "Main text total was exact before locating front matter");
        require(reopened->chapterPageCount().paging == ChapterProgress::Paging::Pending,
                "A shared spine item was treated as a chapter before first paint");
        reopened->readerPresented();
        reopened->requestPagination();
        waitUntil([&] { return reopened->state().value("whole_book_ready").toBool(); });
        require(!reopened->mainPagesEstimated() && reopened->mainPages() < pages
                        && reopened->chapterPageCount().paging == ChapterProgress::Paging::Exact,
                "Resolved boundaries did not restore exact counts");
    }
    for (bool pagePace : { false, true }) {
        const QString identity = pagePace ? "marked-end-session-pace" : "marked-end-estimate";
        Calls calls;
        qint64 now = 1000;
        auto session = open(QSize(758, 900), {}, identity);
        auto *reader = session.get();
        const auto hash = reader->sourceHash();
        ReadingBook book(std::move(session), paths.bookState(identity), paths, identity, hash,
                         pagePace ? std::make_unique<Bridge>(calls) : nullptr, {}, {}, {}, {},
                         [&] { return now; });
        require(reader->goToChapter(1), "Cannot reach the chapter to mark as the end");
        waitUntil([&] { return !reader->busy(); });
        bool marked = false;
        reader->chapterBoundaryActions(1, [&](const auto &actions) {
            for (const auto &action : actions)
                if (!action.start && !action.reset)
                    marked = action.apply();
            require(marked, "Cannot mark the end of the current chapter");
        });
        waitUntil([&] { return marked && !reader->busy() && reader->mainWords() >= 0; });
        if (pagePace) {
            book.observeReading();
            for (int page = 0; page <= ReadingPace::minimumTurns; ++page)
                book.pace().observe(page, true);
            now += ReadingPace::minimumMilliseconds + 3;
        }
        const auto main = book.estimates(false);
        const auto volume = book.estimates(true);
        require(main.chapterMilliseconds > 0 && main.bookMilliseconds == main.chapterMilliseconds,
                "Main text must end at the same time as its last chapter");
        require(volume.chapterMilliseconds == main.chapterMilliseconds,
                "Switching book scope changed the chapter estimate");
        require(volume.bookMilliseconds > main.bookMilliseconds,
                "Whole volume must also count the words after the marked end");
    }
    // Both opening paths must replace an unresolvable position before any user input.
    for (bool retained : { false, true }) {
        enum Source { KnownChapter, UnknownChapter, ReplacedBook };

        for (const auto source : { KnownChapter, UnknownChapter, ReplacedBook }) {
            const QString identity = QString("lost-position-%1-%2").arg(retained).arg(source);
            const QSize size(758, 900);
            auto reference = open(size, {}, identity);
            if (source == KnownChapter) {
                require(reference->goToChapter(1), "Cannot reach the reference chapter");
                waitUntil([&] { return !reference->busy(); });
            }
            const auto expected = reference->image();
            const auto hash = reference->sourceHash();
            auto saved = reference->state();
            saved["schema"] = 1;
            saved["book"] = identity;
            saved["fingerprint"] =
                    source == ReplacedBook ? QString(64, 'f') : QString::fromLatin1(hash);
            saved["position"] = source == UnknownChapter ? "/body/DocFragment[99]/missing/text().0"
                                                         : "/body/DocFragment[2]/missing/text().0";
            require(storage::writeBookState(paths, identity, saved), "Cannot seed lost position");
            reference.reset();
            // Reopen a fresh retained layout at the first page, independently of
            // the reference that jumped to the expected chapter.
            std::unique_ptr<ReaderSession> session;
            if (retained) {
                auto first = open(size, {}, identity);
                session = first->retained();
                require(bool(session), "Cannot retain the fixture");
                first.reset();
                bool drained = false;
                ReaderSession::drain([&] { drained = true; });
                waitUntil([&] { return drained; });
            }
            bool reused = false;
            session = open(size, saved, identity, {}, false, std::move(session), &reused);
            if (source != ReplacedBook)
                require(reused == retained, "Lost-position test missed its requested opening path");
            const auto position = session->state().value("position").toString();
            require(!position.isEmpty() && position != saved.value("position").toString()
                            && session->image() == expected,
                    "Lost position did not open at the start of its chapter or book");
            QTemporaryDir logs;
            require(logs.isValid(), "Cannot create recovery diagnostics");
            initializeDiagnostics(logs.path());
            QJsonObject recovered;
            setDiagnosticObserver([&](const QJsonObject &event) {
                if (event.value("event") == QStringLiteral("position-recovered"))
                    recovered = event;
            });
            ReadingBook book(std::move(session), paths.bookState(identity), paths, identity, hash,
                             nullptr, {}, {});
            setDiagnosticObserver({});
            require(recovered.value("previous") == saved.value("position")
                            && recovered.value("position") == position,
                    "The recovered position was not logged with the previous one");
            waitUntil([&] { return !book.savesPending(); });
            require(storage::readBookState(paths, identity).object.value("position") == position,
                    "Recovered position was not saved immediately after opening");
        }
    }
    {
        Calls calls;
        const PositionCodec positions{
            [](const Engine &, const QString &location, QString *) { return location; },
            [](const Engine &model, QString *) { return model.position(); },
            [](const QString &location) { return location; }
        };
        auto session = open(QSize(758, 900), {}, "session-event", positions);
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("session-event"), paths,
                         "session-event", hash, std::make_unique<Bridge>(calls), calls.current,
                         calls.current);
        book.observeReading();
        const auto opening = calls.observedActivity;
        require(!opening.nativePosition.isEmpty(),
                "Session activity lost the displayed frame's native mapping");
        require(book.session()->turn(1), "Cannot turn before stopping the native interval");
        waitUntil([&] { return !book.session()->busy(); });
        // Sleep/close can stop before observeReading sees this completed frame.
        book.stopReading();
        QString mappingError;
        const auto finalPosition = book.session()->savedNativePosition(&mappingError);
        const auto &activity = calls.stoppedActivity;
        require(mappingError.isEmpty() && activity.nativePosition != opening.nativePosition
                        && activity.nativePosition == finalPosition
                        && activity.position
                                == book.session()->state().value("position").toString(),
                "The closing native interval received the preceding page's position");
        // Hybrid can turn a page before it has page counts for the whole book.
        require(activity.page == book.session()->bookPage()
                        && activity.pages == book.session()->bookPages()
                        && activity.percent == qMin(99, book.session()->progressPercent()),
                "The closing native interval lost the displayed frame's whole-book progress");
        require(calls.writes == 0, "Stopping the native interval persisted book progress");
    }
    // Optional book state must survive both supported backends without
    // changing reading data or whether a book is finished.
    for (const auto *backend : { "0", "1" }) {
        qputenv("KOBALT_ANNOTATIONS_SQLITE", backend);
        QTemporaryDir profile;
        require(profile.isValid(), "Finish profile unavailable");
        storage::Paths finishPaths{ profile.path() };
        {
            const QString identity = "image-views", a(64, 'a'), b(64, 'b');
            const QJsonObject first{
                { "id", a }, { "zoom", 2.0 }, { "x", .25 }, { "y", .75 }, { "future", "keep" }
            };
            const QJsonObject second{ { "id", b }, { "zoom", 4.0 }, { "x", .6 }, { "y", .4 } };
            const QJsonObject original{ { "schema", 1 },
                                        { "book", identity },
                                        { "extra", "keep" },
                                        { "image_views",
                                          QJsonArray{ first, second,
                                                      QJsonObject{ { "id", QString(64, 'c') },
                                                                   { "zoom", 99 },
                                                                   { "x", .5 },
                                                                   { "y", .5 } } } } };
            require(storage::writeBookState(finishPaths, identity, original),
                    "Cannot seed image views");
            {
                auto session = open(QSize(758, 900), {}, identity);
                const auto hash = session->sourceHash();
                ReadingBook book(std::move(session), finishPaths.bookState(identity), finishPaths,
                                 identity, hash, nullptr, {}, {});
                require(book.imageView(a) == first && book.imageView(b) == second
                                && book.imageView(QString(64, 'c')).isEmpty(),
                        "Image views lost identity or accepted invalid zoom");
                require(!book.rememberImageView("invalid", first)
                                && !book.rememberImageView(
                                        a, { { "zoom", 2 }, { "x", -1 }, { "y", .5 } })
                                && !book.rememberImageView(
                                        a, { { "zoom", true }, { "x", .5 }, { "y", .5 } }),
                        "Malformed image views were accepted");
                require(book.rememberImageView(a, { { "zoom", 3 }, { "x", .2 }, { "y", .7 } }),
                        "Cannot update image view");
                require(book.imageView(a).value("future") == "keep" && book.imageView(b) == second,
                        "Updating an image changed another image or removed optional fields");
                require(!book.rememberImageView(a, book.imageView(a)),
                        "An unchanged image view caused another save");
                const auto snapshot = book.queueCheckpoint();
                require(snapshot.value("image_views").toArray().size() == 2,
                        "Snapshot lost image views");
                waitUntil([&] { return !book.savesPending(); });
                require(storage::readBookState(finishPaths, identity)
                                        .object.value("image_views")
                                        .toArray()
                                        .size()
                                == 2,
                        "Background checkpoint lost image views");
            }
            auto saved = storage::readBookState(finishPaths, identity).object;
            auto session = open(QSize(900, 758), saved, identity);
            const auto hash = session->sourceHash();
            ReadingBook reopened(std::move(session), finishPaths.bookState(identity), finishPaths,
                                 identity, hash, nullptr, {}, {});
            require(reopened.imageView(a).value("zoom").toDouble() == 3
                            && reopened.imageView(b) == second,
                    "Reopening the book lost its image views");
            require(reopened.rememberImageView(a, { { "zoom", 1 }, { "x", .5 }, { "y", .5 } })
                            && reopened.imageView(a).isEmpty(),
                    "Fit did not clear the remembered image view");
            require(reopened.rememberImageView(b, { { "zoom", 1 }, { "x", .5 }, { "y", .5 } }),
                    "Cannot reset second image");
            QJsonObject snapshot;
            require(reopened.checkpoint(&snapshot)
                            && !storage::readBookState(finishPaths, identity)
                                        .object.contains("image_views"),
                    "Fit restored stale views from the opening record");
            // Deliver the first A completion only after a second A has been queued.
            // B reaches storage in between. Fail the second A and retry it unchanged.
            const auto queuePreset = [&](const QString &name) {
                reopened.setTextPreset(name);
                require(!reopened.queueCheckpoint().isEmpty(), "Could not queue preset");
                storage::drainWriterThread();
            };
            const auto presetSql = [&](const QString &statement) {
                return storage::profileTransaction(finishPaths.directory, [&](QSqlDatabase &db) {
                    return QSqlQuery(db).exec(statement);
                });
            };
            queuePreset("A");
            queuePreset("B");
            require(presetSql("CREATE TRIGGER refuse_preset BEFORE UPDATE ON book_state "
                              "BEGIN SELECT RAISE(ABORT,'test'); END"),
                    "Could not obstruct the second preset save");
            int presetFailures = 0;
            reopened.onCheckpointFailed([&] { ++presetFailures; });
            queuePreset("A");
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            require(presetSql("DROP TRIGGER refuse_preset"), "Could not release preset save");
            queuePreset("A");
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            require(presetFailures == 1
                            && storage::readBookState(finishPaths, identity)
                                            .object.value(textpresets::bookKey)
                                    == "A",
                    "An earlier A completion acknowledged a later failed A save");
            reopened.onCheckpointFailed({});
            // The timed-out close still owns its snapshot while the reader accepts input.
            int closes = 0;
            reopened.checkpointForClose([&](bool ok) {
                require(ok, "Held close checkpoint failed");
                ++closes;
            });
            reopened.setHideBookOnSleepScreen(true);
            require(!reopened.queueCheckpoint().isEmpty(),
                    "Lost explicit choice during close save");
            waitUntil([&] { return closes == 1 && !reopened.savesPending(); });
            require(storage::readBookState(finishPaths, identity)
                            .object.value("hide_book_on_sleep_screen")
                            .toBool(),
                    "Close completion lost the newer sleep-screen choice");
            // Sleep can also require a durable checkpoint before the close replies.
            QVector<quint64> savedEpochs;
            reopened.onPositionSaved(
                    [&](const QString &, quint64 epoch) { savedEpochs.append(epoch); });
            reopened.checkpointForClose([&](bool ok) {
                require(ok, "A forced save dropped a pending close");
                ++closes;
            });
            const auto currentEpoch = reopened.advancePositionSaveEpoch();
            reopened.setHideBookOnSleepScreen(false);
            require(reopened.checkpoint(&snapshot), "A pending close prevented the durable save");
            waitUntil([&] { return closes == 2 && !reopened.savesPending(); });
            require(savedEpochs == QVector<quint64>{ currentEpoch }
                            && !storage::readBookState(finishPaths, identity)
                                        .object.value("hide_book_on_sleep_screen")
                                        .toBool()
                            && !storage::profileHasUnsyncedWrites(),
                    "An obsolete close acknowledged or replaced the forced save");
            reopened.onPositionSaved({});

            // Fit is on disk. Hold the writer while the reader zooms in and
            // returns to Fit, then check the record before a close can save it again.
            QSemaphore entered, release;
            storage::RecordWriter blocker;
            blocker.post(
                    [&] {
                        entered.release();
                        release.acquire();
                        return true;
                    },
                    {});
            entered.acquire();
            require(reopened.rememberImageView(a, { { "zoom", 2 }, { "x", .5 }, { "y", .5 } })
                            && !reopened.queueCheckpoint().isEmpty(),
                    "Queue zoom while the profile writer is busy");
            require(reopened.rememberImageView(a, { { "zoom", 1 }, { "x", .5 }, { "y", .5 } })
                            && !reopened.queueCheckpoint().isEmpty(),
                    "Queue Fit while the zoom checkpoint is pending");
            release.release();
            waitUntil([&] { return !reopened.savesPending(); });
            const auto fitted = storage::readBookState(finishPaths, identity);
            require(fitted.status == storage::ReadStatus::Ok
                            && !fitted.object.contains("image_views"),
                    "The pending zoom overwrote the reader's final Fit choice");
            for (int i = 0; i < 70; ++i)
                require(reopened.rememberImageView(QString::number(i, 16).rightJustified(64, '0'),
                                                   { { "zoom", 2 }, { "x", .25 }, { "y", .75 } }),
                        "Cannot remember bounded image views");
            require(reopened.checkpointState().value("image_views").toArray().size() == 64
                            && reopened.imageView(QString(64, '0')).isEmpty(),
                    "Image-view history was not bounded");
            require(reopened.checkpoint(&snapshot), "Cannot save bounded image views");
            saved = storage::readBookState(finishPaths, identity).object;
            saved["large_optional"] = QString(10000, 'x');
            saved["book"] = "image-view-budget";
            saved.remove("image_views");
            require(storage::writeBookState(finishPaths, "image-view-budget", saved),
                    "Cannot seed image-view byte budget");
            auto budgetSession = open();
            const auto budgetHash = budgetSession->sourceHash();
            ReadingBook budget(std::move(budgetSession), finishPaths.bookState("image-view-budget"),
                               finishPaths, "image-view-budget", budgetHash, nullptr, {}, {});
            for (int i = 0; i < 64; ++i)
                budget.rememberImageView(QString::number(i, 16).rightJustified(64, '0'),
                                         { { "zoom", 2 }, { "x", .25 }, { "y", .75 } });
            require(budget.checkpoint(&snapshot),
                    "Image views prevented a reading-position checkpoint");
            const auto bounded = storage::readBookState(finishPaths, "image-view-budget").object;
            require(bounded.value("large_optional").toString().size() == 10000
                            && bounded.value("image_views").toArray().size() < 64
                            && QJsonDocument(bounded).toJson(QJsonDocument::Compact).size()
                                    <= storage::maxJsonBytes,
                    "Image views did not respect the book byte budget or changed unrelated fields");
        }
        {
            // The page estimate is optional and can be rebuilt. Over the byte
            // limit its read spine items go first, then the record, and only
            // then image views.
            // Use a whole-book layout without slices so the session leaves the seeded estimate alone.
            const auto mode = qgetenv("KOBALT_CHAPTER_MODE");
            qputenv("KOBALT_CHAPTER_MODE", "0");
            qputenv("KOBALT_CHAPTER_PAGES", "0");
            const auto views = [](int count) {
                QVector<QPair<QString, QJsonObject>> result;
                for (int i = 0; i < count; ++i)
                    result.append({ QString::number(i, 16).rightJustified(64, 'e'),
                                    { { "zoom", 2 }, { "x", .25 }, { "y", .75 } } });
                return result;
            };
            QJsonArray weights, run{ 0 };
            for (int i = 0; i < 10; ++i)
                weights.append(1.0);
            for (int i = 0; i < 500; ++i)
                run.append(100000);
            const QJsonObject estimate{ { "version", 1 },
                                        { "weights", weights },
                                        { "layout", "test" },
                                        { "spine_items", 600 },
                                        { "page", 7 },
                                        { "item_page", 2 },
                                        { "place", QJsonArray{ 0, 0, 1, 4 } },
                                        { "read", QJsonArray{ run } } };
            QJsonObject base;
            {
                auto session = open(QSize(758, 900), {}, "estimate-base");
                const auto hash = session->sourceHash();
                ReadingBook book(std::move(session), finishPaths.bookState("estimate-base"),
                                 finishPaths, "estimate-base", hash, nullptr, {}, {});
                QJsonObject snapshot;
                require(book.checkpoint(&snapshot), "Cannot save the page-estimate base");
                base = storage::readBookState(finishPaths, "estimate-base").object;
            }
            for (const int count : { 20, 64 }) {
                const QString identity = QString("estimate-budget-%1").arg(count);
                auto seed = base;
                seed["book"] = identity;
                seed["page_estimate"] = estimate;
                seed["large_optional"] = QString();
                const int room = int(storage::maxJsonBytes
                                     - QJsonDocument(seed).toJson(QJsonDocument::Compact).size());
                seed["large_optional"] = QString(room - 150, 'x');
                require(storage::writeBookState(finishPaths, identity, seed),
                        "Cannot seed the page-estimate byte budget");
                auto session = open(QSize(758, 900), seed, identity);
                const auto hash = session->sourceHash();
                ReadingBook book(std::move(session), finishPaths.bookState(identity), finishPaths,
                                 identity, hash, nullptr, {}, {});
                for (const auto &view : views(count))
                    book.rememberImageView(view.first, view.second);
                QJsonObject snapshot;
                require(book.checkpoint(&snapshot),
                        "The page estimate prevented a reading-position checkpoint");
                const auto saved = storage::readBookState(finishPaths, identity).object;
                const auto record = saved.value("page_estimate").toObject();
                const int kept = saved.value("image_views").toArray().size();
                require(QJsonDocument(saved).toJson(QJsonDocument::Compact).size()
                                        <= storage::maxJsonBytes
                                && saved.value("large_optional").toString().size() == room - 150,
                        "The page estimate broke the byte limit or changed unrelated fields");
                if (count == 20)
                    require(!record.isEmpty() && !record.contains("read")
                                    && record.value("page").toInt() == 7 && kept == 20,
                            "The read spine items must go first, before image views");
                else
                    require(record.isEmpty() && kept > 0 && kept < 64,
                            "The page estimate must go before image views are trimmed");
            }
            qunsetenv("KOBALT_CHAPTER_PAGES");
            if (mode.isNull())
                qunsetenv("KOBALT_CHAPTER_MODE");
            else
                qputenv("KOBALT_CHAPTER_MODE", mode);
        }
#if __has_include(<koblaze.h>)
        {
            // Chapter mode saves its page estimate with the reading position,
            // and the book opens again with the same page numbers.
            // Keep the Accurate pin of the test runner for the checks after this one.
            const auto pinned = qgetenv("KOBALT_CHAPTER_MODE");
            qputenv("KOBALT_CHAPTER_MODE", "1");
            qputenv("KOBALT_CHAPTER_PAGES", "2");
            {
                const QString identity = "finish-across-slices";
                const auto typeTester =
                        QStringLiteral(KOBALT_TEST_FIXTURES) + "/trevelyans-type-tester.kepub.epub";
                auto session = std::make_unique<ReaderSession>(test::readerFonts(),
                                                               test::readerPlaceholder());
                auto access = std::make_shared<SourceLease>();
                bool opened = false;
                session->open({ identity,
                                typeTester,
                                QSize(758, 900),
                                {},
                                {},
                                access,
                                localResourceFactory(typeTester, access) },
                              [&](OpeningResult result) {
                                  require(result.ready(), qPrintable(openingMessage(result)));
                                  opened = true;
                              });
                waitUntil([&] { return opened; });
                const auto hash = session->sourceHash();
                ReadingBook book(std::move(session), finishPaths.bookState(identity), finishPaths,
                                 identity, hash, nullptr, {}, {});
                auto *reader = book.session();
                require(!book.offerFinish(), "Opening a book offered to finish it");
                require(reader->goToFraction(.93), "Cannot seek near the book end");
                waitUntil([&] { return !reader->busy(); });
                require(reader->progressFraction() >= .9 && reader->continuesAfter(),
                        "The near-end fixture must still have a later slice");
                require(book.offerFinish(), "Fast mode must offer to finish at 90% on exit");
            }
            const QString identity = "page-estimate";
            const auto waitForMeasurement = [](ReaderSession &session) {
                // Neighbour work ends before measurement. Turning again can interrupt it.
                // Chapter word counts become available after every item is measured.
                waitUntil([&] {
                    return !session.busy() && !session.preparingNeighbours()
                            && session.totalWords() >= 0;
                });
            };
            QJsonObject shown;
            {
                auto session = open(QSize(758, 900), {}, identity);
                waitForMeasurement(*session);
                for (int turn = 0; turn < 3; ++turn) {
                    require(session->turn(1), "Cannot turn in chapter mode");
                    waitUntil([&] { return !session->busy() && !session->preparingNeighbours(); });
                }
                shown = session->state();
                require(shown.value("rough_page").toInt() > 1
                                && shown.value("page_estimate").isObject(),
                        "Chapter mode has no page estimate in its frame");
                require(shown.value("chapter_load_ms").toDouble(-1) >= 0,
                        "Chapter mode has no chapter load time in its frame");
                const auto hash = session->sourceHash();
                ReadingBook book(std::move(session), finishPaths.bookState(identity), finishPaths,
                                 identity, hash, nullptr, {}, {});
                QJsonObject snapshot;
                require(book.checkpoint(&snapshot), "Cannot save the chapter-mode position");
            }
            const auto saved = storage::readBookState(finishPaths, identity).object;
            const auto record = saved.value("page_estimate").toObject();
            require(record.value("page").toInt() == shown.value("rough_page").toInt()
                            && record.value("item_page").toInt()
                                    == shown.value("rough_item_page").toInt()
                            && !saved.contains("rough_page") && !saved.contains("chapter_load_ms"),
                    "The saved record must hold the shown page, without the frame values");
            // The saved estimate is available on the opening frame, before
            // measurement. The first turn continues from the saved numbers.
            const auto turnOnce = [&](ReaderSession &session, int expectedPage) {
                const auto opening = session.state();
                session.readerPresented();
                waitForMeasurement(session);
                require(opening.value("rough_page").toInt() == expectedPage
                                && opening.value("rough_pages") == shown.value("rough_pages")
                                && opening.value("rough_pages_estimated").toBool(),
                        "Reopening did not immediately show the saved estimate");
                require(session.turn(1), "Cannot turn in chapter mode");
                waitUntil([&] { return !session.busy(); });
                return session.state();
            };
            // The checkpoint size limit drops hints before the page estimate.
            // Reopen as the reader does, with scanning deferred until first paint.
            auto withoutHints = saved;
            withoutHints.remove("main_text_hints");
            auto session = open(QSize(758, 900), withoutHints, identity, {}, false, {}, nullptr, {},
                                false, true);
            const auto hash = session->sourceHash();
            ReadingBook reopened(std::move(session), finishPaths.bookState(identity), finishPaths,
                                 identity, hash, nullptr, {}, {});
            const auto again = turnOnce(*reopened.session(), record.value("page").toInt());
            require(again.value("rough_page").toInt() == shown.value("rough_page").toInt() + 1
                            && again.value("rough_item_page").toInt()
                                    == shown.value("rough_item_page").toInt() + 1,
                    "The book must open again with the saved page numbers");
            // A record whose numbers are ahead of the estimate, as after a
            // correction while reading, opens with its own numbers.
            auto ahead = saved;
            auto aheadRecord = record;
            aheadRecord["page"] = record.value("page").toInt() + 5;
            aheadRecord["item_page"] = record.value("item_page").toInt() + 5;
            ahead["page_estimate"] = aheadRecord;
            ahead["book"] = "page-estimate-ahead";
            require(storage::writeBookState(finishPaths, "page-estimate-ahead", ahead),
                    "Cannot seed a page estimate ahead of the estimate");
            auto aheadSession =
                    open(QSize(758, 900),
                         storage::readBookState(finishPaths, "page-estimate-ahead").object,
                         "page-estimate-ahead");
            const auto aheadState = turnOnce(*aheadSession, aheadRecord.value("page").toInt());
            require(aheadState.value("rough_page").toInt() == shown.value("rough_page").toInt() + 6
                            && aheadState.value("rough_item_page").toInt()
                                    == shown.value("rough_item_page").toInt() + 6,
                    "The saved page numbers must come from the record");
            if (pinned.isEmpty())
                qunsetenv("KOBALT_CHAPTER_MODE");
            else
                qputenv("KOBALT_CHAPTER_MODE", pinned);
            qunsetenv("KOBALT_CHAPTER_PAGES");
        }
#endif
        for (const auto &flag : { QJsonValue(), QJsonValue("invalid"), QJsonValue(true) }) {
            const QString identity = "finish-book";
            QJsonObject original{ { "schema", 1 },
                                  { "book", identity },
                                  { "extra", QJsonObject{ { "keep", "value" } } },
                                  { "suppress_finish_prompt", flag },
                                  { "hide_book_on_sleep_screen", flag },
                                  { "dictionary_id", "dictionary" } };
            if (flag.isNull())
                original.remove("suppress_finish_prompt");
            require(storage::writeBookState(finishPaths, identity, original,
                                            finishPaths.bookState(identity)),
                    "Cannot prepare finish state");
            auto session = open();
            require(session->style(32, 150), "Cannot set finish-book appearance");
            waitUntil([&] { return !session->busy(); });
            require(session->goToFraction(1), "Cannot reach the last page of the book");
            waitUntil([&] { return !session->busy(); });
            const auto hash = session->sourceHash();
            ReadingBook book(std::move(session), finishPaths.bookState(identity), finishPaths,
                             identity, hash, nullptr, {}, {});
            require(book.hideBookOnSleepScreen() == flag.toBool(false),
                    "Missing or invalid sleep privacy changed the default");
            book.setHideBookOnSleepScreen(true);
            require(book.offerFinish() == !flag.toBool(false),
                    "Missing or invalid finish flag changed default");
            const auto position = book.checkpointState().value("position");
            BookmarkStore bookmarks(finishPaths.annotations(), identity, hash, "Finish test",
                                    finishPaths.database());
            HighlightStore highlights(finishPaths.annotations(), identity, hash, "Finish test",
                                      finishPaths.database());
            require(bookmarks.load() && highlights.load(), "Cannot load finish annotations");
            const QVector<Bookmark> savedBookmarks{ { position.toString(), "chapter", "excerpt",
                                                      QDateTime::fromString("2026-11-01T09:00:00Z",
                                                                            Qt::ISODate) } };
            auto annotation = Highlight{};
            annotation.id = "finish-annotation";
            annotation.start = position.toString();
            annotation.end = position.toString() + ".1";
            annotation.text = "Saved passage";
            annotation.created = QDateTime::currentDateTimeUtc();
            annotation.note = "Keep this note";
            bookmarks.setBookmarks(savedBookmarks);
            highlights.setHighlights({ annotation });
            require(bookmarks.save() && highlights.save(), "Cannot prepare finish annotations");
            book.suppressFinishPrompt();
            require(!book.offerFinish(), "Suppression still offers finish");
            QJsonObject snapshot;
            require(book.checkpoint(&snapshot), "Suppression checkpoint failed");
            const auto stored =
                    storage::readBookState(finishPaths, identity, finishPaths.bookState(identity))
                            .object;
            require(stored.value("hide_book_on_sleep_screen").toBool()
                            && stored.value("suppress_finish_prompt").toBool()
                            && stored.value("extra") == original.value("extra")
                            && stored.value("dictionary_id") == original.value("dictionary_id")
                            && stored.value("position") == position
                            && stored.value("finished_position").toString().isEmpty(),
                    "Suppression changed saved position, finish state or supported extra fields");
            require(bookmarks.load() && bookmarks.bookmarks() == savedBookmarks && highlights.load()
                            && highlights.highlights().size() == 1
                            && highlights.highlights().first().note == annotation.note,
                    "Suppression changed bookmarks or annotations");
            book.markFinished();
            require(!book.checkpointState().value("finished_position").toString().isEmpty(),
                    "Suppressing the prompt disabled explicit finishing");
            require(book.checkpoint(&snapshot), "Cannot save finished checkpoint");
            const auto finished = storage::readBookState(finishPaths, identity).object;
            // Reopening must reset progress without resetting book preferences or annotations.
            auto reopened = open(QSize(758, 900), finished, identity);
            require(reopened->page() == 0 && reopened->fontSize() == book.session()->fontSize(),
                    "Finished book did not restart with its saved appearance");
            auto retained = book.session()->retained();
            require(bool(retained), "Cannot retain finished document");
            retained = open(QSize(758, 900), finished, identity, {}, false, std::move(retained));
            require(retained->page() == 0, "Retained finished book did not restart");
            {
                // A reload keeps the place and the finished mark of a finished
                // book, and leaves the host library's status as it was.
                Calls reloadCalls;
                auto reloaded =
                        open(QSize(758, 900), finished, identity, {}, false, {}, nullptr, {}, true);
                require(reloaded->openedForReload() && reloaded->page() == reloaded->pages() - 1,
                        "A reload restarted a finished book");
                ReadingBook reloadedBook(std::move(reloaded), finishPaths.bookState(identity),
                                         finishPaths, identity, hash,
                                         std::make_unique<Bridge>(reloadCalls), {}, {});
                require(reloadedBook.finishedHere() && !reloadedBook.offerFinish(),
                        "A reload lost the finished mark");
                reloadedBook.markNativeReading();
                require(reloadCalls.markedReading == 0,
                        "A reload marked a finished book as being read");
                require(!reloadedBook.checkpointState()
                                 .value("finished_position")
                                 .toString()
                                 .isEmpty(),
                        "A reload dropped the saved finished mark");
            }
            ReadingBook restarted(std::move(reopened), finishPaths.bookState(identity), finishPaths,
                                  identity, hash, nullptr, {}, {});
            require(restarted.checkpoint(&snapshot), "Cannot save restarted checkpoint");
            const auto started = storage::readBookState(finishPaths, identity).object;
            require(started.value("finished_position").toString().isEmpty()
                            && started.value("dictionary_id") == original.value("dictionary_id")
                            && started.value("extra") == original.value("extra")
                            && started.value("suppress_finish_prompt").toBool(),
                    "Restart changed book preferences or retained the finished marker");
            require(bookmarks.load() && bookmarks.bookmarks() == savedBookmarks && highlights.load()
                            && highlights.highlights().first().note == annotation.note,
                    "Restart changed annotations");
            auto reading = finished;
            reading.remove("finished_position");
            auto continued = open(QSize(758, 900), reading, identity);
            require(continued->page() == continued->pages() - 1,
                    "Unfinished book lost its saved position");
            const PositionCodec direct{
                [](const Engine &, const QString &location, QString *) { return location; },
                [](const Engine &engine, QString *) { return engine.position(); },
                [](const QString &location) { return location; }
            };
            // PBReader started the book again after Kobalt had finished it.
            auto hostReread = open(QSize(758, 900), finished, identity, direct, false, {}, nullptr,
                                   position.toString());
            require(hostReread->page() == continued->page(),
                    "A newer host passage must win over the old local finish");
            auto unmapped = open(QSize(758, 900), reading, identity, direct, false, {}, nullptr,
                                 "unresolvable-passage");
            require(unmapped->nativePositionFallback() && unmapped->page() == continued->page(),
                    "A failed host import must protect the passage and keep the local page");
            unmapped.reset();
            auto hostFinished = open(QSize(758, 900), reading, identity, direct, true, {}, nullptr,
                                     position.toString());
            require(hostFinished->page() == 0, "Host-finished book did not restart");
            auto hostFirstOpen = open(QSize(758, 900), {}, identity, {}, true);
            require(hostFirstOpen->page() == 0,
                    "First host-finished opening restored its native final location");
            auto hostRetained = continued->retained();
            require(bool(hostRetained), "Cannot retain host-finished document");
            hostRetained =
                    open(QSize(758, 900), reading, identity, {}, true, std::move(hostRetained));
            require(hostRetained->page() == 0, "Retained host-finished book did not restart");
        }
        storage::closeProfile();
    }
    qunsetenv("KOBALT_ANNOTATIONS_SQLITE");
    const auto historyValue = [&](const QString &statement) {
        QVariant value;
        require(storage::profileTransaction(paths.directory,
                                            [&](QSqlDatabase &db) {
                                                QSqlQuery query(db);
                                                if (!query.exec(statement) || !query.next())
                                                    return false;
                                                value = query.value(0);
                                                return true;
                                            }),
                "Cannot inspect reading history");
        return value;
    };

    for (const auto &identity : { QStringLiteral("file:///mnt/onboard/book.epub"),
                                  QStringLiteral("file:///mnt/onboard/book.kepub.epub") }) {
        Calls calls;
        calls.current.book = identity;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook sideload(std::move(session), paths.bookState(identity), paths, identity, hash,
                             std::make_unique<Bridge>(calls), {}, {});
        require(!sideload.usesNativeCloudSync() && sideload.canWriteNative(),
                "Sideloaded EPUB and KEPUB keep native local progress without excluding KOsync");
    }
    {
        qint64 clock = 4000;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), {}, paths, "host-clock", hash, nullptr, {}, {}, {}, {},
                         [&] { return clock; });
        book.observeReading();
        clock += 307342;
        require(book.readingMilliseconds() == 307342,
                "ReadingBook did not use its host's reading clock");
        book.stopReading();
        clock += 600000;
        require(book.readingMilliseconds() == 307342, "Stopped book counted deliberate sleep");
        book.observeReading();
        clock += 1000;
        require(book.readingMilliseconds() == 308342, "Resumed book changed clock domains");
        book.setReadingMenuPaused(true);
        clock += 300000;
        book.setReadingMenuPaused(true);
        require(book.readingMilliseconds() == 308342, "Standby in the menu counted as reading");
        book.sleepReading({});
        clock += 600000;
        book.observeReading();
        clock += 60000;
        require(book.readingMilliseconds() == 308342, "Wake to the menu counted as reading");
        book.setReadingMenuPaused(false);
        clock += 120000;
        book.stopReading();
        require(book.readingMilliseconds() == 428342,
                "Page time after dismissing the menu was lost");
    }
    // The host's policy is authoritative even when an identity looks like a local file.
    for (const bool enabled : { false, true }) {
        const QString identity = enabled ? "file:///host-managed.epub" : "host-private-id";
        Calls calls;
        calls.current.book = identity;
        calls.syncPolicy = [enabled] {
            return NativeSyncPolicy{ enabled, "host.sync.description" };
        };
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState(identity), paths, identity, hash,
                         std::make_unique<Bridge>(calls), calls.current, calls.current);
        require(book.usesNativeCloudSync() == enabled
                        && book.nativeSyncPolicy().descriptionKey == "host.sync.description",
                "Shared book replaced the host's sync policy with an identity guess");
        book.requestBookmark();
        require(bool(calls.bookmarkReply) == enabled, "Bookmark request ignored the host policy");
        if (enabled) {
            const ReadingProgress reply{ identity, "chapter.xhtml#remote", 2, 1, true };
            calls.bookmarkReply(reply);
            require(book.candidate() == reply
                            && book.writeNative("position", {}).status()
                                    == NativeSaveResult::Status::Conflict
                            && calls.writes == 0,
                    "A save overwrote a bookmark before the user chose a position");
            book.acknowledge(reply, false);
            require(book.writeNative("position", {}).saved() && calls.writes == 1,
                    "Keeping the local position did not allow a verified save");
        }
        book.releaseNative(false);
        require(book.usesNativeCloudSync() == enabled
                        && book.nativeSyncPolicy().descriptionKey == "host.sync.description",
                "Native revocation lost the publication's sync policy");
    }
    for (const auto result : { NativeActivityResult::NotRequired, NativeActivityResult::Completed,
                               NativeActivityResult::Failed }) {
        Calls calls;
        calls.current.status = 2;
        calls.openingResult = result;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), {}, paths, "store-id", hash,
                         std::make_unique<Bridge>(calls), calls.current, calls.current);
        book.markNativeReading();
        const auto saved = book.checkpointState().value("nickel_progress").toObject();
        require(saved.value("status").toInt()
                        == (result == NativeActivityResult::Completed ? 1 : 2),
                "Opening status advanced without a completed native operation");
    }
    for (const auto &original : { qt::object({ { "line_spacing", 122 } }), QJsonObject(),
                                  qt::object({ { "font_pixels", 31 },
                                               { "font_face", "Libron" },
                                               { "line_spacing", QJsonValue(QJsonValue::Null) },
                                               { "dark_mode", true } }) }) {
        auto migratedOriginal = original;
        appearance::migrateLineSpacing(migratedOriginal);
        const QString identity = "file:///mnt/onboard/kobalt-benchmark.kepub.epub";
        auto session =
                std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
        bool ready = false;
        auto lease = std::make_shared<SourceLease>();
        OpenRequest request{ identity,
                             path,
                             QSize(758, 900),
                             original,
                             {},
                             lease,
                             nativeResourceFactory(path, server.port(), lease) };
        request.temporaryAppearance = appearance::benchmarkTypography();
        request.originalAppearance = original;
        session->open(std::move(request), [&](const OpeningResult &result) {
            require(result.ready(), qPrintable(openingMessage(result)));
            ready = true;
        });
        waitUntil([&] { return ready; });
        require(session->temporaryTypography() && session->fontFace().isEmpty()
                        && session->fontSize() == defaultFontPixels()
                        && session->margin() == readingPixels(60)
                        && session->topMargin() == readingPixels(60)
                        && !session->state().value("dark_mode").toBool(),
                "Temporary appearance was lost during cold opening");
        require(!session->style(30, 100, "Libron", 0, "left") && !session->setWeight(2)
                        && !session->setHyphenation("on") && !session->setVerticalMargins(0),
                "Temporary appearance accepted a typography edit");
        session->setDarkMode(true);
        session->editAppearance(kobalt::appearance::Patch(original));
        waitUntil([&] { return !session->busy(); });
        const auto hash = session->sourceHash();
        const auto statePath = paths.bookState(identity);
        std::unique_ptr<ReaderSession> retained;
        {
            ReadingBook benchmark(std::move(session), statePath, paths, identity, hash, nullptr, {},
                                  {});
            QJsonObject snapshot;
            require(benchmark.checkpoint(&snapshot), "Benchmark checkpoint failed");
            require(snapshot.value("font_pixels").toInt() == defaultFontPixels(),
                    "Live snapshot lost benchmark appearance");
            const auto persisted = storage::readBookState(paths, identity, statePath).object;
            require(appearance::same(persisted, migratedOriginal),
                    "Checkpoint persisted temporary appearance or added absent keys");
            require(benchmark.session()->turn(1), "Benchmark cannot turn");
            waitUntil([&] { return !benchmark.session()->busy(); });
            require(benchmark.checkpoint(&snapshot), "Benchmark turn checkpoint failed");
            require(appearance::same(storage::readBookState(paths, identity, statePath).object,
                                     migratedOriginal),
                    "Turn checkpoint changed original appearance");
            require(!storage::readJson(paths.preferences()).contains(appearance::lastTextLayoutKey),
                    "Temporary benchmark typography became the next book's style");
            retained = benchmark.session()->retained();
            require(bool(retained), "Benchmark could not retain its parsed document");
        }
        require(appearance::same(storage::readBookState(paths, identity, statePath).object,
                                 migratedOriginal),
                "Closing changed original appearance");
        ready = false;
        lease = std::make_shared<SourceLease>();
        retained->open({ identity,
                         path,
                         QSize(758, 900),
                         storage::readBookState(paths, identity, statePath).object,
                         {},
                         lease,
                         nativeResourceFactory(path, server.port(), lease) },
                       [&](const OpeningResult &result) {
                           require(result.ready(), qPrintable(openingMessage(result)));
                           ready = true;
                       });
        waitUntil([&] { return ready; });
        require(!retained->temporaryTypography()
                        && retained->fontSize()
                                == original.value("font_pixels").toInt(defaultFontPixels())
                        && retained->spacing()
                                == migratedOriginal.value("line_spacing").toInt(defaultLineSpacing),
                "Normal reopening retained temporary typography");
        auto ordinary = open();
        require(!ordinary->temporaryTypography(),
                "Unmatched opening inherited benchmark typography");
    }
    {
        const QString identity = "checkpoint-fields";
        const auto statePath = paths.bookState(identity);
        const auto optional = qt::array(
                { false, QJsonValue(),
                  qt::object({ { "note", QString::fromUtf8("\xc3\xa9") + QChar(0) + "tail" } }) });
        const auto sleepPositions = qt::object({ { "layout", qt::object({ { "x", 0.25 } }) } });
        const auto original = qt::object({ { "schema", 1 },
                                           { "book", identity },
                                           { "sleep_positions", sleepPositions },
                                           { "future_optional", optional },
                                           { "future_null", QJsonValue() },
                                           { "dictionary_id", "old-dictionary" },
                                           { "chapter_title", "Old display title" },
                                           { "cached_pages", 123 } });
        require(storage::writeJson(statePath, original), "Cannot create legacy checkpoint fields");
        const auto imported = storage::readBookState(paths, identity, statePath);
        require(imported.status == storage::ReadStatus::Ok && imported.object == original,
                "Legacy checkpoint fields changed during import");
        {
            const PositionCodec positions{
                [](const Engine &, const QString &location, QString *) { return location; },
                [](const Engine &model, QString *) { return model.position(); },
                [](const QString &location) { return location; }
            };
            auto session = open(QSize(758, 900), imported.object, identity, positions);
            const auto hash = session->sourceHash();
            int failures = 0;
            ReadingBook book(std::move(session), statePath, paths, identity, hash, nullptr, {}, {});
            book.onCheckpointFailed([&] { ++failures; });
            require(!book.session()->state().value("beautifier_initials").toBool(),
                    "Beautifier must default off");
            book.session()->editAppearance(appearance::Patch({ { "beautifier_initials", true },
                                                               { "beautifier_spacing", true },
                                                               { "beautifier_indent", true } }));
            waitUntil([&] { return !book.session()->busy(); });
            for (const auto *key :
                 { "beautifier_initials", "beautifier_spacing", "beautifier_indent" })
                require(book.session()->state().value(key).toBool(), "Cannot enable beautifier");
            bool dictionarySaved = false;
            book.saveDictionaryChoice({}, [&](bool saved) {
                require(saved, "Cannot clear an imported dictionary choice");
                dictionarySaved = true;
            });
            waitUntil([&] { return dictionarySaved; });
            require(book.sleepPositions() == sleepPositions,
                    "Did not load the book sleep placement");
            book.setSleepPositions({});
            QJsonObject snapshot;
            require(book.checkpoint(&snapshot), "Cannot save imported checkpoint fields");
            auto saved = storage::readBookState(paths, identity).object;
            require(saved.value("future_optional") == optional && saved.contains("future_null")
                            && saved.value("future_null").isNull(),
                    "Opening checkpoint lost optional fields");
            require(!saved.contains("dictionary_id"),
                    "Checkpoint restored a cleared dictionary choice");
            require(!saved.contains("sleep_positions"),
                    "Checkpoint restored a cleared book sleep placement");
            require(saved.value("beautifier_initials").toBool(),
                    "Checkpoint lost beautifier rendering state");
            {
                auto reopened = open(QSize(758, 900), saved, identity, positions);
                require(reopened->state().value("beautifier_initials").toBool(),
                        "Reopen lost beautifier rendering state");
            }
            require(snapshot.contains("chapter_title") && snapshot.contains("cached_pages")
                            && snapshot.contains("page"),
                    "Inspection snapshot lost display fields");
            require(book.checkpoint(&snapshot), "Cannot checkpoint again");
            // Hybrid can refine the page estimate between saves. It must match
            // this checkpoint's snapshot, while the other saved fields stay put.
            auto expected = saved;
            expected.insert("page_estimate", snapshot.value("page_estimate"));
            saved = storage::readBookState(paths, identity).object;
            require(saved == expected, "A repeated checkpoint changed more than the page estimate");
            for (const auto *key :
                 { "chapter_title", "chapter_page", "chapter_pages", "page", "pages", "next_page",
                   "text_font_face", "embedded_font_count", "cached_pages", "continues_before",
                   "continues_after", "book_fraction", "whole_book_failed",
                   "whole_book_memory_limited" })
                require(!saved.contains(key),
                        qPrintable(QStringLiteral("Checkpoint persisted the display-only field %1")
                                           .arg(QLatin1String(key))));
            require(book.session()->turn(1), "Cannot turn before background checkpoint");
            waitUntil([&] { return !book.session()->busy(); });
            snapshot = book.queueCheckpoint();
            waitUntil([&] { return !book.savesPending(); });
            saved = storage::readBookState(paths, identity).object;
            require(saved.value("future_optional") == optional
                            && saved.value("position") == snapshot.value("position"),
                    "Background checkpoint lost optional fields or reading position");
            require(storage::profileTransaction(
                            paths.directory,
                            [](QSqlDatabase &db) {
                                QSqlQuery query(db);
                                return query.exec(
                                        "CREATE TRIGGER refuse_fields BEFORE UPDATE ON book_state "
                                        "BEGIN SELECT RAISE(ABORT,'test'); END");
                            }),
                    "Cannot obstruct preserved checkpoint");
            require(book.session()->turn(1), "Cannot turn before failed checkpoint");
            waitUntil([&] { return !book.session()->busy(); });
            const auto failedSnapshot = book.queueCheckpoint();
            require(!failedSnapshot.isEmpty(), "Cannot queue obstructed checkpoint");
            waitUntil([&] { return failures == 1; });
            require(storage::readBookState(paths, identity).object == saved,
                    "Failed checkpoint changed saved fields");
            require(storage::profileTransaction(paths.directory,
                                                [](QSqlDatabase &db) {
                                                    QSqlQuery query(db);
                                                    return query.exec("DROP TRIGGER refuse_fields");
                                                })
                            && book.checkpoint(&snapshot),
                    "Cannot retry preserved checkpoint");
            const auto retried = storage::readBookState(paths, identity).object;
            require(retried.value("future_optional") == optional
                            && retried.value("position") == failedSnapshot.value("position")
                            && retried.value("position") == snapshot.value("position"),
                    "Retried checkpoint lost optional fields or reading position");
        }
        require(storage::writeBookState(paths, identity, qt::object({ { "book", identity } })),
                "Cannot reset book state");
        {
            auto session = open();
            const auto hash = session->sourceHash();
            ReadingBook book(std::move(session), statePath, paths, identity, hash, nullptr, {}, {});
            QJsonObject snapshot;
            require(book.checkpoint(&snapshot), "Cannot checkpoint after explicit reset");
            const auto saved = storage::readBookState(paths, identity).object;
            require(!saved.contains("future_optional") && !saved.contains("future_null")
                            && !saved.contains("dictionary_id"),
                    "Reopening restored explicitly reset fields");
        }
    }
    for (const bool newlyUnread : { true, false }) {
        const QString identity = newlyUnread ? "native-unread-reset" : "native-unread-acknowledged";
        Calls calls;
        calls.current = { identity, {}, 0, 0, true };
        auto previous = calls.current;
        if (newlyUnread) {
            previous.status = 1;
            previous.location = "old-position";
        }
        auto original = qt::object({ { "schema", 1 },
                                     { "book", identity },
                                     { "future_optional", "keep" },
                                     { "dictionary_id", "old-dictionary" },
                                     { "nickel_progress", previous.json() } });
        auto prior = open();
        bool marked = false;
        prior->chapterBoundaryActions(1, [&](const auto &actions) {
            for (const auto &action : actions)
                if (action.start && !action.reset)
                    marked = action.apply();
            require(marked, "Cannot mark a main-text start");
        });
        waitUntil([&] { return marked && !prior->busy(); });
        const auto marks = prior->mainTextMarks();
        original["main_text_marks"] = marks;
        original["fingerprint"] = QString::fromLatin1(prior->sourceHash());
        original[textpresets::bookKey] = "classic";
        prior.reset();
        require(storage::writePreferences(paths.preferences(),
                                          qt::object({ { textpresets::newBookKey, "modern" } })),
                "Cannot choose a new-book preset");
        require(storage::writeBookState(paths, identity, original),
                "Cannot seed native unread checkpoint");
        // Nickel's coordinator resets the opening snapshot without replacing
        // the stored record first. An acknowledged unread state is not a reset.
        auto opening = original;
        require(resetNativeUnread(opening, calls.current) == newlyUnread,
                "Unexpected native unread reset");
        auto session = open(QSize(758, 900), opening, identity);
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState(identity), paths, identity, hash,
                         std::make_unique<Bridge>(calls), calls.current, calls.current);
        require(book.session()->savedStateMatched() && book.session()->mainTextMarks() == marks,
                "A native unread reset lost the matching chapter marks");
        require(book.textPreset() == "classic",
                "A native unread reset replaced the book's own text preset");
        QJsonObject snapshot;
        require(book.checkpoint(&snapshot), "Cannot checkpoint native unread state");
        const auto saved = storage::readBookState(paths, identity).object;
        require(saved.value(textpresets::bookKey).toString() == book.textPreset(),
                "The first checkpoint lost the selected preset");
        require(saved.value("future_optional") == "keep"
                        && saved.value("dictionary_id") == "old-dictionary",
                "A native unread reset dropped the book's settings");
    }
    {
        // A reset removes reading progress and nothing else.
        const ReadingProgress unread{ "unread-fields", {}, 0, 0, true };
        ReadingProgress read = unread;
        read.status = 1;
        read.location = "old-position";
        auto record = qt::object({ { "book", "unread-fields" },
                                   { "position", "/body/DocFragment[3]/p[2]/text().0" },
                                   { "percent", 42 },
                                   { "stats_main_percent", 40 },
                                   { "finished_position", "/end" },
                                   { "suppress_finish_prompt", true },
                                   { "nickel_progress", read.json() },
                                   { "font_face", "NV Jost" },
                                   { "font_pixels", 31 },
                                   { "margin_pixels", 24 },
                                   { textpresets::bookKey, "classic" },
                                   { "dictionary_id", "dictionary" },
                                   { "page_estimate", qt::object({ { "pages", 12 } }) } });
        require(resetNativeUnread(record, unread), "A read book was not reset");
        for (const auto *key : { "position", "percent", "stats_main_percent", "finished_position",
                                 "suppress_finish_prompt", "nickel_progress" })
            require(!record.contains(QLatin1String(key)),
                    qPrintable(QStringLiteral("A reset kept %1").arg(key)));
        require(record.value("font_face") == "NV Jost" && record.value("font_pixels") == 31
                        && record.value("margin_pixels") == 24
                        && record.value(textpresets::bookKey) == "classic"
                        && record.value("dictionary_id") == "dictionary"
                        && record.contains("page_estimate"),
                "A reset removed a book setting");
    }
    {
        auto session = open();
        const auto hash = session->sourceHash();
        require(storage::writeJson(paths.preferences(),
                                   qt::object({ { "show_clock", false },
                                                { "header_text_size", "large" },
                                                { "orientation", 2 } })),
                "Cannot save global layout");
        // History work may cross a clock tick after the stop boundary.
        bool delayHistoryClock = false;
        ReadingBook local(std::move(session), paths.bookState("local-id"), paths, "local-id", hash,
                          nullptr, {}, {}, {}, [&] {
                              if (delayHistoryClock)
                                  QThread::msleep(10);
                              return QDateTime::currentMSecsSinceEpoch();
                          });
        bool dictionarySaved = false;
        local.saveDictionaryChoice("test-dictionary", [&](bool saved) {
            require(saved, "Cannot save dictionary choice");
            dictionarySaved = true;
        });
        // The choice is saved before the call returns, so the next
        // checkpoint already carries it.
        require(dictionarySaved, "The dictionary choice did not save synchronously");
        const auto dictionarySnapshot = local.queueCheckpoint();
        require(!dictionarySnapshot.isEmpty(),
                "Cannot queue a checkpoint after the dictionary write");
        require(dictionarySnapshot.value("dictionary_id") == "test-dictionary",
                "A checkpoint after the dictionary choice left it out");
        waitUntil([&] { return dictionarySaved && !local.savesPending(); });
        require(storage::readBookState(paths, "local-id").object.value("dictionary_id")
                        == "test-dictionary",
                "A queued checkpoint replaced a later dictionary choice");
        QJsonObject layoutSnapshot;
        require(local.checkpoint(&layoutSnapshot), "Cannot checkpoint book layout");
        const auto savedLayout = storage::readBookState(paths, "local-id").object;
        require(!savedLayout.contains("show_clock") && !savedLayout.contains("header_text_size")
                        && !savedLayout.contains("orientation")
                        && !savedLayout.contains("margin_pixels"),
                "Checkpoint persisted global layout with a book");
        require(savedLayout["dictionary_id"].toString() == "test-dictionary",
                "Checkpoint lost dictionary choice");
        require(storage::readJson(paths.preferences()).value("orientation").toInt() == 2
                        && !layoutSnapshot.value("show_clock").toBool(),
                "Checkpoint lost shared rotation or layout inspection");
        require(local.session()->setVerticalMargins(readingPixels(36)),
                "Cannot change shared vertical margins");
        waitUntil([&] { return !local.session()->busy(); });
        require(local.checkpoint(&layoutSnapshot), "Cannot checkpoint changed global margins");
        require(storage::readJson(paths.preferences())
                                .value(appearance::pageMarginsKey)
                                .toObject()
                                .value("top_margin_pixels")
                                .toInt()
                        == 36,
                "A margins-only change was skipped by checkpoint caching");
        require(!local.usesNativeCloudSync(), "Local opaque identities remain eligible for KOsync");
        require(!local.canWriteNative() && !local.deviceTransition(),
                "Local book acquired platform services");
        waitUntil([&] {
            return local.session()->bookPages() > 0 && local.session()->totalWords() > 0;
        });
        require(local.estimates().learningPace && local.estimates().bookMilliseconds > 0,
                "Local book did not provide a rough estimate after counting pages and words");
        local.pollProgress();
        local.observeProgress();
        require(!local.readProgress().valid && !local.pendingProgress(),
                "Local book invented external progress");
        local.observeReading();
        tick();
        delayHistoryClock = true;
        local.stopReading();
        delayHistoryClock = false;
        auto active = local.readingMilliseconds();
        require(active > 0, "Local reading time did not run without a bridge");
        require(local.tracksReadingHistory()
                        && historyValue(
                                   "SELECT SUM(active_ms) FROM reading_sessions WHERE identity='local-id'")
                                        .toLongLong()
                                == active
                        && historyValue(
                                   "SELECT COUNT(*) FROM reading_sessions WHERE identity='local-id' AND status='completed'")
                                        .toInt()
                                == 1,
                "Local stop did not persist reading history");
        local.observeReading();
        tick();
        require(local.checkpointReadingHistory(), "Active interval checkpoint failed");
        QJsonObject unchangedCheckpoint;
        require(local.checkpoint(&unchangedCheckpoint), "Initial unchanged-checkpoint fixture");
        require(storage::profileTransaction(
                        paths.directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec("CREATE TABLE history_write_audit(value INTEGER)")
                                    && query.exec(
                                            "CREATE TRIGGER audit_history AFTER UPDATE ON reading_sessions BEGIN INSERT INTO history_write_audit VALUES(1); END");
                        }),
                "History write audit fixture");
        tick();
        require(local.checkpoint(&unchangedCheckpoint)
                        && historyValue("SELECT COUNT(*) FROM history_write_audit").toInt() == 1,
                "Lifecycle checkpoint must save time even without a position change");
        require(local.session()->turn(1), "Cannot turn before routine checkpoint");
        waitUntil([&] { return !local.session()->busy(); });
        require(!local.queueCheckpoint().isEmpty(), "Cannot queue routine position checkpoint");
        storage::drainWriterThread();
        require(historyValue("SELECT COUNT(*) FROM history_write_audit").toInt() == 1,
                "Routine position checkpoint added a synced history write");
        require(local.checkpointReadingHistory()
                        && historyValue("SELECT COUNT(*) FROM history_write_audit").toInt() == 2,
                "Periodic checkpoint skipped time without a page turn");
        require(storage::profileTransaction(paths.directory,
                                            [](QSqlDatabase &db) {
                                                QSqlQuery query(db);
                                                return query.exec("DROP TRIGGER audit_history")
                                                        && query.exec(
                                                                "DROP TABLE history_write_audit");
                                            }),
                "Remove history write audit");

        require(storage::profileTransaction(
                        paths.directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec(
                                    "CREATE TRIGGER fail_history BEFORE UPDATE ON reading_sessions BEGIN SELECT RAISE(ABORT,'test'); END");
                        }),
                "History failure fixture");
        require(!local.checkpointReadingHistory(), "Blocked history update succeeded");
        QJsonObject independentCheckpoint;
        require(!local.checkpoint(&independentCheckpoint),
                "A lifecycle checkpoint must report history failure");
        require(storage::profileTransaction(paths.directory,
                                            [](QSqlDatabase &db) {
                                                QSqlQuery query(db);
                                                return query.exec("DROP TRIGGER fail_history");
                                            })
                        && local.checkpointReadingHistory(),
                "History update retry failed");

        local.stopReading();
        require(historyValue("SELECT COUNT(*) FROM reading_sessions WHERE identity='local-id'")
                                .toInt()
                        == 2,
                "Resume did not start a separate interval");
        active = local.readingMilliseconds();

        tick();
        require(local.readingMilliseconds() == active, "Stopped local reading time kept running");
        require(local.session()->goToFraction(1), "Cannot reach the final page");
        waitUntil([&] { return !local.session()->busy(); });
        require(local.offerFinish(), "Local book cannot be marked finished without a bridge");
        local.markFinished();
        require(!local.offerFinish(), "Local book repeatedly offered the same finish position");
        require(local.writeNative({}, "no native mapping").status()
                        == NativeSaveResult::Status::LocalOnly,
                "Local-only save required a platform position");
        QJsonObject snapshot;
        require(local.checkpoint(&snapshot), "Local checkpoint failed");
        require(persistedBook(snapshot) == storage::readBookState(paths, "local-id").object,
                "Local checkpoint fields changed on disk");
        require(snapshot.value("book") == QStringLiteral("local-id")
                        && snapshot.value("schema") == 1
                        && snapshot.value("fingerprint").toString() == QString::fromLatin1(hash)
                        && !snapshot.value("finished_position").toString().isEmpty()
                        && snapshot.value("native_writeback") == QStringLiteral("local-only")
                        && snapshot.value("native_writeback_error").toString().isEmpty(),
                "Local checkpoint lost identity, finish or writeback state");
        local.releaseNative();
        local.observeReading();
        tick();
        require(local.readingMilliseconds() == active && !local.offerFinish(),
                "Released local book became active again");
    }
    {
        auto session = open(QSize(400, 600));
        const auto hash = session->sourceHash();
        ReadingBook first(std::move(session), paths.bookState("pace-first"), paths, "pace-first",
                          hash, nullptr, {}, {});
        auto *model = first.session();
        waitUntil([&] { return model->bookPages() > 0 && model->totalWords() > 0; });
        const ReadingActivity activity{ model->state().value("position").toString(),
                                        0,
                                        model->bookPage(),
                                        model->bookPages(),
                                        0,
                                        model->totalWords(),
                                        model->chapterGraph(),
                                        model->graphSelection() };
        const int words = wordEstimates::pageWords(activity);
        require(words >= 2 && words < 1000, "Pace persistence fixture has no usable page sample");
        first.observeReading();
        // The default single-shot timer can wake early. Pace samples need at
        // least two seconds on the book's clock, not a requested timer delay.
        const auto sampleMilliseconds = qMax(2100, words * 60);
        waitUntil([&] { return first.readingMilliseconds() >= sampleMilliseconds; });
        require(model->turn(1), "Pace persistence fixture cannot turn");
        waitUntil([&] { return !model->busy(); });
        first.observeReading();
        first.stopReading();
        const auto saved =
                storage::readRecord(paths.directory, "reading-speed", paths.readingSpeed()).object;
        require(saved.value("samples").toInt() == 1 && saved.value("words").toDouble() == words,
                qPrintable(
                        QString("Stopping did not save accepted reading history: words=%1, elapsed=%2, page=%3, direction=%4, saved=%5")
                                .arg(words)
                                .arg(first.readingMilliseconds())
                                .arg(model->page())
                                .arg(model->turnDirection())
                                .arg(QString::fromUtf8(
                                        QJsonDocument(saved).toJson(QJsonDocument::Compact)))));
        ReadingSpeed expected;
        expected.restore(saved);
        auto next = open(QSize(400, 600));
        ReadingBook second(std::move(next), paths.bookState("pace-second"), paths, "pace-second",
                           hash, nullptr, {}, {});
        waitUntil([&] {
            return second.session()->bookPages() > 0 && second.session()->totalWords() > 0;
        });
        require(second.estimates().bookMilliseconds == expected.estimates(activity).bookMilliseconds
                        && second.estimates().learningPace,
                "Another book did not reuse saved partial history");
        second.observeReading();
        second.observeReading(false);
        second.stopReading();
        require(storage::readRecord(paths.directory, "reading-speed", paths.readingSpeed()).object
                        == saved,
                "Unsampled reading overwrote saved history");
    }
    {
        qputenv("KOBALT_ANNOTATIONS_SQLITE", "0");
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook legacy(std::move(session), paths.bookState("legacy-history"), paths,
                           "legacy-history", hash, nullptr, {}, {});
        require(!legacy.tracksReadingHistory(), "Legacy diagnostic backend enabled SQLite history");
        legacy.observeReading();
        tick();
        legacy.stopReading();
        require(historyValue(
                        "SELECT COUNT(*) FROM reading_sessions WHERE identity='legacy-history'")
                                .toInt()
                        == 0,
                "Legacy diagnostic backend wrote session history");
        qputenv("KOBALT_ANNOTATIONS_SQLITE", "1");
    }
    enum class Save { Position, Close, Activity, Appearance };
    for (const auto save : { Save::Position, Save::Close, Save::Activity, Save::Appearance }) {
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("usb-discard"), paths, "usb-discard",
                         hash, nullptr, {}, {});
        QSemaphore release;
        storage::RecordWriter blocker;
        require(blocker.tryPost([&] { return release.tryAcquire(1, 5000); }),
                "Cannot hold the profile worker");
        switch (save) {
        case Save::Position:
            book.queueCheckpoint();
            break;
        case Save::Close:
            book.checkpointForClose([](bool) { require(false, "Discarded close completed"); });
            break;
        case Save::Activity:
            book.saveReadingActivity();
            break;
        case Save::Appearance:
            book.rememberAppearance();
            break;
        }
        require(book.savesPending(), "Expected a queued book save");
        const bool released = book.discardQueuedWrites();
        release.release();
        require(released && !book.savesPending(), "USB left a discarded book save pending");
    }
    {
        auto session = open();
        const auto hash = session->sourceHash();
        qint64 utc = QDateTime(QDate(2026, 3, 10), QTime(12, 0)).toMSecsSinceEpoch();
        ReadingHistory prior(paths.directory, "prior", hash, {}, "Prior", {}, [&] { return utc; });
        prior.start(0, "start");
        utc += 60000;
        prior.stop(60000, "end");
        require(prior.save(), "Cannot save prior reading");
        ReadingBook book(std::move(session), paths.bookState("today"), paths, "today", hash,
                         nullptr, {}, {}, {}, [&] { return utc; });
        storage::RecordWriter blocker;
        QSemaphore release;
        require(blocker.tryPost([&] { return release.tryAcquire(1, 5000); }),
                "Cannot hold the profile worker");
        book.loadTodayReading();
        require(book.readingDayMilliseconds() == 0, "Today waited for the profile worker");
        utc += 86400000;
        book.loadTodayReading();
        release.release();
        storage::drainWriterThread();
        require(book.readingDayMilliseconds() == 0, "Yesterday's queued total leaked into today");
        utc -= 86400000;
        book.reloadTodayReading();
        storage::drainWriterThread();
        require(book.readingDayMilliseconds() == 60000, "Profile queue did not load prior reading");
    }
    for (const auto minutes : sessionTimeout::choices) {
        auto session = open(QSize(400, 600));
        const auto hash = session->sourceHash();
        const auto identity = QString("timeout-%1").arg(minutes);
        qint64 utc = 100000;
        ReadingBook book(std::move(session), paths.bookState(identity), paths, identity, hash,
                         nullptr, {}, {}, {}, [&] { return utc; });
        const auto count = [&] {
            return historyValue("SELECT COUNT(*) FROM reading_sessions WHERE identity='" + identity
                                + "'")
                    .toInt();
        };
        book.observeReading();
        tick();
        const QJsonObject preferences{ { sessionTimeout::preferenceKey, minutes } };
        book.sleepReading(preferences);
        bool drained = false;
        book.drainReadingSave([&](NativeActivityResult result) {
            require(result == NativeActivityResult::NotRequired, "Sleep native drain");
            drained = true;
        });
        waitUntil([&] { return drained; });
        const auto first = book.sessionReadingMilliseconds();
        require(first > 0, "Session timer fixture");
        utc -= 60000;
        book.observeReading();
        require(book.sessionReadingMilliseconds() >= first,
                "Backward wall clock expired the session");
        book.sleepReading(preferences);
        utc += minutes ? qint64(minutes) * 60000 - 1 : qint64(30) * 86400000;
        book.sleepReading(preferences);
        book.stopReading();
        book.observeReading();
        require(book.sessionReadingMilliseconds() >= first,
                "Short sleep or Never reset the session timer");
        book.checkpointReadingHistory();
        require(count() == 1, "Short sleep or Never split session history");
        book.sleepReading(preferences);
        drained = false;
        book.drainReadingSave([&](NativeActivityResult result) {
            require(result == NativeActivityResult::NotRequired, "Expired sleep native drain");
            drained = true;
        });
        waitUntil([&] { return drained; });
        const auto total = book.readingMilliseconds();
        utc += minutes ? qint64(minutes) * 60000 : qint64(30) * 86400000;
        book.observeReading();
        require(book.readingMilliseconds() >= total, "Rollover reset the cumulative reading clock");
        require(minutes ? book.sessionReadingMilliseconds() < first
                        : book.sessionReadingMilliseconds() >= first,
                "Expired sleep did not reset session time or Never did reset it");
        book.checkpointReadingHistory();
        require(count() == (minutes ? 2 : 1),
                "Exact timeout boundary split the wrong session count");
        book.stopReading();
    }
    {
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("sleep-history"), paths,
                         "sleep-history", hash, nullptr, {}, {}, {}, [] {
                             QThread::msleep(10);
                             return QDateTime::currentMSecsSinceEpoch();
                         });
        book.observeReading();
        tick();
        book.sleepReading({});
        const auto paused = book.readingMilliseconds();
        require(historyValue(
                        "SELECT SUM(active_ms) FROM reading_sessions WHERE identity='sleep-history'")
                                .toLongLong()
                        == paused,
                "Sleep history and reading time used different stop boundaries");
        book.stopReading();
        book.checkpointReadingHistory();
        tick();
        require(!book.readingActive() && book.readingMilliseconds() == paused,
                "Sleeping book kept counting reading time");
        require(historyValue(
                        "SELECT COUNT(*) FROM reading_sessions WHERE identity='sleep-history' AND status='active'")
                                .toInt()
                        == 1,
                "Sleep or hide completed a short session");
        book.observeReading();
        tick();
        book.sleepReading({});
        bool closed = false;
        book.checkpointForClose([&](bool saved) {
            require(saved, "Sleeping close save");
            closed = true;
        });
        waitUntil([&] { return closed; });
        require(historyValue(
                        "SELECT COUNT(*) FROM reading_sessions WHERE identity='sleep-history' AND status='completed'")
                                .toInt()
                        == 1,
                "Closing while sleeping did not finish the retained session");
    }
    {
        // Leaving the book ends the reading session while the checkpoint for
        // the finish question is still being written. That save is complete.
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("finish-history"), paths,
                         "finish-history", hash, nullptr, ReadingProgress(), ReadingProgress());
        const auto close = [&](bool stop) {
            bool closed = false, saved = false;
            book.checkpointForClose([&](bool ok) {
                saved = ok;
                closed = true;
            });
            if (stop)
                book.stopReading(true);
            waitUntil([&] { return closed; });
            return saved;
        };
        book.observeReading();
        tick();
        require(close(true), "Ending the session during a close save reported a failed save");
        require(close(false), "The save after the ended session failed");
        require(historyValue(
                        "SELECT COUNT(*) FROM reading_sessions WHERE identity='finish-history' AND status='completed'")
                                .toInt()
                        == 1,
                "The session that ended during a close save was not stored");
    }
    for (const bool closing : { false, true }) {
        for (const auto *outcome :
             { "success", "failure", "cancel", "destroy", "close-destroys" }) {
            const bool closeDestroys = QString(outcome) == "close-destroys";
            if (closeDestroys && !closing)
                continue;
            const QString identity =
                    QString("activity-continuation-%1-%2").arg(closing).arg(outcome);
            auto session = open();
            const auto hash = session->sourceHash();
            auto book = std::make_unique<ReadingBook>(std::move(session), paths.bookState(identity),
                                                      paths, identity, hash, nullptr,
                                                      ReadingProgress(), ReadingProgress());
            book->observeReading();
            QJsonObject snapshot;
            require(book->checkpoint(&snapshot), "Seed continuation history");
            const bool failure = QString(outcome) == "failure";
            if (failure)
                require(storage::profileTransaction(
                                paths.directory,
                                [](QSqlDatabase &db) {
                                    QSqlQuery query(db);
                                    return query.exec(
                                            "CREATE TRIGGER refuse_activity_history BEFORE UPDATE ON reading_sessions "
                                            "BEGIN SELECT RAISE(ABORT,'test'); END");
                                }),
                        "Refuse activity history");
            std::atomic_bool entered{ false }, released{ false };
            storage::RecordWriter blocker;

            struct Release
            {
                std::atomic_bool &released;

                ~Release() { released = true; }
            } release{ released };

            blocker.post(
                    [&] {
                        entered = true;
                        while (!released)
                            QThread::msleep(1);
                        return true;
                    },
                    {});
            waitUntil([&] { return entered.load(); });
            book->saveReadingActivity();
            require(book->session()->turn(1), "Turn while activity is blocked");
            waitUntil([&] { return !book->session()->busy(); });
            const auto newest = book->checkpointState().value("position");
            std::optional<bool> first, second;
            if (closing) {
                book->stopReading(true);
                book->checkpointForClose([&](bool ok) {
                    require(!first.has_value(), "First close request completed twice");
                    first = ok;
                    if (closeDestroys) {
                        book->discardPendingSaves();
                        book.reset();
                    }
                });
                book->checkpointForClose([&](bool ok) {
                    require(!second.has_value(), "Second close request completed twice");
                    second = ok;
                });
            } else {
                require(!book->queueCheckpoint().isEmpty(), "Queue checkpoint behind activity");
            }
            tick(30);
            require(!first.has_value() && !second.has_value() && book->savesPending(),
                    "Continuation ran before activity completed");
            released = true;
            if (QString(outcome) == "cancel")
                require(book->checkpoint(&snapshot), "Synchronous checkpoint cancels activity");
            if (QString(outcome) == "destroy") {
                book->discardPendingSaves();
                book.reset();
                storage::drainWriterThread();
                tick();
                require(!first.has_value() && !second.has_value(),
                        "Destroyed owner received an activity continuation");
            } else if (closeDestroys) {
                waitUntil([&] { return !book; });
                tick();
                require(first == true && !second.has_value(),
                        "Close continued callbacks after owner destruction");
            } else {
                waitUntil([&] {
                    return !book->savesPending()
                            && (!closing || (first.has_value() && second.has_value()));
                });
                if (closing)
                    require(first == !failure && second == !failure,
                            "Waiting close lost its completion or save outcome");
                if (!closing || !failure)
                    require(storage::readBookState(paths, identity).object.value("position")
                                    == newest,
                            "Activity completion lost the newer checkpoint");
            }
            if (failure)
                require(storage::profileTransaction(
                                paths.directory,
                                [](QSqlDatabase &db) {
                                    QSqlQuery query(db);
                                    return query.exec("DROP TRIGGER refuse_activity_history");
                                }),
                        "Release activity history");
        }
    }
    {
        const int originalPpi = readingPpi.exchange(300);
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("density-close"), paths,
                         "density-close", hash, nullptr, {}, {});
        require(book.session()->setVerticalMargins(readingPixels(36)), "Set close margin");
        waitUntil([&] { return !book.session()->busy(); });

        // Move to a different display while the close is waiting for the profile writer.
        QSemaphore entered, release;
        storage::RecordWriter blocker;
        blocker.post(
                [&] {
                    entered.release();
                    release.acquire();
                    return true;
                },
                {});
        entered.acquire();
        bool closed = false, saved = false;
        book.checkpointForClose([&](bool ok) {
            saved = ok;
            closed = true;
        });
        readingPpi.store(212);
        release.release();
        waitUntil([&] { return closed; });
        readingPpi.store(originalPpi);
        require(saved, "Save appearance on close");
        const auto preferences = storage::readPreferences(paths.preferences()).object;
        const auto text = preferences.value(appearance::lastTextLayoutKey).toObject();
        const auto margins = preferences.value(appearance::pageMarginsKey).toObject();
        require(text.value("reading_ppi").toInt() == 300
                        && margins.value("top_margin_pixels").toInt() == 36,
                "Queued close used the new display density for the previous layout");
    }
    {
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("appearance-retry"), paths,
                         "appearance-retry", hash, nullptr, {}, {});
        require(book.session()->setVerticalMargins(readingPixels(40)),
                "Set appearance retry margin");
        waitUntil([&] { return !book.session()->busy(); });
        const auto preferences = paths.preferences(), backup = preferences + ".retry-test";
        require(QFile::rename(preferences, backup) && QDir().mkpath(preferences),
                "Obstruct appearance write");
        book.rememberAppearance();
        storage::drainWriterThread();
        tick(); // Deliver the failure, then repair storage before the next attempt.
        require(QDir().rmdir(preferences) && QFile::rename(backup, preferences),
                "Restore appearance file");
        // A second writer changes the side margin while this book retries a vertical edit.
        const int side = book.session()->state().value("margin_pixels").toInt() == readingPixels(73)
                ? 61
                : 73;
        const auto independent = qt::object({ { "margin_pixels", side }, { "extra", 7 } });
        const auto edit = qt::object(
                { { "separate_setting", true }, { appearance::pageMarginsKey, independent } });
        require(storage::updatePreferences(preferences, {}, edit),
                "Edit preferences during the appearance retry");
        const auto checkMargins = [&] {
            const auto saved = storage::readPreferences(preferences).object;
            const auto margins = saved.value(appearance::pageMarginsKey).toObject();
            require(saved.value("separate_setting").toBool() && margins.value("extra").toInt() == 7,
                    "Appearance save lost independent preference fields");
            require(margins.value("margin_pixels").toInt() == side,
                    "Vertical edit overwrote another writer's side margin");
            require(appearance::bookDefaults(saved).value("margin_pixels").toInt()
                            == readingPixels(side),
                    "The next book lost the independent side margin");
        };
        require(book.session()->setVerticalMargins(readingPixels(48)),
                "Change model after failed appearance snapshot");
        waitUntil([&] { return !book.session()->busy(); });
        waitUntil([&] { return !book.savesPending(); });
        require(storage::readJson(preferences)
                                .value(appearance::pageMarginsKey)
                                .toObject()
                                .value("top_margin_pixels")
                                .toInt()
                        == 40,
                "Appearance retry rebuilt or lost the failed snapshot");
        checkMargins();
        book.rememberAppearance();
        waitUntil([&] { return !book.savesPending(); });
        require(storage::readJson(preferences)
                                .value(appearance::pageMarginsKey)
                                .toObject()
                                .value("top_margin_pixels")
                                .toInt()
                        == 48,
                "New appearance did not replace the retried snapshot");
        checkMargins();

        require(QFile::rename(preferences, backup) && QDir().mkpath(preferences),
                "Obstruct appearance before checkpoint");
        require(book.session()->setVerticalMargins(readingPixels(56)),
                "Set appearance before checkpoint");
        waitUntil([&] { return !book.session()->busy(); });
        book.rememberAppearance();
        storage::drainWriterThread();
        tick();
        require(QDir().rmdir(preferences) && QFile::rename(backup, preferences),
                "Restore appearance before checkpoint");
        require(book.session()->setVerticalMargins(readingPixels(64)),
                "Change appearance for explicit checkpoint");
        waitUntil([&] { return !book.session()->busy(); });
        QJsonObject snapshot;
        require(book.checkpoint(&snapshot), "Checkpoint supersedes appearance retry");
        tick(350);
        require(storage::readJson(preferences)
                                .value(appearance::pageMarginsKey)
                                .toObject()
                                .value("top_margin_pixels")
                                .toInt()
                        == 64,
                "Cancelled appearance retry overwrote checkpoint");
        checkMargins();

        require(QFile::rename(preferences, backup) && QDir().mkpath(preferences),
                "Obstruct appearance before close");
        require(book.session()->setVerticalMargins(readingPixels(72)),
                "Set appearance before close");
        waitUntil([&] { return !book.session()->busy(); });
        book.rememberAppearance();
        bool closed = false, saved = true;
        book.checkpointForClose([&](bool ok) {
            closed = true;
            saved = ok;
        });
        // The close callback can run before the writer clears its running flag.
        waitUntil([&] { return closed && !book.savesPending(); });
        require(!saved, "Failed appearance retry hid its failure on close");
        require(QDir().rmdir(preferences) && QFile::rename(backup, preferences),
                "Restore appearance after close");
    }
    {
        Calls calls;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("native-history"), paths,
                         "native-history", hash, std::make_unique<Bridge>(calls), {}, {});
        book.observeReading();
        tick();
        QJsonObject snapshot;
        require(book.checkpoint(&snapshot), "Native history initial checkpoint");
        require(storage::profileTransaction(
                        paths.directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec("CREATE TABLE native_history_audit(value INTEGER)")
                                    && query.exec(
                                            "CREATE TRIGGER audit_native_history AFTER UPDATE ON reading_sessions "
                                            "BEGIN INSERT INTO native_history_audit VALUES(1); END");
                        }),
                "Native history write audit");
        for (int turn = 0; turn < 3; ++turn) {
            require(book.session()->turn(1), "Native history page turn");
            waitUntil([&] { return !book.session()->busy(); });
            book.observeReading();
            require(!book.queueCheckpoint().isEmpty(), "Native history routine checkpoint");
            // The writer posts its checkpoint completion to this thread.
            waitUntil([&] { return !book.savesPending(); });
        }
        require(calls.observed == 4, "History displaced native activity reporting");
        require(historyValue("SELECT COUNT(*) FROM native_history_audit").toInt() == 0,
                "Page turns added history transactions");
        require(book.checkpointReadingHistory(), "Native history periodic checkpoint");
        require(historyValue("SELECT COUNT(*) FROM native_history_audit").toInt() == 1,
                "Periodic history save did not use one transaction");
        std::atomic_bool entered{ false }, released{ false };
        storage::RecordWriter blocker;

        struct Release
        {
            std::atomic_bool &released;

            ~Release() { released = true; }
        } release{ released };

        blocker.post(
                [&] {
                    entered = true;
                    while (!released)
                        QThread::msleep(1);
                    return true;
                },
                {});
        waitUntil([&] { return entered.load(); });
        book.stopReading(true);
        const auto duration = book.readingMilliseconds();
        require(!book.savesPending(),
                "Stopping activity should retain its interval until a commit point");
        require(calls.stopped == 1, "History delayed native session stop behind the local writer");
        bool closed = false, saved = false;
        book.checkpointForClose([&](bool ok) {
            closed = true;
            saved = ok;
        });
        tick();
        require(!closed, "Close did not wait for queued history");
        released = true;
        waitUntil([&] { return closed; });
        require(saved, "Native history close checkpoint failed");
        require(historyValue("SELECT COUNT(*) FROM native_history_audit").toInt() == 2,
                "Close rewrote the final history interval");
        require(historyValue(
                        "SELECT SUM(active_ms) FROM reading_sessions WHERE identity='native-history'")
                                .toLongLong()
                        == duration,
                "Native history lost or duplicated reading duration");
        require(historyValue(
                        "SELECT COUNT(*) FROM reading_sessions WHERE identity='native-history' AND status='completed'")
                                .toInt()
                        == 1,
                "Native history did not finish exactly one interval");
        require(storage::profileTransaction(
                        paths.directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec("DROP TRIGGER audit_native_history")
                                    && query.exec("DROP TABLE native_history_audit");
                        }),
                "Remove native history audit");
        book.observeReading();
        tick();
        storage::drainWriterThread();
        require(storage::profileTransaction(
                        paths.directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec(
                                    "CREATE TRIGGER refuse_native_history BEFORE UPDATE ON reading_sessions "
                                    "BEGIN SELECT RAISE(ABORT,'test'); END");
                        }),
                "Refuse final native history save");
        book.stopReading(true);
        closed = saved = false;
        book.checkpointForClose([&](bool ok) {
            closed = true;
            saved = ok;
        });
        waitUntil([&] { return closed; });
        require(!saved, "Close ignored a failed native history save");
        const auto stopped = book.readingMilliseconds();
        tick();
        require(book.readingMilliseconds() == stopped, "Failed close kept counting reading time");
        require(storage::profileTransaction(paths.directory,
                                            [](QSqlDatabase &db) {
                                                QSqlQuery query(db);
                                                return query.exec(
                                                        "DROP TRIGGER refuse_native_history");
                                            }),
                "Release final native history save");
        closed = saved = false;
        book.checkpointForClose([&](bool ok) {
            closed = true;
            saved = ok;
        });
        waitUntil([&] { return closed; });
        require(saved
                        && historyValue(
                                   "SELECT SUM(active_ms) FROM reading_sessions WHERE identity='native-history'")
                                        .toLongLong()
                                == stopped,
                "History retry lost or duplicated native reading time");
        book.releaseNative(false);
    }
    {
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("save-order"), paths, "save-order",
                         hash, nullptr, {}, {});
        std::atomic_bool entered{ false }, released{ false };
        storage::RecordWriter blocker;

        struct Release
        {
            std::atomic_bool &released;

            ~Release() { released = true; }
        } release{ released };

        blocker.post(
                [&] {
                    entered = true;
                    while (!released)
                        QThread::msleep(1);
                    return true;
                },
                {});
        waitUntil([&] { return entered.load(); });
        const auto older = book.queueCheckpoint();
        require(book.session()->turn(1), "First save-order turn");
        waitUntil([&] { return !book.session()->busy(); });
        book.saveReadingActivity();
        require(book.session()->turn(1), "Second save-order turn");
        waitUntil([&] { return !book.session()->busy(); });
        const auto newest = book.session()->state().value("position").toString();
        const auto queued = book.queueCheckpoint();
        require(queued.value("position").toString() == newest
                        && older.value("position") != queued.value("position"),
                "Deferred request did not return the current position");
        released = true;
        waitUntil([&] { return !book.savesPending(); });
        require(storage::readBookState(paths, "save-order").object.value("position").toString()
                        == newest,
                "An older activity snapshot replaced a newer explicit choice");
    }
    {
        struct DeferredBridge final : Bridge
        {
            using Bridge::Bridge;
            bool ready = false;
            int requests = 0;

            bool poll(bool requested, ReadingProgress &result) override
            {
                if (requested)
                    ++requests;
                if (!std::exchange(ready, false))
                    return false;
                result = read(nullptr);
                return true;
            }
        };

        Calls calls;
        calls.signalled = true;
        auto session = open();
        const auto hash = session->sourceHash();
        auto bridge = std::make_unique<DeferredBridge>(calls);
        auto *poll = bridge.get();
        ReadingBook book(std::move(session), paths.bookState("signalled-id"), paths, "signalled-id",
                         hash, std::move(bridge), calls.current, calls.current);
        ++calls.current.modified;
        calls.current.location = "chapter.xhtml#remote";
        book.pollProgress();
        require(poll->requests == 1 && !book.pendingProgress(),
                "A pending poll leaves the current reading position alone");
        poll->ready = true;
        book.pollProgress();
        require(poll->requests == 1 && book.pendingProgress() && book.candidate() == calls.current,
                "Collect a completed poll without waiting for another sync signal");
        book.releaseNative(false);
    }
    {
        // With the platform's change signals, the reader reads saved progress
        // only after a signal, never on the minute fallback.
        Calls calls;
        calls.signalled = true;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("signalled-id"), paths, "signalled-id",
                         hash, std::make_unique<Bridge>(calls), calls.current, calls.current);
        book.pollProgress();
        const int reads = calls.reads;
        require(reads > 0 && !book.pendingProgress(),
                "The first progress check did not read saved progress");
        ++calls.current.modified;
        calls.current.location = "chapter.xhtml#remote";
        // Waking invalidates the minute check; without a signal it still must not read.
        book.invalidateProgress();
        book.pollProgress();
        require(calls.reads == reads && !book.pendingProgress(),
                "A signalled bridge was read without a change");
        // A read that fails right after the signal is repeated at the next check.
        const auto remote = calls.current;
        calls.current.valid = false;
        calls.changed = true;
        book.pollProgress();
        require(calls.reads == reads + 1 && !book.pendingProgress(),
                "A failed signalled read was not attempted");
        calls.current = remote;
        book.pollProgress();
        require(calls.reads == reads + 2 && book.pendingProgress(),
                "A failed signalled read was not repeated");
        book.pollProgress();
        require(calls.reads == reads + 2, "A successful read kept repeating");
        // A position that never reads stops after three retries per signal.
        book.acknowledge(book.candidate(), false);
        calls.current.valid = false;
        calls.changed = true;
        for (int poll = 0; poll < 6; ++poll)
            book.pollProgress();
        require(calls.reads == reads + 6,
                "An unreadable position was not retried three times after a signal");
        book.releaseNative(false);
    }
    {
        // A successful opening read on Kobo counts as the first check and
        // leaves no change pending. The first check then reads nothing, and
        // the next signal still reads.
        Calls calls;
        calls.signalled = true;
        calls.changed = false;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("signalled-id"), paths, "signalled-id",
                         hash, std::make_unique<Bridge>(calls), calls.current, calls.current);
        book.pollProgress();
        require(calls.reads == 0, "The first check read the row the opening had just read");
        ++calls.current.modified;
        calls.current.location = "chapter.xhtml#remote";
        calls.changed = true;
        book.pollProgress();
        require(calls.reads == 1 && book.pendingProgress(),
                "A signal after the opening read was not checked");
        book.releaseNative(false);
    }
    {
        // Without Nickel's signals, the first check and each minute check
        // read, whether or not the opening left a change pending.
        Calls calls;
        calls.changed = false;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("unsignalled-id"), paths,
                         "unsignalled-id", hash, std::make_unique<Bridge>(calls), calls.current,
                         calls.current);
        book.pollProgress();
        require(calls.reads == 1, "The minute fallback skipped its first check");
        book.pollProgress();
        require(calls.reads == 1, "The minute fallback read again before a minute passed");
        // Waking invalidates the minute check, as the minute passing does.
        book.invalidateProgress();
        book.pollProgress();
        require(calls.reads == 2, "The minute fallback did not read again");
        book.releaseNative(false);
    }
    {
        Calls calls;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState("store-id"), paths, "store-id", hash,
                         std::make_unique<Bridge>(calls), calls.current, calls.current);
        require(book.usesNativeCloudSync(), "Downloaded native-library titles exclude KOsync");
        book.observeReading();
        require(calls.observed == 1, "Platform activity was not recorded");
        require(book.tracksReadingHistory(), "Native bridge excluded Kobalt session history");
        book.saveReadingActivity();
        waitUntil([&] { return !book.savesPending(); });
        storage::drainWriterThread();
        require(historyValue("SELECT COUNT(*) FROM reading_sessions WHERE identity='store-id'")
                                .toInt()
                        == 1,
                "Native bridge did not record Kobalt session history");

        calls.providesEstimates = true;
        calls.estimate = ReadingEstimates{ 12000, 45000, false };
        require(book.estimates().chapterMilliseconds == 12000
                        && book.estimates().bookMilliseconds == 45000
                        && !book.estimates().learningPace,
                "Platform estimates did not replace the session learning delay");
        calls.estimate = ReadingEstimates{};
        require(book.estimates().bookMilliseconds == -1 && !book.estimates().learningPace,
                "Unavailable platform counts became a local learning estimate");
        calls.providesEstimates = false;
        calls.transition = true;
        book.observeReading();
        require(book.deviceTransition() && !book.canWriteNative() && calls.observed == 1
                        && calls.stopped == 0 && book.readingActive(),
                "Device transition interrupted local reading or contacted the platform");
        require(book.writeNative("position", {}).status() == NativeSaveResult::Status::Deferred,
                "Deferred platform write blocked local checkpoint");
        require(book.nativeSaveResult().failed(),
                "Unavailable native storage was reported as intentional local-only progress");
        require(calls.writes == 0, "Platform write ran during transition");
        calls.transition = false;
        ++calls.current.modified;
        calls.current.location = "chapter.xhtml#remote";
        book.pollProgress();
        require(book.pendingProgress(), "External progress change did not create a conflict");
        require(book.writeNative("position", {}).status() == NativeSaveResult::Status::Conflict
                        && calls.writes == 0,
                "Conflict was overwritten without a choice");
        require(book.nativeSaveResult().status() == NativeSaveResult::Status::Conflict,
                "Native conflict lost its result");
        book.acknowledge(book.candidate(), false);
        require(book.session()->turn(1), "Cannot turn before saving native progress");
        waitUntil([&] { return !book.session()->busy(); });
        require(book.writeNative("position", {}).saved() && calls.writes == 1
                        && calls.location == "position",
                "Acknowledged progress was not written");
        require(calls.observed == 1 && calls.writtenActivity.page == book.session()->bookPage()
                        && calls.writtenActivity.position
                                == book.session()->state().value("position").toString(),
                "Native estimate used the preceding observed page when saving a completed turn");
        QJsonObject snapshot;
        require(book.checkpoint(&snapshot), "Platform checkpoint failed");
        require(snapshot.value("nickel_progress").toObject() == calls.current.json()
                        && snapshot.value("native_writeback") == QStringLiteral("verified"),
                "Verified native baseline changed");
        calls.current.location = "chapter.xhtml#remote:0";
        const int beforeEqualTimeSave = calls.writes;
        require(book.writeNative("position", {}).status() == NativeSaveResult::Status::Conflict
                        && book.nativeSaveResult().status() == NativeSaveResult::Status::Conflict
                        && calls.writes == beforeEqualTimeSave,
                "Equal-time native change became an unrecoverable save failure");
        book.acknowledge(book.candidate(), false);
        require(book.writeNative("position", {}).saved()
                        && book.nativeSaveResult().status() == NativeSaveResult::Status::Saved
                        && calls.writes == beforeEqualTimeSave + 1,
                "Keeping the local position did not recover equal-time writeback");
        require(book.checkpoint(&snapshot)
                        && snapshot.value("native_writeback_error").toString().isEmpty(),
                "Recovered writeback retained an error");
        calls.current.location = "chapter.xhtml#older:4";
        --calls.current.modified;
        const int beforeOlderSave = calls.writes;
        require(calls.current.modified > 0
                        && book.writeNative("position", {}).status()
                                == NativeSaveResult::Status::Conflict
                        && book.nativeSaveResult().status() == NativeSaveResult::Status::Conflict
                        && calls.writes == beforeOlderSave,
                "Older authoritative native position became an unrecoverable save failure");
        book.acknowledge(book.candidate(), false);
        require(book.writeNative("position", {}).saved()
                        && book.nativeSaveResult().status() == NativeSaveResult::Status::Saved
                        && calls.writes == beforeOlderSave + 1,
                "Keeping local progress did not recover an older authoritative position");
        calls.current.location.clear();
        calls.current.status = 0;
        calls.current.modified = 0;
        const int beforeUnreadSave = calls.writes;
        require(book.writeNative("position", {}).status() == NativeSaveResult::Status::Conflict
                        && book.nativeSaveResult().status() == NativeSaveResult::Status::Conflict
                        && calls.writes == beforeUnreadSave,
                "Unread native reset became an unrecoverable save failure");
        book.acknowledge(book.candidate(), false);
        require(book.writeNative("position", {}).saved()
                        && book.nativeSaveResult().status() == NativeSaveResult::Status::Saved
                        && calls.writes == beforeUnreadSave + 1,
                "Keeping local progress did not recover an unread reset");
        // A same-time KEPUB offset round trip must preserve the exact local
        // anchor and allow the next native save without a conflict choice.
        const auto localPosition = book.session()->state().value("position").toString();
        const QString precise = "chapter.xhtml#kobo.50.2:105";
        for (const auto &normalized : { QStringLiteral("chapter.xhtml#kobo.50.2:0"),
                                        QStringLiteral("chapter.xhtml#kobo.50.2") }) {
            require(book.writeNative(precise, {}).saved(),
                    "Cannot establish a precise native baseline");
            calls.current.location = normalized;
            book.observeProgress();
            require(!book.pendingProgress()
                            && book.session()->state().value("position").toString()
                                    == localPosition,
                    "Dropped native offset moved local progress or opened a choice");
            const int beforeRoundTripSave = calls.writes;
            require(book.writeNative(precise, {}).saved()
                            && book.nativeSaveResult().status() == NativeSaveResult::Status::Saved
                            && calls.writes == beforeRoundTripSave + 1 && calls.location == precise
                            && book.session()->state().value("position").toString()
                                    == localPosition,
                    "Normalized native baseline blocked or changed the precise local save");
        }
        const auto committed = calls.current;
        calls.failWrite = true;
        require(book.writeNative("position-two", {}).status()
                        == NativeSaveResult::Status::Unverified,
                "Ordinary platform failure blocked local persistence");
        require(book.checkpoint(&snapshot), "Failed-write local checkpoint failed");
        require(snapshot.value("nickel_progress").toObject() == committed.json(),
                "Failed native write changed the confirmed baseline");
        require(snapshot.value("native_writeback") == QStringLiteral("failed"),
                "Failed native write lost its result");
        require(snapshot.value("native_writeback_error")
                        == QStringLiteral("synthetic write failure"),
                "Failed native write lost its error");
        require(book.nativeSaveResult().failed(), "Failed native save allowed clean close");
        for (const auto &failure : { NativeSaveResult::busyBeforeWrite("arbitrary busy wording"),
                                     NativeSaveResult::unavailable("unsupported firmware"),
                                     NativeSaveResult::deferred("host transition"),
                                     NativeSaveResult::rejected("invalid mapping"),
                                     NativeSaveResult::unverified("unconfirmed persistence") }) {
            calls.failure = failure;
            const auto result = book.writeNative("position-two", {});
            require(result.status() == failure.status() && result.message() == failure.message()
                            && result.failed() && !result.baseline().valid,
                    "ReadingBook lost the native failure outcome");
            require(book.checkpointState().value("nickel_progress").toObject() == committed.json(),
                    "An unverified write replaced the acknowledged native baseline");
        }
        calls.failWrite = false;
        const int writes = calls.writes;
        const auto bookmark = calls.current.location;
        const auto modified = calls.current.modified;
        const auto mappingError = strings::get("error.invalid_source_element_offset");
        require(book.writeNative({}, mappingError).status()
                                == NativeSaveResult::Status::ActivityOnly
                        && calls.writes == writes + 1 && calls.location.isEmpty()
                        && calls.current.location == bookmark && calls.current.modified > modified,
                "Unmapped store position did not save activity while preserving the bookmark");
        const auto failure = book.checkpointState().value("native_writeback_failure").toObject();
        require(failure.value("mapping_error_code") == "error.invalid_source_element_offset"
                        && !failure.value("utc").toString().isEmpty()
                        && !failure.contains("position"),
                "Mapping failure lost its safe diagnostic code or retained a position");
        require(book.writeNative("position-after-mapping-failure", {}).saved(),
                "Mapped save did not recover after an activity-only save");
        require(book.checkpoint(&snapshot)
                        && snapshot.value("native_writeback_error").toString().isEmpty()
                        && snapshot.value("native_writeback_failure").toObject() == failure
                        && storage::readBookState(paths, "store-id")
                                        .object.value("native_writeback_failure")
                                        .toObject()
                                == failure,
                "Successful save erased the retained native failure");
        calls.failWrite = true;
        calls.failure = NativeSaveResult::unverified("synthetic write failure");
        require(book.writeNative("position-two", {}).status()
                        == NativeSaveResult::Status::Unverified,
                "Cannot prepare a changed checkpoint for the storage failure");
        const auto changeSql = [&](const QString &sql) {
            return storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
                QSqlQuery query(db);
                return query.exec(sql);
            });
        };
        require(changeSql(
                        "CREATE TRIGGER fail_checkpoint BEFORE UPDATE ON book_state BEGIN SELECT RAISE(ABORT,'test'); END"),
                "Cannot obstruct checkpoint transaction");
        require(!book.checkpoint(&snapshot),
                "Checkpoint reported success when storage refused the write");
        require(changeSql("DROP TRIGGER fail_checkpoint") && book.checkpoint(&snapshot),
                "Failed checkpoint was cached instead of retried");
        require(storage::readBookState(paths, "store-id").object == persistedBook(snapshot),
                "Retried checkpoint lost the current state");
        {
            QTemporaryDir logs;
            require(logs.isValid(), "Cannot create close checkpoint diagnostics");
            initializeDiagnostics(logs.path());
            setDiagnosticsSync(false);
            std::atomic<int> checkpoints{ 0 };
            setDiagnosticObserver([&](const QJsonObject &event) {
                if (event.value("event") == QStringLiteral("profile-checkpoint"))
                    ++checkpoints;
            });
            const auto closeCheckpoint = [&] {
                bool done = false, saved = false;
                book.checkpointForClose([&](bool result) {
                    saved = result;
                    done = true;
                });
                waitUntil([&] { return done; });
                return saved;
            };
            // The reader stops timing before its close checkpoint.
            book.stopReading();
            // The unchanged-record case needs a stable page estimate on disk.
            book.session()->requestPagination();
            waitUntil([&] {
                return !book.session()->paginationPending() && !book.session()->busy();
            });
            require(book.checkpoint(&snapshot), "Cannot save the settled book before close");
            require(closeCheckpoint() && checkpoints == 0,
                    "Already durable close checkpoint folded WAL again");
            const auto routineRecord = [&](int value) {
                bool saved = false;
                storage::runOnWriterThread([&] {
                    storage::RoutineWrites routine;
                    saved = storage::writeRecord(paths.directory, "close-sync-check", {},
                                                 { { "value", value } });
                });
                require(saved && storage::profileHasUnsyncedWrites(),
                        "Routine close fixture was already synced");
            };
            routineRecord(1);
            require(closeCheckpoint() && checkpoints == 1 && !storage::profileHasUnsyncedWrites(),
                    "Unchanged close record did not sync earlier routine writes");
            routineRecord(2);
            calls.failWrite = false;
            require(book.writeNative("position-after-routine", {}).saved(),
                    "Cannot update close baseline");
            require(closeCheckpoint() && checkpoints == 1 && !storage::profileHasUnsyncedWrites(),
                    "Synced close record redundantly checkpointed earlier routine writes");
            const auto finalState = storage::readBookState(paths, "store-id").object;
            require(finalState.value("nickel_progress").toObject() == calls.current.json(),
                    "Close checkpoint lost the verified native baseline");
            require(book.writeNative("position-before-failed-close", {}).saved(),
                    "Cannot update failed close baseline");
            require(changeSql(
                            "CREATE TRIGGER fail_close_checkpoint BEFORE UPDATE ON book_state BEGIN SELECT RAISE(ABORT,'test'); END"),
                    "Cannot obstruct asynchronous close checkpoint");
            require(!closeCheckpoint(),
                    "Failed close record was accepted because the profile was synced");
            require(changeSql("DROP TRIGGER fail_close_checkpoint") && closeCheckpoint(),
                    "Failed asynchronous close checkpoint did not recover");
            setDiagnosticObserver({});
            setDiagnosticsSync(true);
            storage::closeProfile();
            require(storage::readRecord(paths.directory, "close-sync-check", {})
                                            .object.value("value")
                                    == 2
                            && storage::readBookState(paths, "store-id")
                                            .object.value("nickel_progress")
                                            .toObject()
                                    == calls.current.json(),
                    "Reopened profile lost routine writes or the final close baseline");
        }
        book.releaseNative();
        require(book.usesNativeCloudSync(),
                "Releasing native services preserves the sync provider");
        require(calls.destroyed == 1 && !book.canWriteNative(),
                "Release retained platform services");
        book.pollProgress();
        book.observeProgress();
        book.observeReading();
        require(calls.destroyed == 1 && !book.offerFinish(),
                "Released book accessed its bridge again");
    }
    {
        const auto retained = storage::readBookState(paths, "store-id")
                                      .object.value("native_writeback_failure")
                                      .toObject();
        require(!retained.isEmpty(), "Native failure was not retained on disk");
        Calls calls;
        auto session = open();
        const auto hash = session->sourceHash();
        ReadingBook restored(std::move(session), paths.bookState("store-id"), paths, "store-id",
                             hash, std::make_unique<Bridge>(calls), calls.current, calls.current);
        require(restored.checkpointState().value("native_writeback_failure").toObject() == retained,
                "Reopening erased the last native failure");
        QTemporaryDir logs;
        require(logs.isValid(), "Cannot create native failure diagnostics");
        initializeDiagnostics(logs.path());
        QJsonObject event;
        setDiagnosticObserver([&](const QJsonObject &entry) {
            if (entry.value("event") == "native-save")
                event = entry;
        });
        const auto mappingError = strings::get("error.invalid_source_element_offset");
        require(restored.writeNative({}, mappingError).status()
                        == NativeSaveResult::Status::ActivityOnly,
                "Cannot record an activity-only diagnostic");
        require(event.value("mapping_error_code") == "error.invalid_source_element_offset"
                        && event.value("error_code").toString().isEmpty()
                        && event.value("mapping_failed").toBool(),
                "Activity-only save omitted the mapping error code");
        calls.failWrite = true;
        calls.failure = NativeSaveResult::unverified("private/path/to/book.epub");
        require(restored.writeNative("mapped-position", {}).failed(),
                "Cannot record a native storage failure");
        require(event.value("error_code") == "unknown"
                        && !QJsonDocument(event).toJson().contains("private/path"),
                "Native failure diagnostics exposed arbitrary error text");
        calls.failure = NativeSaveResult::rejected();
        require(restored.writeNative("mapped-position", {}).failed()
                        && event.value("failed").toBool() && event.value("error_code") == "unknown"
                        && restored.checkpointState()
                                   .value("native_writeback_failure")
                                   .toObject()
                                   .value("failed")
                                   .toBool(),
                "A native failure without a message disappeared from diagnostics");
        setDiagnosticObserver({});
        require(flushDiagnostics(), "Cannot flush native failure diagnostics");
        restored.releaseNative(false);
    }
    // A display title can exceed the saved-record budget without changing the
    // reading position or any persistent preference.
    {
        const QByteArray title(int(storage::maxJsonBytes) + 1, 'T');
        const QMap<QString, QByteArray> files{
            { "mimetype", "application/epub+zip" },
            { "META-INF/container.xml",
              "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' "
              "version='1.0'><rootfiles><rootfile full-path='book.opf' "
              "media-type='application/oebps-package+xml'/></rootfiles></container>" },
            { "book.opf",
              "<package xmlns='http://www.idpf.org/2007/opf' version='2.0' "
              "unique-identifier='id'><metadata xmlns:dc='http://purl.org/dc/elements/1.1/'>"
              "<dc:identifier id='id'>long-title</dc:identifier><dc:title>Long title</dc:title>"
              "<dc:language>en</dc:language></metadata><manifest><item id='text' "
              "href='text.xhtml' media-type='application/xhtml+xml'/><item id='toc' "
              "href='toc.ncx' media-type='application/x-dtbncx+xml'/></manifest>"
              "<spine toc='toc'><itemref idref='text'/></spine></package>" },
            { "text.xhtml",
              "<html xmlns='http://www.w3.org/1999/xhtml'><head><title>Text</title></head><body>"
              "<p>A chapter whose contents entry is longer than a saved record may be.</p>"
              "</body></html>" },
            { "toc.ncx",
              "<ncx xmlns='http://www.daisy.org/z3986/2005/ncx/' version='2005-1'><head/>"
              "<docTitle><text>Long title</text></docTitle><navMap><navPoint id='n1' "
              "playOrder='1'><navLabel><text>"
                      + title
                      + "</text></navLabel><content src='text.xhtml'/></navPoint>"
                        "</navMap></ncx>" }
        };
        QTemporaryDir books;
        require(books.isValid(), "Cannot create a directory for the long-title book");
        const auto bookPath = books.path() + "/long-title.epub";
        require(test::writeBook(books.path(), "long-title.epub", files),
                "Cannot write the long-title book");
        native::ResourceServer bookServer;
        require(bookServer.open(bookPath,
                                [bookPath] { return native::openPlainArchive(bookPath); }),
                "Cannot open the long-title book");
        auto session =
                std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
        auto lease = std::make_shared<SourceLease>();
        const QString identity = QStringLiteral("long-title");
        bool ready = false;
        session->open({ identity,
                        bookPath,
                        QSize(758, 900),
                        {},
                        {},
                        lease,
                        nativeResourceFactory(bookPath, bookServer.port(), lease) },
                      [&](const OpeningResult &result) {
                          require(result.ready(), qPrintable(openingMessage(result)));
                          ready = true;
                      });
        waitUntil([&] { return ready; });
        waitUntil([&] { return !session->busy(); });
        require(session->chapterTitle() == QString::fromLatin1(title),
                "The long contents entry did not become the chapter title");
        const auto hash = session->sourceHash();
        ReadingBook book(std::move(session), paths.bookState(identity), paths, identity, hash,
                         nullptr, {}, {});
        QJsonObject snapshot;
        require(book.checkpoint(&snapshot), "Cannot checkpoint with an oversized chapter title");
        require(snapshot.value("chapter_title") == QString::fromLatin1(title),
                "Inspection snapshot lost the title");
        waitUntil([&] { return !book.savesPending(); });
        const auto saved = storage::readBookState(paths, identity).object;
        require(!saved.contains("chapter_title")
                        && saved.value("position") == snapshot.value("position"),
                "An oversized display title reached the saved checkpoint");
    }
    bool drained = false;
    ReaderSession::drain([&] { drained = true; });
    waitUntil([&] { return drained; });
    bool disconnected = false;
    releaseResourceConnections([&] { disconnected = true; });
    waitUntil([&] { return disconnected; });
    std::puts(
            "PASS: local reading state and optional platform activity, conflict, writeback and release");
    // ReaderSession stops its worker on application shutdown. Nested waits
    // above do not emit aboutToQuit; leave through the application event loop.
    qt::later(0, &app, [&] { app.quit(); });
    return app.exec();
}
