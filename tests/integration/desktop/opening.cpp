#include "suite.h"

#include "fixture.h"
#include "library/cover_thumbnails.h"
#include "library/transfer_server.h"
#include "publication/local_resources.h"
#include "publication/whole_book_memory.h"
#include "reading/reader_session.h"
#include "storage/record_writer.h"
#include "support/strings.h"
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressBar>
#include <QTextStream>

using namespace desktop_tests;

// Home publishes repeatedly without consuming the final close or replacing the reader.
void DesktopTests::liveBackgroundCheckpoints()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    bool hidden = false;
    int publications = 0;
    storage::RecordWriter writer(storage::RecordWriter::Delivery::All);
    const auto services = [&] {
        auto result = desktop::readerHostServices();
        result.lifecycle.suspended = [&] { return hidden; };
        result.lifecycle.publishProgress = [&](int page, int pages, bool, const QString &,
                                               ReaderLifecycle::Acknowledge acknowledge) {
            QVERIFY(page >= 0 && pages > page);
            QVERIFY(acknowledge);
            const ReadingProgress row{ "profile/book", QString::number(page), ++publications, 1,
                                       true };
            writer.post(
                    [acknowledge, row] {
                        acknowledge(row);
                        return true;
                    },
                    [](bool) {});
        };
        return result;
    };
    ReaderLifecycleController controller(paths, engineFontInputs(*assets, {}, {}),
                                         placeholderFontFamily(*assets, *copies), services,
                                         [](Qt::ScreenOrientation) { });
    const auto drain = qScopeGuard([&] {
        if (!controller.idle()) {
            controller.closeForShutdown();
            if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
                QTest::qFail("Reader did not drain", __FILE__, __LINE__);
        }
    });
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    const PositionCodec codec{ [](const Engine &, const QString &value, QString *) {
                                  return value == "unmapped" ? QString{} : value;
                              },
                               [](const Engine &, QString *) { return QString{}; },
                               [](const QString &) { return QString{}; } };
    controller.setHostProgress(codec, { "profile/book", {}, 0, 1, true });
    controller.open(book, QSize(600, 800));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    auto *reader = controller.window();
    const auto baseline = [&] {
        return ReadingProgress::fromJson(
                controller.savedState(book).value("nickel_progress").toObject());
    };
    for (int cycle = 1; cycle <= 3; ++cycle) {
        hidden = cycle == 2;
        bool saved = false;
        reader->checkpointForBackground([&](bool ok) { saved = ok; });
        QTRY_VERIFY(saved);
        QTRY_COMPARE(baseline().modified, cycle);
        hidden = false;
        QCoreApplication::processEvents();
        reader->checkpoint();
        QCOMPARE(baseline().modified, cycle);
        QCOMPARE(controller.window(), reader);
        QVERIFY(controller.reading());
    }
    const auto position = [&] {
        return reader->automation().inspect().value("position").toString();
    };
    const auto first = position();
    QVERIFY(!first.isEmpty());
    reader->pageButton(1);
    QTRY_VERIFY(reader->readyForPresentation() && position() != first);
    const auto second = position();
    int result = 0;
    const auto resume = [&](const QString &target, int timestamp) {
        result = 0;
        reader->resumeHostProgress(
                { "profile/book", target, timestamp, 1, true }, [] { return true; },
                [&](bool exact) { result = exact ? 1 : -1; });
    };
    resume(first, 1);
    QTRY_COMPARE(result, 1);
    QCOMPARE(position(), first);
    QTRY_COMPARE(baseline().location, first);
    resume(second, 5);
    QTRY_COMPARE(result, 1);
    QCOMPARE(position(), second);
    QTRY_COMPARE(baseline().location, second);
    resume("unmapped", 6);
    QTRY_COMPARE(result, -1);
    QCOMPARE(position(), second);
    QCOMPARE(baseline().location, second);

    // Android Back can cancel an Open With switch during the first save.
    reader->close();
    QVERIFY(reader->exitPending());
    reader->cancelSwitchExit();
    QTRY_VERIFY(!reader->exitPending() && !reader->pendingStorageSave());
    QVERIFY(controller.reading() && controller.window() == reader && reader->isEnabled());
    QCOMPARE(position(), second);
    QCOMPARE(opened.count(), 1);
    reader->close();
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QCOMPARE(publications, 4);
    QTRY_COMPARE(baseline().modified, 4);
}

// Checks that a second controller in the same process does not recover the first one's active reading session.
void DesktopTests::sameProcessReadersDoNotRecoverEachOther()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    const auto services = [] {
        auto result = desktop::readerHostServices();
        result.lifecycle.suspended = [] { return false; };
        return result;
    };
    ReaderLifecycleController first(paths, engineFontInputs(*assets, {}, {}),
                                    placeholderFontFamily(*assets, *copies), services,
                                    [](Qt::ScreenOrientation) { });
    ReaderLifecycleController second(paths, engineFontInputs(*assets, {}, {}),
                                     placeholderFontFamily(*assets, *copies), services,
                                     [](Qt::ScreenOrientation) { });
    const auto drain = qScopeGuard([&] {
        second.close();
        first.close();
        if (!QTest::qWaitFor([&] { return first.idle() && second.idle(); }, 10000))
            QTest::qFail("Readers did not drain", __FILE__, __LINE__);
    });
    connect(&first, &ReaderLifecycleController::opened, &first, [&] { first.window()->show(); });
    connect(&second, &ReaderLifecycleController::opened, &second, [&] { second.window()->show(); });
    QSignalSpy firstOpened(&first, &ReaderLifecycleController::opened);
    QSignalSpy secondOpened(&second, &ReaderLifecycleController::opened);
    first.open(book, QSize(600, 800), "first-window");
    QTRY_COMPARE_WITH_TIMEOUT(firstOpened.count(), 1, 10000);
    QTRY_VERIFY(first.window()->readyForPresentation());
    // Put an active interval on disk before testing recovery ownership.
    first.window()->checkpoint();
    second.open(book, QSize(600, 800), "second-window");
    QTRY_COMPARE_WITH_TIMEOUT(secondOpened.count(), 1, 10000);
    QTRY_VERIFY(second.window()->readyForPresentation());
    int live = 0;
    QVERIFY(storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        if (!query.exec(
                    "SELECT COUNT(*) FROM reading_sessions WHERE source_key='first-window' AND status='active'")
            || !query.next())
            return false;
        live = query.value(0).toInt();
        return true;
    }));
    QCOMPARE(live, 1);
}

// A file is inspected once, off the main thread, and a failed opening gives its reason.
void DesktopTests::readerInspection()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.filePath("profile") };
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] { return desktop::readerHostServices(); }, [](Qt::ScreenOrientation) {});
    std::atomic_int inspections{ 0 }, onGui{ 0 };
    initializeDiagnostics(directory.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event").toString() == "publication-inspect") {
            ++inspections;
            if (QThread::currentThread() == qApp->thread())
                ++onGui;
        }
    });
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Reader did not drain", __FILE__, __LINE__);
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    QSignalSpy failed(&controller, &ReaderLifecycleController::failed);
    const auto path = directory.filePath("broken.epub");
    const auto id = QUrl::fromLocalFile(path).toString();
    const auto state = paths.bookState(id);
    QVERIFY(QDir().mkpath(QFileInfo(state).absolutePath()));
    QFile corrupt(state);
    QVERIFY(corrupt.open(QIODevice::WriteOnly));
    QCOMPARE(corrupt.write("{"), 1);
    corrupt.close();
    const QSize size(600, 800);
    controller.open(directory.filePath("unknown.xyz"), size);
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.takeFirst().first().toString(),
             QStringLiteral("Kobalt can't open this file format."));
    QCOMPARE(inspections.load(), 0);
    const QStringList reasons{
        QStringLiteral("The book is no longer available."),
        QStringLiteral("The file may be damaged or incomplete."),
        QStringLiteral("This book is protected"),
        // Adobe's protection
        QStringLiteral("This book is protected"),
        // Encrypted content without a rights file
        QStringLiteral("This publication needs unsupported font or resource handling"),
    };
    const int attempts = int(reasons.size());
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (attempt == 1) {
            QFile malformed(path);
            QVERIFY(malformed.open(QIODevice::WriteOnly));
            QCOMPARE(malformed.write("invalid"), 7);
        } else if (attempt == 2) {
            QVERIFY(QFile::remove(path));
            auto files = test::lookupBook();
            files["META-INF/license.lcpl"] = "{}";
            QVERIFY(writeBook(directory.path(), "broken.epub", files));
        } else if (attempt > 2) {
            QVERIFY(QFile::remove(path));
            auto files = test::lookupBook();
            files["META-INF/encryption.xml"] =
                    "<encryption xmlns='urn:oasis:names:tc:opendocument:xmlns:container' "
                    "xmlns:enc='http://www.w3.org/2001/04/xmlenc#'><enc:EncryptedData>"
                    "<enc:EncryptionMethod "
                    "Algorithm='http://www.w3.org/2001/04/xmlenc#aes128-cbc'/>"
                    "<enc:CipherData><enc:CipherReference URI='one.xhtml'/></enc:CipherData>"
                    "</enc:EncryptedData></encryption>";
            if (attempt == 3)
                files["META-INF/rights.xml"] = "<rights/>";
            QVERIFY(writeBook(directory.path(), "broken.epub", files));
        }
        controller.open(path, size);
        QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.takeFirst().first().toString(), reasons.at(attempt));
        QCOMPARE(inspections.load(), attempt);
        QVERIFY(corrupt.open(QIODevice::ReadOnly));
        QCOMPARE(corrupt.readAll(), QByteArray("{"));
        corrupt.close();
    }
    QVERIFY(QFile::remove(state));
    QVERIFY(QDir().mkpath(directory.filePath("state")));
    QFile legacy(directory.filePath("state/broken.json"));
    QVERIFY(legacy.open(QIODevice::WriteOnly));
    QVERIFY(legacy.write(QJsonDocument(QJsonObject{ { "book", id } }).toJson()) > 0);
    legacy.close();
    controller.open(path, size);
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QCOMPARE(failed.count(), 1);
    QCOMPARE(inspections.load(), attempts);
    QVERIFY(legacy.exists() && !QFileInfo::exists(state));
    QCOMPARE(storage::readBookState(paths, id).status, storage::ReadStatus::Missing);

    // The archive is intact, but the engine cannot load its package.
    failed.clear();
    auto unloadable = test::lookupBook();
    unloadable["book.opf"] = "<package xmlns='http://www.idpf.org/2007/opf' version='2.0'/>";
    QVERIFY(writeBook(directory.path(), "unloadable.epub", unloadable));
    controller.open(directory.filePath("unloadable.epub"), size);
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.takeFirst().first().toString(),
             QStringLiteral("The file may be damaged or incomplete."));
    QCOMPARE(inspections.load(), attempts + 1);

    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    controller.open(book, size);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QCOMPARE(inspections.load(), attempts + 2);
    QTRY_VERIFY(controller.window()->canReload());
    QVERIFY(controller.reload(size));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QCOMPARE(inspections.load(), attempts + 3);
    QCOMPARE(onGui.load(), 0);
    failed.clear();
    for (const QString &suffix : { QString(".Md"), QString(".markdown"), QString(".txt"),
                                   QString(".fb2"), QString(".FB2.Zip") }) {
        const bool shortNote = suffix == ".markdown";
        const bool fiction = suffix.startsWith(".fb2", Qt::CaseInsensitive);
        const auto expectedTitle = suffix == ".fb2" ? QString("Книга") : QString("Morning");
        controller.close();
        QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
        opened.clear();
        QFile note(directory.filePath("c0ffee" + suffix));
        QByteArray text = shortNote
                ? QByteArray("# Hi\n\nA note.")
                : "# Hello\n\n" + QByteArray("One **short** paragraph.\n\n").repeated(100);
        if (fiction) {
            const QByteArray title = suffix == ".fb2" ? "<book-title>Книга</book-title>" : "";
            text = "<FictionBook><description><title-info>" + title
                    + "</title-info></description><body><section>"
                    + QByteArray("<p>Їжак і ґанок. В лесу растёт ёлка.</p>").repeated(16000)
                    + "</section></body></FictionBook>";
        }
        const auto restoreMemory = qScopeGuard([] { setMemorySampleProvider({}); });
        if (suffix == ".FB2.Zip") {
            QFile member(directory.filePath("book.fb2"));
            QVERIFY(member.open(QIODevice::WriteOnly));
            QCOMPARE(member.write(text), text.size());
            member.close();
            QVERIFY(test::runZip(directory.path(), { "-q", note.fileName(), "book.fb2" }));
        } else {
            QVERIFY(note.open(QIODevice::WriteOnly));
            QCOMPARE(note.write(text), text.size());
            note.close();
        }
        // A temporary memory limit must not label a valid document damaged
        // or replace the last book. Retry the same file at normal capacity.
        if (!shortNote) {
            const auto previous = controller.lastBook();
            const auto restore = qScopeGuard([] { setMemorySampleProvider({}); });
            setMemorySampleProvider([] { return MemorySample{ 500000, 100007 }; });
            QCOMPARE(documentByteBudget(), 1024);
            QVERIFY(text.size() > documentByteBudget());
            controller.open(note.fileName(), size);
            QTRY_COMPARE(failed.count(), 1);
            QTRY_VERIFY(controller.idle());
            QVERIFY(opened.isEmpty());
            QCOMPARE(controller.lastBook(), previous);
            QCOMPARE(failed.takeFirst().first().toString(),
                     strings::get("error.publication_exceeds_the_memory_limit"));
        }
        if (suffix == ".txt") {
            // Inspection succeeds, but less memory is available when layout starts.
            controller.setOpeningResources([](OpenRequest &) {
                setMemorySampleProvider([] { return MemorySample{ 500000, 100007 }; });
            });
            controller.open(note.fileName(), size);
            QTRY_COMPARE(failed.count(), 1);
            QTRY_VERIFY(controller.idle());
            QVERIFY(opened.isEmpty());
            QCOMPARE(failed.takeFirst().first().toString(),
                     strings::get("error.publication_exceeds_the_memory_limit"));
            setMemorySampleProvider({});
        }
        // Android stores imports and folder copies under hashed names.
        controller.setOpeningResources(
                [suffix](OpenRequest &request) { request.syncFilename = "Morning" + suffix; });
        if (fiction)
            setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
        controller.open(note.fileName(), size);
        QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 1 || !failed.isEmpty(), 5000);
        if (!failed.isEmpty())
            QFAIL(qPrintable(failed.first().first().toString()));
        QTRY_VERIFY(controller.window()->canReload());
        QTRY_COMPARE(controller.lastBook().value("path").toString(), note.fileName());
        QCOMPARE(controller.lastBook().value("title").toString(), expectedTitle);
        setMemorySampleProvider({});
        QVERIFY(controller.reload(size));
        if (shortNote) {
            // A one-page note is on its last page. Answer the usual finish
            // question during the close and let the requested reload continue.
            QPushButton *choice = nullptr;
            QTRY_VERIFY(controller.window()
                        && (choice = controller.window()->findChild<QPushButton *>("stillReading"))
                        && choice->isVisible() && choice->isEnabled());
            choice->click();
        }
        QTRY_VERIFY_WITH_TIMEOUT(opened.count() == 2 || !failed.isEmpty(), 5000);
        if (!failed.isEmpty())
            QFAIL(qPrintable(failed.first().first().toString()));
        QTRY_VERIFY(controller.window()->canReload());
        QVERIFY(!controller.window()->findChild<QWidget *>("finishBook"));
        QCOMPARE(controller.lastBook().value("title").toString(), expectedTitle);
        QCOMPARE(inspections.load(), attempts + 3); // No EPUB inspection on either opening.
    }
}

// A failed direct open leaves the Library visible when the desktop window is destroyed.
void DesktopTests::destroyAfterFailedOpen()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    desktop::Window window(storage::Paths{ directory.filePath("profile") }, fixtureFonts(),
                           fixturePlaceholder());
    QSignalSpy failure(&window, &desktop::Window::bookFailed);
    window.resize(850, 1150);
    window.show();
    window.openBook(directory.filePath("unknown.xyz"));
    QTRY_COMPARE_WITH_TIMEOUT(failure.count(), 1, 10000);
    QCOMPARE(failure.first().first().toString(),
             QStringLiteral("Kobalt can't open this file format."));
    QTRY_VERIFY(window.idle());
}

// Returning to the shelf releases the document. Prepared fonts and saved progress survive.
void DesktopTests::readerReleasesClosedBook()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto copy = directory.filePath("copy.epub");
    QVERIFY(QFile::copy(book, copy));
    storage::Paths paths{ directory.filePath("profile") };
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] { return desktop::readerHostServices(); }, [](Qt::ScreenOrientation) {});
    controller.setDocumentCacheDirectory(paths.documentCache());
    std::atomic_int inspections{ 0 }, hits{ 0 }, prepared{ 0 };
    initializeDiagnostics(directory.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (name == "publication-inspect")
            ++inspections;
        if (name == "reader-fonts-prepared")
            ++prepared;
        if (name == "opening-phases" && event.value("retained_book_hit").toBool())
            ++hits;
    });
    const auto drain = qScopeGuard([&] {
        controller.closeForShutdown();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Reader did not drain", __FILE__, __LINE__);
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    const QSize size(600, 800);
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    const auto open = [&](const QString &path) {
        const int checked = inspections.load(), before = hits.load();
        controller.open(path, size);
        return QTest::qWaitFor(
                       [&] {
                           return controller.reading()
                                   && controller.window()->readyForPresentation();
                       },
                       10000)
                && inspections == checked + 1 && hits == before;
    };
    const auto leave = [&] {
        controller.window()->close();
        return QTest::qWaitFor([&] { return controller.idle(); }, 10000);
    };
    controller.prepareReaderControls(size);
    controller.prepareReaderControls(size);
    QVERIFY(open(copy));
    QCOMPARE(prepared.load(), 1);
    const auto position = [&] {
        return controller.window()->automation().inspect().value("position");
    };
    const auto start = position();
    controller.window()->pageButton(1);
    QTRY_VERIFY(controller.window()->readyForPresentation() && position() != start);
    const auto next = position();
    QVERIFY(leave());

    // USB can also take storage while the reader is showing a saved passage.
    std::weak_ptr<SourceLease> access;
    controller.setOpeningResources([&](OpenRequest &request) { access = request.lease; });
    QVERIFY(open(copy));
    QCOMPARE(position(), next);
    QVERIFY(!access.expired());
    QSignalSpy handoff(&controller, &ReaderLifecycleController::closed);
    controller.requestClose(ReaderLifecycleController::CloseReason::Usb);
    QTRY_COMPARE_WITH_TIMEOUT(handoff.count(), 1, 10000);
    QVERIFY(controller.idle() && access.expired());
    controller.prepareReaderControls(size);
    QVERIFY(open(copy));
    QVERIFY(!access.expired());
    controller.setOpeningResources({});
    QCOMPARE(position(), next);
    QVERIFY(leave());

    // Another book with the same pages must not inherit the previous position.
    const auto other = directory.filePath("other.epub");
    QVERIFY(copyAsOtherBook(book, other));
    QVERIFY(open(other));
    QCOMPARE(position(), start);
    QVERIFY(leave());
    QVERIFY(open(copy));
    QCOMPARE(position(), next);
    QVERIFY(leave());
    QVERIFY(controller.resetBook(copy));
    QVERIFY(open(copy));
    QCOMPARE(position(), start);
    QVERIFY(leave());
    controller.prepareReaderControls(size);
    QSignalSpy closed(&controller, &ReaderLifecycleController::closed);
    controller.requestClose(ReaderLifecycleController::CloseReason::Usb);
    QTRY_COMPARE(closed.count(), 1);
    QVERIFY(controller.idle());
    QVERIFY(open(copy));
    QVERIFY(leave());

    controller.setDocumentCacheDirectory({});
    QVERIFY(open(copy));
    QVERIFY(leave());
    QVERIFY(open(copy));
    QVERIFY(leave());

    // Replace a book at its original path while its reader has released storage for USB.
    controller.setDocumentCacheDirectory(paths.documentCache());
    controller.setOpeningResources([&](OpenRequest &request) { access = request.lease; });
    QVERIFY(open(copy));
    QVERIFY(!access.expired());
    controller.setOpeningResources({});
    controller.window()->automation().scriptedPageButton(1);
    QTRY_VERIFY(controller.window()->readyForPresentation() && position() != start);
    const auto oldPosition = position();
    const auto identity = QUrl::fromLocalFile(copy).toString();
    const auto oldFingerprint =
            controller.window()->automation().inspect().value("fingerprint").toString();
    QVERIFY(!oldFingerprint.isEmpty());
    QSignalSpy replacementHandoff(&controller, &ReaderLifecycleController::closed);
    controller.requestClose(ReaderLifecycleController::CloseReason::Usb);
    QTRY_COMPARE_WITH_TIMEOUT(replacementHandoff.count(), 1, 10000);
    QVERIFY(controller.idle() && access.expired());
    QCOMPARE(storage::readBookState(paths, identity).object.value("position"), oldPosition);

    {
        storage::closeProfile(true);
        const auto reopenStorage = qScopeGuard([] { storage::reopenProfile(); });
        QVERIFY(QFile::remove(copy));
        auto replacement = test::lookupBook();
        replacement["one.xhtml"].replace("Hello, world!", "Remountmarker");
        QVERIFY(writeBook(directory.path(), "copy.epub", replacement));
    }
    QVERIFY(open(copy));
    const auto reopened = controller.window()->automation().inspect();
    const auto fingerprint = reopened.value("fingerprint").toString();
    QVERIFY(!fingerprint.isEmpty() && fingerprint != oldFingerprint);
    QVERIFY(position() != oldPosition);
    QCOMPARE(reopened.value("page").toInt(-1), 0);
    const auto marker = std::make_shared<std::optional<QPoint>>();
    controller.window()->automation().locateText("Remountmarker",
                                                 [marker](QPoint point) { *marker = point; });
    QTRY_VERIFY(marker->has_value());
    QVERIFY(marker->value().x() >= 0);
    QVERIFY(leave());
    QCOMPARE(storage::readBookState(paths, identity).object.value("fingerprint").toString(),
             fingerprint);
}

void DesktopTests::readerOpensTransferEditions()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    const auto shelf = fixture.directory.filePath("Books");
    QVERIFY(QDir().mkpath(shelf));
    const auto original = shelf + "/Journey.txt";
    const auto numbered = shelf + "/Journey (2).txt";
    const QByteArray first = QByteArray("The canal at dawn was perfectly still.\n\n").repeated(500);
    const QByteArray second =
            QByteArray("The mountain at dusk disappeared in mist.\n\n").repeated(500);
    QFile seed(original);
    QVERIFY(seed.open(QIODevice::WriteOnly));
    QCOMPARE(seed.write(first), first.size());
    seed.close();

    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(original);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady() && fixture.window.readerWindow()->readyForPresentation());
    const auto beginning = fixture.state().value("position").toString();
    QVERIFY(!beginning.isEmpty());
    QVERIFY(fixture.turnPage(1));
    const auto readingPlace = fixture.state().value("position").toString();
    const auto readingPage = fixture.state().value("page").toInt(-1);
    QVERIFY(readingPage > 0 && !readingPlace.isEmpty() && readingPlace != beginning);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(page->bookmarked);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());

    const auto identity = QUrl::fromLocalFile(original).toString();
    const auto savedOriginal = storage::readBookState(fixture.paths, identity).object;
    const auto originalFingerprint = savedOriginal.value("fingerprint").toString().toLatin1();
    QVERIFY(!originalFingerprint.isEmpty());
    QCOMPARE(savedOriginal.value("position").toString(), readingPlace);
    BookmarkStore originalMarks(fixture.paths.annotations(), identity, originalFingerprint,
                                "Journey", fixture.paths.database());
    QVERIFY(originalMarks.load());
    QCOMPARE(originalMarks.bookmarks().size(), 1);
    const auto mark = originalMarks.bookmarks().first();
    QVERIFY(!mark.localId.isEmpty());

    library::TransferStatus state;
    library::TransferServer server;
    server.changed = [&](const auto &status) { state = status; };
    server.start("127.0.0.1", shelf);
    QTRY_VERIFY(state.failed || !state.url.isEmpty());
    QVERIFY(!state.failed);
    QNetworkAccessManager network;
    network.setProxy(QNetworkProxy::NoProxy);
    QNetworkRequest upload(QUrl(state.url + "/upload"));
    upload.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
    upload.setRawHeader("Authorization", "Bearer " + QUrl(state.qrUrl).fragment().toUtf8());
    upload.setRawHeader("X-Kobalt-Name", "Journey.txt");
    auto *response = network.post(upload, second);
    QTRY_VERIFY(response->isFinished());
    QCOMPARE(response->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 201);
    QCOMPARE(response->readAll(), "Journey (2).txt");
    server.stop();
    QTRY_VERIFY(state.stopped);

    fixture.window.openBook(original);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady() && fixture.window.readerWindow()->readyForPresentation());
    QCOMPARE(fixture.state().value("position").toString(), readingPlace);
    QCOMPARE(fixture.state().value("page").toInt(-1), readingPage);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QTRY_VERIFY(page && page->bookmarked);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    QVERIFY(originalMarks.load());
    QCOMPARE(originalMarks.bookmarks().size(), 1);
    QCOMPARE(originalMarks.bookmarks().first().localId, mark.localId);

    fixture.window.openBook(numbered);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(fixture.readingReady() && fixture.window.readerWindow()->readyForPresentation());
    QCOMPARE(fixture.state().value("position").toString(), beginning);
    QCOMPARE(fixture.state().value("page").toInt(-1), 0);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && !page->bookmarked);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    const auto newIdentity = QUrl::fromLocalFile(numbered).toString();
    const auto savedNew = storage::readBookState(fixture.paths, newIdentity).object;
    QCOMPARE(savedNew.value("document_fingerprint").toString().toLatin1(),
             Publication::document("Journey (2).txt", second).fingerprint());
}

// Checks that a host with a parsed-book folder saves the book
// when the reader closes and that the next opening builds the whole book
// from there. The menu shows the hourglass while the book is laid out,
// but not for a quick load from the cache.
// A renamed book opens where the reader stopped, and the old path keeps its own place.
void DesktopTests::readerFindsMovedBook()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    const auto renamed = directory.filePath("Renamed.epub");
    QVERIFY(QFile::copy(book, renamed));
    // Opens a book, turns some pages, closes it and returns the saved place.
    const auto read = [&](const QString &path, int turns) {
        ReaderLifecycleController controller(
                paths, fixtureFonts(), fixturePlaceholder(),
                [] { return desktop::readerHostServices(); }, [](Qt::ScreenOrientation) {});
        connect(&controller, &ReaderLifecycleController::opened, &controller,
                [&] { controller.window()->show(); });
        controller.open(path, QSize(600, 800));
        const auto ready = [&] {
            return controller.reading() && controller.window()->readyForPresentation();
        };
        bool turned = QTest::qWaitFor(ready, 30000);
        for (int turn = 0; turned && turn < turns; ++turn) {
            test::skipPageTurnWindow();
            controller.window()->pageButton(1);
            turned = QTest::qWaitFor(ready, 10000);
        }
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000) || !turned)
            return QString();
        const auto identity = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString();
        return storage::readBookState(paths, identity).object.value("position").toString();
    };
    const auto start = read(book, 0), place = read(book, 3);
    QVERIFY(!start.isEmpty() && !place.isEmpty() && place != start);
    QCOMPARE(read(renamed, 0), place);
    QVERIFY(read(renamed, 2) != place);
    QCOMPARE(read(book, 0), place);

    // Keep the passage and its bookmark when a download gets a useful name.
    const auto renameDocument = [](const QString &suffix, bool legacy, bool contentOnly = false,
                                   bool resetFirst = false, bool replace = false) {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto name = "download." + suffix;
        QFile file(directory.filePath(name));
        const auto text = suffix == "fb2"
                ? "<FictionBook><body><section>"
                        + QByteArray("<p>The boat drifted slowly across the lake.</p>")
                                  .repeated(500)
                        + "</section></body></FictionBook>"
                : QByteArray("The boat drifted slowly across the lake.\n\n").repeated(500);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(text), text.size());
        file.close();
        auto profile = std::make_unique<Fixture>();

        QVERIFY(profile->prepared);
        QSignalSpy opened(&profile->window, &desktop::Window::bookOpened);
        profile->window.openBook(file.fileName());
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(profile->readingReady());
        const auto start = profile->state().value("position");
        QVERIFY(profile->turnPage(1));
        const auto passage = profile->state().value("position").toString();
        auto *page = static_cast<ReadingPage *>(profile->widget("readingPage"));
        QVERIFY(page && profile->click(page, page->bookmarkCorner().center()));
        QTRY_VERIFY(page->bookmarked);
        profile->window.readerWindow()->close();
        QTRY_VERIFY(profile->window.idle());

        const auto initialId = QUrl::fromLocalFile(file.fileName()).toString();
        const auto initial = storage::readBookState(profile->paths, initialId).object;
        const auto filenameKey =
                QCryptographicHash::hash(QByteArray("document\0", 9) + name.toUtf8() + '\0' + text,
                                         QCryptographicHash::Sha256)
                        .toHex();
        const auto contentKey = Publication::document(name, text).fingerprint();
        QVERIFY(filenameKey != contentKey);
        QCOMPARE(initial.value("fingerprint").toString().toLatin1(), filenameKey);
        QCOMPARE(initial.value("document_fingerprint").toString().toLatin1(), contentKey);

        SavedWord word;
        const bool verifyMarks = legacy && suffix == "txt";
        Highlight originalHighlight;
        Bookmark originalBookmark;
        if (legacy || contentOnly) {
            // Simulate records created with only one of the two keys.
            profile.reset();
            profile = std::make_unique<Fixture>();
            const auto identity = QUrl::fromLocalFile(file.fileName()).toString();
            const auto fingerprint = contentOnly ? contentKey : filenameKey;
            word.book = BookmarkStore::bookKey(identity, fingerprint);
            word.fingerprint = QString::fromLatin1(fingerprint);
            word.position = passage;
            QVERIFY(storage::writeBookState(
                    profile->paths, identity,
                    { { "schema", 1 },
                      { "book", identity },
                      { "position", passage },
                      { "fingerprint", QString::fromLatin1(fingerprint) } }));
            BookmarkStore bookmarks(profile->paths.annotations(), identity, fingerprint, "Lake",
                                    profile->paths.database());
            bookmarks.setBookmarks(
                    { { passage, {}, "The boat", QDateTime::currentDateTimeUtc() } });
            QVERIFY(bookmarks.save());
            if (verifyMarks) {
                QVERIFY(bookmarks.load());
                QCOMPARE(bookmarks.bookmarks().size(), 1);
                originalBookmark = bookmarks.bookmarks().first();
                QVERIFY(!originalBookmark.localId.isEmpty());
                HighlightStore highlights(profile->paths.annotations(), identity, fingerprint,
                                          "Lake", profile->paths.database());
                originalHighlight = { "kept-highlight",
                                      start.toString(),
                                      passage,
                                      "The boat drifted slowly across the lake.",
                                      {},
                                      QDateTime::currentDateTimeUtc() };
                originalHighlight.style = "underline";
                originalHighlight.note = "Café — 12";
                highlights.setHighlights({ originalHighlight });
                QVERIFY(highlights.save());

                word.word = "boat";
                word.identity = identity;
                word.sourceKey = file.fileName();
                word.title = "Lake";
                word.context = originalHighlight.text;
                SavedWords words(profile->paths.directory);
                bool recorded = false;
                words.record(word, [&](bool ok) { recorded = ok; });
                QTRY_VERIFY(recorded);
            }
            if (resetFirst) {
                auto *screen = profile->window.findChild<shell::StartScreen *>();
                QVERIFY(screen && screen->library());
                screen->library()->markBook(file.fileName(), library::Book::Mark::Unread);
                const auto reset = storage::readBookState(profile->paths, identity).object;
                QVERIFY(!reset.contains("position"));
                QCOMPARE(reset.value("fingerprint").toString(), word.fingerprint);
                QVERIFY(!reset.contains("document_fingerprint"));
                if (replace) {
                    QVERIFY(file.open(QIODevice::WriteOnly));
                    QCOMPARE(file.write(QByteArray(text).replace("boat", "raft")), text.size());
                    file.close();
                }
                QSignalSpy failure(&profile->window, &desktop::Window::bookFailed);
                QSignalSpy success(&profile->window, &desktop::Window::bookOpened);
                screen->library()->openPassage(file.fileName(), word);
                QTRY_VERIFY(!success.isEmpty() || !failure.isEmpty());
                if (replace) {
                    QVERIFY(success.isEmpty());
                    QCOMPARE(failure.first().at(0).toString(),
                             strings::get("words.passage_missing"));
                    return;
                }
                QVERIFY(failure.isEmpty());
                QTRY_VERIFY(profile->readingReady());
                QTRY_COMPARE(profile->state().value("position").toString(), passage);
                profile->window.readerWindow()->close();
                QTRY_VERIFY(profile->window.idle());
                const auto restored = storage::readBookState(profile->paths, identity).object;
                QCOMPARE(restored.value("fingerprint").toString(), word.fingerprint);
                QCOMPARE(restored.value("document_fingerprint").toString().toLatin1(), contentKey);
                return;
            }
        }
        QVERIFY(file.rename(directory.filePath("Lake crossing." + suffix)));
        QSignalSpy reopened(&profile->window, &desktop::Window::bookOpened);
        profile->window.openBook(file.fileName());
        QTRY_COMPARE(reopened.count(), 1);
        QTRY_VERIFY(profile->readingReady());
        QCOMPARE(profile->state().value("position").toString(), passage);
        QTRY_VERIFY(profile->state().value("bookmarked").toBool());
        profile->window.readerWindow()->close();
        QTRY_VERIFY(profile->window.idle());

        const auto movedId = QUrl::fromLocalFile(file.fileName()).toString();
        const auto moved = storage::readBookState(profile->paths, movedId).object;
        QCOMPARE(moved.value("uses_document_key").toBool(), contentOnly);
        QCOMPARE(moved.value("fingerprint").toString().toLatin1(),
                 contentOnly ? QCryptographicHash::hash(
                                       QByteArray("document\0", 9)
                                               + QFileInfo(file.fileName()).fileName().toUtf8()
                                               + '\0' + text,
                                       QCryptographicHash::Sha256)
                                       .toHex()
                             : filenameKey);
        QCOMPARE(moved.value("document_fingerprint").toString().toLatin1(), contentKey);
        if (legacy || contentOnly) {
            const auto identity = movedId;
            const auto saved = moved;
            const auto hash = contentOnly ? contentKey : filenameKey;
            const auto key = BookmarkStore::bookKey(identity, hash);
            QCOMPARE(key, word.book);
            bool ready = false;
            library::CoverThumbnails covers(profile->paths.previews());
            covers.request(
                    { { key, file.fileName() } }, { 32, 32 },
                    [&](const QString &, const QImage &, bool missing) {
                        ready = true;
                        QVERIFY(!missing);
                    },
                    profile->paths.directory);
            QTRY_VERIFY(ready);

            // Mark as unread restarts the book, but My Words can still open
            // the passage saved under the original filename's fingerprint.
            auto *screen = profile->window.findChild<shell::StartScreen *>();
            QVERIFY(screen && screen->library());
            QVERIFY(passage != start.toString());
            if (verifyMarks) {
                auto withAppearance = saved;
                withAppearance["font_pixels"] = 48;
                QVERIFY(storage::writeBookState(profile->paths, identity, withAppearance));
            }
            screen->library()->markBook(file.fileName(), library::Book::Mark::Unread);
            const auto reset = storage::readBookState(profile->paths, identity).object;
            QVERIFY(!reset.contains("position"));
            QVERIFY(!reset.contains("font_pixels"));
            QCOMPARE(reset.value("document_fingerprint"), saved.value("document_fingerprint"));
            reopened.clear();
            profile->window.openBook(file.fileName());
            QTRY_COMPARE(reopened.count(), 1);
            QTRY_VERIFY(profile->readingReady());
            QCOMPARE(profile->state().value("position"), start);
            profile->window.readerWindow()->close();
            QTRY_VERIFY(profile->window.idle());
            const auto after = storage::readBookState(profile->paths, identity).object;
            QCOMPARE(after.value("fingerprint"), saved.value("fingerprint"));
            QCOMPARE(after.value("uses_document_key").toBool(), contentOnly);
            const auto digest = after.value(contentOnly ? "document_fingerprint" : "fingerprint")
                                        .toString()
                                        .toLatin1();
            QCOMPARE(BookmarkStore::bookKey(identity, digest), word.book);

            if (verifyMarks) {
                QVERIFY(storage::profileTransaction(profile->paths.directory, [&](QSqlDatabase &db) {
                    QSqlQuery query(db);
                    query.prepare(
                            "SELECT COUNT(*) FROM reading_sessions WHERE book=CAST(? AS TEXT) "
                            "AND identity=CAST(? AS TEXT) AND end_position=CAST(? AS TEXT) "
                            "AND status='completed'");
                    query.addBindValue(storage::profileBytes(word.book));
                    query.addBindValue(storage::profileBytes(identity));
                    query.addBindValue(storage::profileBytes(passage));
                    return query.exec() && query.next() && query.value(0).toInt() > 0;
                }));

                SavedWords words(profile->paths.directory);
                QVector<SavedWord> stored;
                words.load(key, [&](bool ok, QVector<SavedWord> rows) {
                    QVERIFY(ok);
                    stored = std::move(rows);
                });
                QTRY_COMPARE(stored.size(), 1);
                QCOMPARE(stored.first().context, word.context);
                QCOMPARE(stored.first().position, passage);
                QCOMPARE(stored.first().sourceKey, file.fileName());
                word = stored.first();
            }

            reopened.clear();
            screen->library()->openPassage(file.fileName(), word);
            QTRY_COMPARE(reopened.count(), 1);
            QTRY_VERIFY(profile->readingReady());
            QTRY_COMPARE(profile->state().value("position").toString(), passage);
            QTRY_VERIFY(profile->state().value("bookmarked").toBool());
            profile->window.readerWindow()->close();
            QTRY_VERIFY(profile->window.idle());

            if (verifyMarks) {
                BookmarkStore bookmarks(profile->paths.annotations(), identity, hash, "Lake",
                                        profile->paths.database());
                QVERIFY(bookmarks.load());
                QCOMPARE(bookmarks.bookmarks().size(), 1);
                QCOMPARE(bookmarks.bookmarks().first(), originalBookmark);
                QCOMPARE(bookmarks.bookmarks().first().localId, originalBookmark.localId);

                HighlightStore highlights(profile->paths.annotations(), identity, hash, "Lake",
                                          profile->paths.database());
                QVERIFY(highlights.load());
                QCOMPARE(highlights.highlights().size(), 1);
                QCOMPARE(highlightJson(highlights.highlights().first()),
                         highlightJson(originalHighlight));
            }
        }
        QFile other(directory.filePath("Other edition." + suffix));
        QVERIFY(other.open(QIODevice::WriteOnly));
        QCOMPARE(other.write(QByteArray(text).replace("boat", "raft")), text.size());
        other.close();
        profile->window.openBook(other.fileName());
        QTRY_COMPARE(reopened.count(), 2);
        QTRY_VERIFY(profile->readingReady());
        QCOMPARE(profile->state().value("position"), start);
        QCOMPARE(profile->state().value("bookmark_count").toInt(), 0);
        if (!legacy)
            return;
        profile->window.readerWindow()->close();
        QTRY_VERIFY(profile->window.idle());

        // Replacing an edition at its own path still adopts the bookmarks,
        // but the new text must not resume at the previous edition's position.
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArray(text).replace("boat", "ship")), text.size());
        file.close();
        profile->window.openBook(file.fileName());
        QTRY_COMPARE(reopened.count(), 3);
        QTRY_VERIFY(profile->readingReady());
        QCOMPARE(profile->state().value("position"), start);
        QCOMPARE(profile->state().value("bookmark_count").toInt(), 1);
    };
    for (const auto *suffix : { "txt", "md", "fb2" })
        renameDocument(suffix, false);
    renameDocument("txt", true);
    renameDocument("md", false, true);
    renameDocument("md", true, false, true);
    renameDocument("md", true, false, true, true);
    renameDocument("md", true);
    renameDocument("fb2", true);

    QFile novel(directory.filePath("novel.fb2"));
    QVERIFY(novel.open(QIODevice::WriteOnly));
    const auto text = QByteArray("<FictionBook><body><section>")
            + QByteArray("<p>Їжак і ґанок. В лесу растёт ёлка.</p>").repeated(16000)
            + "</section></body></FictionBook>";
    QCOMPARE(novel.write(text), text.size());
    novel.close();
    setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
    const auto chapter = read(novel.fileName(), 3);
    setMemorySampleProvider({});
    QVERIFY(chapter.contains("/DocFragment"));
    const auto converted = QDir(paths.documentCache()).entryList({ "*.fb2.cr3" }, QDir::Files);
    QCOMPARE(converted.size(), 1);
    QVERIFY(QDir(directory.path()).mkdir("moved"));
    QVERIFY(novel.rename(directory.filePath("moved/renamed.fb2")));
    QCOMPARE(read(novel.fileName(), 0), chapter);
    QCOMPARE(QDir(paths.documentCache()).entryList({ "*.fb2.cr3" }, QDir::Files), converted);

    // A My Words reference keeps its chapter coordinates even after a reset
    // and a normal reopening with enough memory for the standalone parser.
    auto profile = std::make_unique<Fixture>();
    QVERIFY(profile->prepared);
    const auto path = novel.fileName();
    const auto identity = QUrl::fromLocalFile(path).toString();
    const auto resetMemory = qScopeGuard([] { setMemorySampleProvider({}); });
    setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
    QSignalSpy opened(&profile->window, &desktop::Window::bookOpened);
    profile->window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(profile->readingReady());
    QVERIFY(profile->turnPage(1));
    SavedWord word;
    word.position = profile->state().value("position").toString();
    QVERIFY(word.position.contains("/DocFragment"));
    auto *page = static_cast<ReadingPage *>(profile->widget("readingPage"));
    QVERIFY(page && profile->click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(page->bookmarked);
    profile->window.readerWindow()->close();
    QTRY_VERIFY(profile->window.idle());
    const auto saved = storage::readBookState(profile->paths, identity).object;
    word.fingerprint = saved.value("fingerprint").toString();
    QVERIFY(!word.fingerprint.isEmpty());
    auto *screen = profile->window.findChild<shell::StartScreen *>();
    QVERIFY(screen && screen->library());
    setMemorySampleProvider({});
    screen->library()->markBook(path, library::Book::Mark::Unread);
    QVERIFY(!storage::readBookState(profile->paths, identity).object.contains("position"));
    profile->window.openBook(path);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(profile->readingReady());
    QVERIFY(profile->state().value("position").toString().startsWith("/FictionBook[1]/"));
    profile->window.readerWindow()->close();
    QTRY_VERIFY(profile->window.idle());
    screen->library()->openPassage(path, word);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(profile->readingReady());
    QTRY_COMPARE(profile->state().value("position").toString(), word.position);
    QTRY_VERIFY(profile->state().value("bookmarked").toBool());
    profile->window.readerWindow()->close();
    QTRY_VERIFY(profile->window.idle());
}

void DesktopTests::readerReopensParsedBook()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    library::Store store(paths.directory, std::make_shared<library::LocalSource>());
    QVERIFY(storage::updatePreferences(paths.preferences(), {},
                                       { { "show_recent_books", false } }));
    // Hybrid saves only the whole book, once a page turn has shown it.
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(400);
    const auto restoreMode = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    // The engine worker sends these events.
    std::atomic_int built{ 0 }, fromCache{ 0 }, wholeRenders{ 0 }, saves{ 0 }, savedBooks{ 0 };
    std::atomic_int estimates{ 0 }, attempts{ 0 };
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (name == "engine-work-start" && event.value("work") == "Full document")
            ++attempts;
        if (name == "engine-work-end" && event.value("work") == "Page estimates"
            && event.value("completed").toBool())
            ++estimates;
        if (name == QLatin1String("full-document-ready")) {
            ++(event.value("from_cache").toBool() ? fromCache : built);
        } else if (name == QLatin1String("render-end")
                   && event.value("book_fraction").toDouble() < 0) {
            ++wholeRenders;
        } else if (name == QLatin1String("document-cache-save")) {
            if (event.value("saved").toBool())
                ++savedBooks;
            else
                qWarning("Parsed book save failed after %d whole renders: %s", wholeRenders.load(),
                         QJsonDocument(event).toJson(QJsonDocument::Compact).constData());
            // Publish completion after the result, including a failed save.
            ++saves;
        }
    });
    const auto quietLog = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    const auto services = [] {
        auto result = desktop::readerHostServices();
        result.lifecycle.suspended = [] { return false; };
        // The device status row, where the hourglass shows.
        result.display.devicePreview = [] { return true; };
        return result;
    };
    // Opens the book and the menu, waits for the whole book, shows it and
    // closes. Reports whether the menu showed the hourglass.
    const auto read = [&](bool &counted) {
        ReaderLifecycleController controller(paths, fixtureFonts(), fixturePlaceholder(), services,
                                             [](Qt::ScreenOrientation) { });
        controller.setDocumentCacheDirectory(paths.documentCache());
        QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
        connect(&controller, &ReaderLifecycleController::opened, &controller,
                [&] { controller.window()->show(); });
        const int whole = built + fromCache;
        controller.open(book, QSize(600, 800));
        if (!QTest::qWaitFor([&] { return opened.count() == 1; }, 30000)) {
            qWarning("The book did not open");
            return false;
        }
        controller.enableRecentBooks(store);
        if (!controller.window()->recentBooksEnabled())
            return false;
        auto *page = controller.window()->findChild<QWidget *>("readingPage");
        if (!page) {
            qWarning("No reading page");
            return false;
        }
        QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
        auto *menu = controller.window()->findChild<QWidget *>("readingMenuSettings");
        if (!QTest::qWaitFor([&] { return menu && menu->isVisible(); }, 3000)) {
            qWarning("The menu did not open");
            return false;
        }
        auto *label = controller.window()->findChild<QLabel *>("menuSession");
        counted = false;
        if (!QTest::qWaitFor(
                    [&] {
                        counted = counted || (label && !label->accessibleName().isEmpty());
                        return built + fromCache > whole;
                    },
                    15000)) {
            qWarning("The whole book was not ready");
            return false;
        }
        QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
        const int rendersBefore = wholeRenders;
        for (int turn = 0; turn < 3 && wholeRenders == rendersBefore; ++turn) {
            test::skipPageTurnWindow();
            controller.window()->pageButton(1);
            if (QTest::qWaitFor([&] { return wholeRenders > rendersBefore; }, 3000))
                break;
        }
        if (wholeRenders == rendersBefore) {
            qWarning("The reader did not show the whole book");
            return false;
        }
        // The worker emits render-end before the GUI adopts the frame.
        if (!QTest::qWaitFor(
                    [&] {
                        const auto state = controller.window()->automation().inspect();
                        return state.value("pages").toInt() > 0 && !state.value("busy").toBool()
                                && !state.contains("book_fraction");
                    },
                    3000)) {
            qWarning("The reader did not adopt the whole book");
            return false;
        }
        // Closing cancels resource reads. Finish the neighbour work queued by this turn first.
        const auto drained = std::make_shared<bool>(false);
        ReaderSession::drain([drained] { *drained = true; });
        if (!QTest::qWaitFor([&] { return *drained; }, 30000)) {
            qWarning("The engine did not finish the page turn");
            return false;
        }
        const int savesBefore = saves;
        // Leave the book as a reader does. The controller's own close is
        // for shutdown and does not keep the book.
        controller.window()->close();
        if (!QTest::qWaitFor([&] { return controller.idle() && saves > savesBefore; }, 30000)) {
            qWarning("No save after closing");
            return false;
        }
        return true;
    };
    bool counted = false;
    QVERIFY(read(counted));
    QCOMPARE(built.load(), 1);
    QCOMPARE(fromCache.load(), 0);
    QCOMPARE(savedBooks.load(), 1);
    QVERIFY(counted);
    QVERIFY(read(counted));
    QCOMPARE(built.load(), 1);
    QCOMPARE(fromCache.load(), 1);
    QVERIFY(!counted);

    // A cached book still needs a new layout for a different font size.
    // Let the estimate finish and check that no build was even attempted.
    ReaderSession reader(fixtureFonts(), fixturePlaceholder());
    auto lease = std::make_shared<SourceLease>();
    reader.setEditingAppearance(true);
    bool opened = false;
    reader.open({ book,
                  book,
                  QSize(600, 800),
                  {},
                  {},
                  lease,
                  localResourceFactory(book, lease),
                  {},
                  paths.documentCache() },
                [&](OpeningResult result) { opened = result.ready(); });
    QTRY_VERIFY(opened);
    QTRY_VERIFY(reader.state().value("whole_book_cached").toBool());
    QTRY_VERIFY(reader.state().value("rough_pages").toInt() > 0);
    const int before = attempts.load();
    const int rounds = estimates.load();
    renderingMode::setBuildQuietMilliseconds(0);
    reader.editAppearance(appearance::Patch({ { "font_pixels", reader.fontSize() + 2 } }));
    reader.setEditingAppearance(false);
    QTRY_VERIFY(!reader.busy());
    QVERIFY(reader.error().isEmpty());
    reader.requestPagination();
    QVERIFY(reader.paginationDeferred());
    QTRY_VERIFY(estimates > rounds);
    QCOMPARE(attempts.load(), before);
    QVERIFY(reader.turn(1));
    QTRY_VERIFY(!reader.busy());
    QVERIFY(!reader.paginationDeferred());
    QTRY_VERIFY_WITH_TIMEOUT(reader.state().value("whole_book_ready").toBool(), 10000);
    QCOMPARE(fromCache.load(), 2);

    reader.editAppearance(appearance::Patch(
            { { "font_pixels", reader.fontSize() + 2 }, { "two_columns_landscape", true } }));
    QTRY_VERIFY(!reader.busy());
    QVERIFY(reader.paginationDeferred());
    reader.requestPagination(true);
    QVERIFY(!reader.paginationDeferred());
    QTRY_VERIFY_WITH_TIMEOUT(reader.state().value("whole_book_ready").toBool(), 10000);

    // Neither the menu nor Navigate can override the battery choice.
    reader.setPaginationTiming(renderingMode::Pagination::BatteryEfficient);
    // Rotation alone changes the column count without starting a grace period.
    reader.resize({ 800, 600 });
    QTRY_VERIFY(!reader.busy());
    QCOMPARE(reader.state().value("columns").toInt(), 2);
    QVERIFY(!reader.paginationDeferred());
    // A resize can supersede an edit before its frame reaches the reader.
    const int pixels = reader.fontSize() + 2;
    reader.editAppearance(appearance::Patch({ { "font_pixels", pixels } }));
    reader.resize({ 600, 800 });
    QTRY_VERIFY(!reader.busy());
    QCOMPARE(reader.fontSize(), pixels);
    QCOMPARE(reader.state().value("columns").toInt(), 1);
    QVERIFY(reader.paginationDeferred());
    reader.requestPagination(true);
    QVERIFY(reader.paginationDeferred());
    renderingMode::setBuildQuietMilliseconds(60000);
    reader.setPaginationTiming(renderingMode::Pagination::Quick);
    QTRY_VERIFY_WITH_TIMEOUT(reader.state().value("whole_book_ready").toBool(), 10000);

    // A taller header changes the reading area, even if the screen also rotated.
    for (const auto viewport : { QSize(600, 760), QSize(800, 540) }) {
        reader.setPaginationTiming(renderingMode::Pagination::BatteryEfficient);
        reader.requestAppearance(reader.requestedAppearance(), viewport, -1, true);
        QTRY_VERIFY(!reader.busy());
        reader.requestPagination(true);
        QVERIFY(reader.paginationDeferred());
        reader.setPaginationTiming(renderingMode::Pagination::Quick);
        QTRY_VERIFY_WITH_TIMEOUT(reader.state().value("whole_book_ready").toBool(), 10000);
    }
}

// Compare the host opening checkpoint, the first idle page and the completed Hybrid count.
void DesktopTests::readerInterruptedProgress()
{
    const QByteArray marker("KOBALT_PROGRESS_CHECKPOINT ");
    const auto run = [&](const storage::Paths &paths, const QString &stage,
                         QJsonObject &reference) {
        const bool seed = stage == "seed";
        const bool restart = stage == "restart";
        const bool onOpen = stage.startsWith("opened-");
        const bool counted = stage.startsWith("counted-");
        renderingMode::setOverride(seed || restart ? 0 : 2);
        const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
        ReaderLifecycleController controller(
                paths, fixtureFonts(), fixturePlaceholder(),
                [] {
                    auto services = desktop::readerHostServices();
                    services.lifecycle.suspended = [] { return false; };
                    services.diagnostics.detailedStateReports = true;
                    return services;
                },
                [](Qt::ScreenOrientation) {});
        const auto saved = controller.savedState(book);
        if (restart) {
            QCOMPARE(saved.value("position"), reference.value("position"));
            QCOMPARE(library::savedProgress(saved).percent, reference.value("percent").toInt());
        }
        const auto checkpoint = [&] {
            if (QTest::currentTestFailed())
                return;
            auto *reader = controller.window();
            auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
            QVERIFY(page);
            const auto state = reader->automation().inspect();
            QVERIFY(state.contains("book_fraction"));
            QCOMPARE(state.value("whole_book_ready"), QJsonValue(counted));
            QCOMPARE(state.value("position"), saved.value("position"));
            QCOMPARE(state.value("main_percent"), saved.value("percent"));
            QCOMPARE(page->chrome.slotFields[2], headerfooter::Field::BookPercent);
            QCOMPARE(page->slotContents[2].text,
                     strings::percentage(saved.value("percent").toInt()));
            reader->checkpoint();
            QVERIFY(page->notice != strings::get("reader.could_not_save_reading_position"));

            // A skipped child can also exit successfully. Report the observed counts
            // to the parent before exiting without running normal shutdown.
            QJsonObject observation{ { "stage", stage } };
            for (const auto *key : { "rough_page", "rough_pages", "rough_pages_estimated",
                                     "main_first_page", "main_last_page" })
                observation[key] = state.value(key);
            QTextStream(stdout) << '\n'
                                << marker
                                << QJsonDocument(observation).toJson(QJsonDocument::Compact)
                                << Qt::endl;
            if (stage.endsWith("interrupt"))
                std::_Exit(0);
        };
        const auto drain = qScopeGuard([&] {
            if (!controller.idle())
                controller.close();
            if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
                QTest::qFail("Progress reader did not drain", __FILE__, __LINE__);
        });
        connect(&controller, &ReaderLifecycleController::opened, &controller, [&] {
            controller.window()->show();
            // Simulate an immediate background checkpoint before the page settles.
            if (onOpen)
                checkpoint();
        });
        controller.open(book, QSize(1072, 1448));
        QTRY_VERIFY_WITH_TIMEOUT(
                controller.reading() && controller.window()->readyForPresentation(), 15000);
        auto *reader = controller.window();
        auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
        QVERIFY(page);
        if (QTest::currentTestFailed())
            return;
        const auto inspect = [&] { return reader->automation().inspect(); };
        QTRY_VERIFY(!inspect().value("busy").toBool());
        if (seed) {
            // Leave the cover and bookmark an early passage with nonzero progress.
            for (int turn = 0; turn < 20 && inspect().value("percent").toInt() == 0; ++turn) {
                const auto before = inspect().value("position");
                reader->automation().scriptedPageButton(1);
                QTRY_VERIFY(!inspect().value("busy").toBool()
                            && inspect().value("position") != before);
            }
            reference = inspect();
            QVERIFY(reference.value("percent").toInt() > 0);
            QTest::mouseClick(page, Qt::LeftButton, {}, page->bookmarkCorner().center());
        }
        QTRY_VERIFY(page->bookmarked);
        QCOMPARE(inspect().value("bookmark_count").toInt(), 1);
        if (restart) {
            const auto state = inspect();
            for (const auto *key :
                 { "position", "page", "pages", "main_first_page", "main_last_page", "percent" })
                QCOMPARE(state.value(key), reference.value(key));
            QCOMPARE(page->slotContents[2].text,
                     strings::percentage(reference.value("percent").toInt()));
        } else if (!seed && !onOpen) {
            if (counted) {
                QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
                QTRY_VERIFY_WITH_TIMEOUT(inspect().value("whole_book_ready").toBool(), 15000);
            }
            checkpoint();
        }
        reader->close();
        QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    };

    const auto stage = qEnvironmentVariable("KOBALT_TEST_PROGRESS_STAGE");
    QJsonObject reference;
    if (!stage.isEmpty()) {
        run({ QDir::currentPath() }, stage, reference);
        return;
    }
    QTemporaryDir seed;
    QVERIFY(seed.isValid());
    const storage::Paths original{ seed.path() };
    auto layout = headerfooter::presetLayout(headerfooter::Preset::Default);
    layout.slotFields[2] = headerfooter::Field::BookPercent;
    QVERIFY(storage::writeJson(original.preferences(),
                               { { headerfooter::presetKey, "custom" },
                                 { headerfooter::customKey, headerfooter::toJson(layout) } }));
    run(original, "seed", reference);
    if (QTest::currentTestFailed())
        return;
    storage::closeProfile();
    for (const auto *boundary : { "opened-close", "opened-interrupt", "idle-close",
                                  "idle-interrupt", "counted-close", "counted-interrupt" }) {
        QTemporaryDir copy;
        QVERIFY(copy.isValid());
        const storage::Paths paths{ copy.path() };
        QVERIFY(QFile::copy(original.database(), paths.database()));
        QVERIFY(QFile::copy(original.preferences(), paths.preferences()));
        // The parent owns the child's temporary files even on abrupt exit.
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("KOBALT_TEST_PROGRESS_STAGE", boundary);
        environment.insert("TMPDIR", copy.path());
        child.setProcessEnvironment(environment);
        child.setWorkingDirectory(copy.path());
        child.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        child.start(QCoreApplication::applicationFilePath(), { "readerInterruptedProgress" });
        const bool finished = child.waitForFinished(45000);
        if (!finished) {
            child.kill();
            child.waitForFinished();
        }
        const auto output = QByteArray(boundary) + ": " + child.readAll();
        QVERIFY2(finished && child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                 output.constData());
        QJsonObject observed;
        for (const auto &line : output.split('\n'))
            if (line.startsWith(marker))
                observed = QJsonDocument::fromJson(line.mid(marker.size())).object();
        QVERIFY2(observed.value("stage").toString() == boundary, output.constData());
        if (observed.value("stage").toString().startsWith("counted-")) {
            QCOMPARE(observed.value("rough_pages_estimated"), QJsonValue(false));
            // Hybrid reports one-based book pages while Accurate uses zero-based pages.
            QCOMPARE(observed.value("rough_page").toInt(), reference.value("page").toInt() + 1);
            QCOMPARE(observed.value("rough_pages"), reference.value("pages"));
            for (const auto *key : { "main_first_page", "main_last_page" })
                QCOMPARE(observed.value(key), reference.value(key));
        }
        run(paths, "restart", reference);
        storage::closeProfile();
        if (QTest::currentTestFailed())
            return;
    }
}

// PocketBook can start on a book without visiting the shelf until Back.
void DesktopTests::directOpeningDefersLibrary()
{
    QTemporaryDir directory;
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    using Start = shell::StartScreen;
    Start start(desktop::readerHostServices().display.presentation, store, {}, nullptr, {},
                QGraphicsItem::NoCache, {}, Start::InitialPage::Book);
    start.resize(640, 800);
    auto *canvas = start.findChild<QGraphicsView *>("androidLibraryCanvas");
    QVERIFY(canvas && canvas->scene()->items().isEmpty());
    const QJsonObject preferences{ { "dark_mode", true }, { "show_opening_cover", false } };
    start.applyLibraryTheme(preferences, {});
    const auto key = QFileInfo(book).absoluteFilePath();
    QVERIFY(store.addBook(key));
    start.showOpening(key, Start::Origin::Splash);
    bool painted = false;
    start.whenOpeningReady([&] { painted = true; });
    start.show();
    QTRY_VERIFY(painted);
    QVERIFY(!start.libraryShown() && !start.dismissModal());
    QVERIFY(canvas->scene()->items().isEmpty());
    start.releaseOpening();
    QVERIFY(!start.libraryShown());
    start.showOpening(key, Start::Origin::HeldFrame);
    QVERIFY(!start.openingCanvas()->isVisible());
    start.showLibrary();
    QVERIFY(start.libraryShown() && !start.openingCanvas());
    QVERIFY(canvas->isVisible() && !canvas->scene()->items().isEmpty());
    QCOMPARE(start.library()->readerPreferences(), preferences);
    QVERIFY(canvas->isInteractive());
}

// A cold direct launch runs once the current loading screen has painted.
void DesktopTests::directOpeningWaitsForPaint()
{
    QTemporaryDir directory;
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    shell::StartScreen start(desktop::readerHostServices().display.presentation, store,
                             [] { return 1; });
    start.resize(640, 800);
    int opens = 0;
    const auto key = QFileInfo(book).absoluteFilePath();
    QVERIFY(store.addBook(key));
    start.showOpening(key);
    QVERIFY(!start.openingThumbnail().isNull());
    const auto entry = store.index().books.value(key);
    start.library()->cacheCover(entry, QImage(1024, 1024, QImage::Format_RGB32));
    start.showOpening(key);
    QVERIFY(start.openingThumbnail().isNull());
    start.whenOpeningReady([&] { ++opens; });
    QCoreApplication::processEvents();
    QCOMPARE(opens, 0);
    // Replacing a pending launch drops the callback with the old splash.
    start.showOpening(key + ".unknown");
    QVERIFY(start.openingThumbnail().isNull());
    start.whenOpeningReady([&] { ++opens; });
    start.show();
    QTRY_COMPARE(opens, 1);
    start.repaint();
    QCoreApplication::processEvents();
    QCOMPARE(opens, 1);
}

// A fast Library open skips the loader. A slow one shows the current progress after three seconds.
void DesktopTests::libraryOpeningDelay()
{
    QTemporaryDir directory;
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    shell::StartScreen start(desktop::readerHostServices().display.presentation, store);
    start.resize(640, 800);
    start.show();
    const auto key = QFileInfo(book).absoluteFilePath();
    QVERIFY(store.addBook(key));
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    renderingMode::setOverride(2);
    auto *library = start.libraryCanvas();
    QTRY_VERIFY(library->isVisible());
    // PocketBook Home can clear the panel even when the task is already running.
    for (int mode : { 0, 2 }) {
        renderingMode::setOverride(mode);
        start.hide();
        // A foreground request refreshes preferences without rebuilding the Library.
        const bool dark = mode == 2;
        start.library()->setReaderPreferences({ { "dark_mode", dark } });
        start.showOpening(key, shell::StartScreen::Origin::Splash);
        bool started = false;
        start.whenOpeningReady([&] { started = true; });
        QVERIFY(!started);
        start.show();
        QTRY_VERIFY(started);
        auto *splash = start.openingCanvas();
        QVERIFY(splash->isVisible());
        start.setProgress(openingBarEngine, OpeningStage::Ready);
        QVERIFY(!splash->content->findChild<QProgressBar *>("openingProgress"));
        const auto image = splash->viewport()->grab().toImage();
        const auto background = image.pixel(0, 0);
        QCOMPARE(background, dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255));
        int ink = 0;
        for (int y = image.height() / 4; y < 3 * image.height() / 4; ++y)
            for (int x = image.width() / 4; x < 3 * image.width() / 4; ++x)
                ink += image.pixel(x, y) != background;
        QVERIFY(ink > 0);
        start.showLibrary();
    }
    start.library()->setReaderPreferences({});
    int opens = 0;
    const auto open = [&] {
        start.showOpening(key, shell::StartScreen::Origin::Library);
        start.whenOpeningReady([&] { ++opens; });
    };
    open();
    QCOMPARE(opens, 1);
    QVERIFY(library->isVisible() && !library->isInteractive() && !start.libraryShown());
    QPointer<QWidget> first(start.openingCanvas());
    QVERIFY(first && !first->isVisible());
    start.showLibrary();
    QVERIFY(!first && start.libraryShown() && library->isInteractive());

    start.hide();
    QSignalSpy presented(&start, &shell::StartScreen::openingPresented);
    QSignalSpy cancelled(&start, &shell::StartScreen::openingCancelled);
    start.setUpdatesEnabled(false);
    start.showOpening(key, shell::StartScreen::Origin::HeldFrame);
    start.whenOpeningReady([&] { ++opens; });
    QCOMPARE(opens, 2);
    start.show();
    QVERIFY(!start.openingCanvas()->isVisible());
    start.showLibrary();
    start.setUpdatesEnabled(true);
    QCOMPARE(presented.count(), 0);

    QElapsedTimer elapsed;
    elapsed.start();
    open();
    QCOMPARE(opens, 3);
    start.setProgress(openingBarText, OpeningStage::Pages);
    auto *surface = start.openingCanvas();
    QTRY_VERIFY(surface->isVisible());
    QVERIFY(elapsed.elapsed() >= 1350);
    QCOMPARE(presented.count(), 1);
    QVERIFY(!surface->content->findChild<QProgressBar *>("openingProgress"));
    start.setProgress(openingBarEngine, OpeningStage::Ready);
    QProgressBar *bar = nullptr;
    QTRY_VERIFY((bar = surface->content->findChild<QProgressBar *>("openingProgress")));
    QVERIFY(elapsed.elapsed() >= 3000);
    QCOMPARE(bar->value(), openingBarEngine);
    QCOMPARE(presented.count(), 1);
    QCOMPARE(surface->content->findChild<QLabel *>("openingHint")->text(),
             QLocale().toUpper(strings::get("opening.may_take_a_while")));
    auto *cancel = surface->content->findChild<QPushButton *>("openingCancel");
    QVERIFY(cancel && cancel->isVisible());
    cancel->click();
    QTRY_COMPARE(cancelled.count(), 1);
    start.showLibrary();

    // Exercise the saved mode without the test runner forcing Accurate.
    const auto pinned = qgetenv("KOBALT_CHAPTER_MODE");
    qunsetenv("KOBALT_CHAPTER_MODE");
    const auto restoreEnvironment = qScopeGuard([pinned] {
        if (!pinned.isNull())
            qputenv("KOBALT_CHAPTER_MODE", pinned);
    });
    renderingMode::setOverride(-1);
    start.library()->setReaderPreferences({ { "rendering_mode", "accurate" } });
    elapsed.restart();
    open();
    QCOMPARE(opens, 4);
    surface = start.openingCanvas();
    QTRY_VERIFY(surface->isVisible());
    QVERIFY(elapsed.elapsed() >= 700);
    QCOMPARE(presented.count(), 2);
    bar = surface->content->findChild<QProgressBar *>("openingProgress");
    QVERIFY(bar && bar->isHidden());
    QTRY_VERIFY(bar->isVisible());
    QCOMPARE(surface->content->findChild<QLabel *>("openingHint")->text(),
             QLocale().toUpper(strings::get("opening.may_take_a_while")));
    cancel = surface->content->findChild<QPushButton *>("openingCancel");
    QVERIFY(cancel && cancel->isVisible());
    cancel->click();
    // The superseded opening must not close a newer one.
    start.showOpening(key);
    QCoreApplication::processEvents();
    QCOMPARE(cancelled.count(), 1);
    start.showLibrary();
    QVERIFY(start.libraryShown() && library->isInteractive());
}

void DesktopTests::openingProgressStages_data()
{
    QTest::addColumn<bool>("cached");
    QTest::newRow("engine") << false;
    QTest::newRow("shelf") << true;
}

// The opening bar moves in three steps: text, layout and window.
void DesktopTests::openingProgressStages()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] {
                auto services = desktop::readerHostServices();
                services.lifecycle.suspended = [] { return false; };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Opening controller did not drain", __FILE__, __LINE__);
    });
    // The host chooses the resource folders on the GUI thread. Opening
    // those folders must wait for the book's worker job.
    const auto resourcesOnWorker = std::make_shared<std::atomic_bool>(false);
    controller.setOpeningResources([resourcesOnWorker](OpenRequest &request) {
        QCOMPARE(QThread::currentThread(), qApp->thread());
        QCOMPARE(request.path, book);
        request.resources = [factory = std::move(request.resources), resourcesOnWorker](
                                    const auto &sizes, const auto &font, auto rejected) {
            resourcesOnWorker->store(QThread::currentThread() == engineWorkerState()->thread);
            return factory(sizes, font, std::move(rejected));
        };
    });
    QVector<int> progress;
    // The window step gets an event-loop pass before presentation, so a
    // host that sends paints from its event loop can show it.
    bool windowStepPassed = false, passedBeforeOpened = false;
    connect(&controller, &ReaderLifecycleController::openingProgress, &controller,
            [&](int percent) {
                progress.append(percent);
                if (percent == openingBarWindow)
                    QTimer::singleShot(0, &controller, [&] { windowStepPassed = true; });
            });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { passedBeforeOpened = windowStepPassed; });
    QFETCH(bool, cached);
    QSignalSpy covers(&controller, &ReaderLifecycleController::openingCover);
    QImage thumbnail;
    if (cached) {
        thumbnail = QImage(240, 160, QImage::Format_RGB32);
        thumbnail.fill(Qt::red);
    }
    // The engine has a title and cover by this point, but Cancel must not
    // advertise a book that the host never presented.
    bool cancelled = false;
    const auto cancel = connect(&controller, &ReaderLifecycleController::openingProgress,
                                &controller, [&](int percent) {
                                    if (percent == openingBarWindow) {
                                        cancelled = true;
                                        controller.close();
                                    }
                                });
    controller.open(book, QSize(600, 800), {}, false, {}, thumbnail);
    QTRY_VERIFY_WITH_TIMEOUT(cancelled && controller.idle(), 10000);
    disconnect(cancel);
    QVERIFY(controller.lastBook().isEmpty());
    QCOMPARE(opened.count(), 0);
    covers.clear();
    progress.clear();
    windowStepPassed = false;
    controller.open(book, QSize(600, 800), {}, false, {}, thumbnail);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QVERIFY(resourcesOnWorker->load());
    QCOMPARE(covers.size(), cached ? 0 : 1);
    if (!cached)
        QVERIFY(!qvariant_cast<QImage>(covers.first().first()).isNull());
    QTRY_VERIFY(controller.lastBook().contains("cover"));
    const auto png =
            QByteArray::fromBase64(controller.lastBook().value("cover").toString().toLatin1());
    const auto recent = QImage::fromData(png);
    QVERIFY(!recent.isNull());
    QVERIFY(recent.width() <= 120 && recent.height() <= 180);
    if (cached) {
        QCOMPARE(recent.size(), QSize(120, 80));
        QCOMPARE(recent.pixelColor(10, 10), QColor(Qt::red));
    }
    QVERIFY(progress.contains(openingBarEngine) && progress.contains(openingBarWindow));
    QVERIFY(passedBeforeOpened);
    // A quick engine moves the bar only when the text is parsed and when
    // the layout is done.
    QCOMPARE(openingProgressPercent(OpeningStage::Text, 50, 0), 0);
    QCOMPARE(openingProgressPercent(OpeningStage::Pages, 50, 0), openingBarText);
    QCOMPARE(openingProgressPercent(OpeningStage::Ready, 0, 0), openingBarEngine);
    // A slow engine fills each step in coarse parts, never the next step.
    const auto slow = openingSlowEngineMilliseconds;
    QCOMPARE(openingProgressPercent(OpeningStage::Content, 0, slow), 0);
    QCOMPARE(openingProgressPercent(OpeningStage::Text, 50, slow), 16);
    QCOMPARE(openingProgressPercent(OpeningStage::Pages, 50, slow), 50);
    QCOMPARE(openingProgressPercent(OpeningStage::Pages, 100, slow), 58);
    QCOMPARE(openingProgressPercent(OpeningStage::Ready, 100, slow), openingBarEngine);
    QVERIFY(openingBarText < openingBarEngine && openingBarEngine < openingBarWindow);
    QCOMPARE(progress.last(), 100);
    QCOMPARE(progress.count(100), 1);
    QVERIFY(std::is_sorted(progress.cbegin(), progress.cend()));
    auto *reader = controller.window();
    QVERIFY(reader);
    reader->setUpdatesEnabled(false);
    reader->show();
    QVERIFY(platform::screenCleanupPending(reader));
    // A visible window can still be waiting for its first paint. An automation
    // step must not close this book or start the next sample in that gap.
    QVERIFY(reader->automation().busy());
    reader->setUpdatesEnabled(true);
    QTRY_VERIFY(!reader->automation().busy());
    platform::takeScreenCleanup(reader);
    reader->hide();
    reader->show();
    QVERIFY(!platform::screenCleanupPending(reader));
}
