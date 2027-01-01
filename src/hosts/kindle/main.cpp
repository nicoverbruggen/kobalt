#include "window.h"
#include "build_info.h"
#include <cstdio>
#ifdef KOBALT_DEVICE_EVAL
#  include "platform/posix/diagnostics.h"
#  include <QFile>
#endif
#include "dictionary.h"
#include "services.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "app/about/about_page.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include "app/reader_refresh_page.h"
#include "support/reading_density.h"
#include "model/sleep_settings.h"
#include "support/diagnostics.h"
#include "support/strings.h"
#ifdef KOBALT_KINDLE_NATIVE_TESTING
#  include "captures.h"
#  include "tests/integration/kindle/input_checks.h"
#  include "device.h"
#  include "engine/engine_worker.h"
#  include <QSemaphore>
#endif
#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include "support/main_thread.h"
#include <QKeyEvent>
#include <QLabel>
#include <QWindow>
#include <QScreen>
#include <QSocketNotifier>
#include <QStyleHints>
#include <QTimer>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <optional>
#include <unistd.h>
#include <utility>

namespace {
QByteArray pageImageHash(const QImage &image)
{
    if (image.isNull())
        return {};
    // Normalize the pixel format and omit scanline padding so the comparison
    // depends on rendered pixels rather than allocation details.
    const auto pixels = image.convertToFormat(QImage::Format_RGBA8888);
    if (pixels.isNull())
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArray::number(pixels.width()) + 'x' + QByteArray::number(pixels.height())
                 + ':' + QByteArray::number(int(pixels.format())) + ':');
    for (int row = 0; row < pixels.height(); ++row)
        hash.addData(QByteArrayView(reinterpret_cast<const char *>(pixels.constScanLine(row)),
                                    pixels.width() * 4));
    return hash.result();
}

volatile std::sig_atomic_t terminationFd = -1;

void requestTermination(int)
{
    const int savedErrno = errno;
    const char request = 1;
    if (terminationFd >= 0) {
        const auto ignored = ::write(terminationFd, &request, 1);
        (void)ignored;
    }
    errno = savedErrno;
}

// The launcher forwards TERM. Queue it onto Qt rather than performing reader
// shutdown from a signal handler, so engine work and checkpoints can drain.
class TerminationHandler
{
public:
    bool install(kobalt::kindle::Window &window)
    {
        if (::pipe(descriptors) != 0)
            return false;
        for (int fd : descriptors) {
            if (::fcntl(fd, F_SETFD, FD_CLOEXEC) != 0 || ::fcntl(fd, F_SETFL, O_NONBLOCK) != 0)
                return false;
        }
        notifier = std::make_unique<QSocketNotifier>(descriptors[0], QSocketNotifier::Read);
        QObject::connect(notifier.get(), &QSocketNotifier::activated, &window, [this, &window] {
            char buffer[64];
            while (::read(descriptors[0], buffer, sizeof(buffer)) > 0) { }
            window.interruptClose();
        });
        struct sigaction action{};
        action.sa_handler = requestTermination;
        sigemptyset(&action.sa_mask);
        terminationFd = descriptors[1];
        if (::sigaction(SIGTERM, &action, &previousTerm) != 0)
            return false;
        termInstalled = true;
        if (::sigaction(SIGINT, &action, &previousInt) != 0)
            return false;
        intInstalled = true;
        return true;
    }

    ~TerminationHandler()
    {
        if (termInstalled)
            ::sigaction(SIGTERM, &previousTerm, nullptr);
        if (intInstalled)
            ::sigaction(SIGINT, &previousInt, nullptr);
        terminationFd = -1;
        notifier.reset();
        for (int fd : descriptors)
            if (fd >= 0)
                ::close(fd);
    }

private:
    int descriptors[2]{ -1, -1 };
    struct sigaction previousTerm{}, previousInt{};
    bool termInstalled = false, intInstalled = false;
    std::unique_ptr<QSocketNotifier> notifier;
};
} // namespace

int main(int argc, char **argv)
{
    using namespace kobalt;
    const int build = QString::fromLatin1(kobaltBuildNumber).toInt();
    if (argc == 3 && QByteArray(argv[1]) == "--select-kindle-runtime") {
#ifdef KOBALT_DEVICE_EVAL
        // Evaluation builds must always start the packaged scenario player.
        return 0;
#else
        QCoreApplication app(argc, argv);
        const readerota::Installation base{
            QDir(QFile::decodeName(argv[2])), build, build, {}, readerota::Target::Kindle
        };
        auto selected = base;
        bool record = false;
        if (!readerota::selectRuntime(base, selected.slot, &selected.installed)) {
            qCritical("Cannot select the Kindle runtime. Check the update state and storage.");
            return 2;
        }
        if (!readerota::checkProfile(selected, record))
            return 2;
        // A pre-launch dictionary import must never write a new index into
        // the old profile before a candidate can confirm its runtime.
        if (record)
            std::printf("trial:");
        if (!selected.slot.isEmpty())
            std::printf("%d/%s\n", build, qPrintable(selected.slot));
        return 0;
#endif
    }
    if (argc == 4 && QByteArray(argv[1]) == "--index-kindle-dictionaries") {
        // A large import can continue alongside the reader after startup.
        nice(10);
        QCoreApplication app(argc, argv);
        return kindle::prepareDictionaries(QFile::decodeName(argv[2]), QFile::decodeName(argv[3]))
                ? 0
                : 1;
    }
    // File-backed fonts must outlive Qt if in-memory registration fails.
    std::optional<FontCopies> fallbackCopies;
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Kobalt"));
    app.setOrganizationName(QStringLiteral("Kobalt"));
    app.setApplicationVersion(QStringLiteral(KOBALT_VERSION));
    app.setStyle(QStringLiteral("Fusion"));
    // Text fields draw a steady cursor. Without this, Qt would still repaint
    // it, and so refresh the screen, twice a second.
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Kobalt Kindle reader"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(
            { "profile", "Directory for settings, library and reading progress.", "directory" });
    parser.addOption({ "library", "Folder containing EPUB books.", "directory" });
    parser.addOption({ "assets", "Runtime asset bundle.", "directory",
                       QDir(QCoreApplication::applicationDirPath()).filePath("assets") });
    parser.addOption({ "book", "Open this EPUB after starting.", "file" });
    parser.addOption({ "smoke-test",
                       "Open --book, turn a page, save, reopen and exit. Requires --profile." });
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    parser.addOption({ "preview", "Show a scaled, interactive PW5 preview in a Mac window." });
    parser.addOption({ "screenshots",
                       "Capture PW5 screens headlessly. Requires --profile and --book.",
                       "directory" });
#endif
    parser.process(app);
    const bool smoke = parser.isSet("smoke-test");
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    const bool captures = parser.isSet("screenshots"), preview = parser.isSet("preview");
    if (captures && (!parser.isSet("profile") || !parser.isSet("book") || smoke || preview)) {
        qCritical()
                << "Use --screenshots with --profile and --book, separately from --preview or --smoke-test";
        return 2;
    }
    if (captures && !QDir().mkpath(parser.value("screenshots")))
        return 2;
#else
    constexpr bool captures = false, preview = false;
#endif
    if (smoke && (!parser.isSet("profile") || !parser.isSet("book"))) {
        qCritical() << "--smoke-test requires an isolated --profile and --book";
        return 2;
    }
    const auto home =
            qEnvironmentVariable("KOBALT_KINDLE_HOME", QCoreApplication::applicationDirPath());
    auto profile = parser.isSet("profile") ? QDir(parser.value("profile")).absolutePath()
                                           : QDir(home).filePath("data");
    auto library = parser.value("library");
    bool useTestViewport = smoke || captures;
#ifdef KOBALT_DEVICE_EVAL
    scenario::DeviceRun benchmark;
    const bool evaluate = !smoke && !captures && !preview;
    if (evaluate) {
        useTestViewport = app.platformName() == QStringLiteral("minimal");
        benchmark.unattended = useTestViewport;
        setDiagnosticSystem(platform::processDiagnosticSystem());
        if (parser.isSet("book") || !benchmark.prepare(home)) {
            qCritical("Cannot prepare the Kindle benchmark");
            return 2;
        }
        profile = benchmark.directory + "/profile";
        library = benchmark.directory + "/kobalt-eval";
        if (app.platformName() == QStringLiteral("kindle")) {
            // Record only the model code used by check-model.sh, never the serial.
            QFile id("/proc/usid");
            if (id.open(QIODevice::ReadOnly)) {
                const auto serial = id.readLine(32).trimmed();
                if (serial.size() == 16)
                    benchmark.header["model"] = QString::fromLatin1(
                            serial.startsWith('B') || serial.startsWith('9') ? serial.mid(2, 2)
                                                                             : serial.mid(3, 3));
            }
            QFile version("/etc/prettyversion.txt");
            if (!version.exists())
                version.setFileName("/etc/version.txt");
            if (version.open(QIODevice::ReadOnly))
                benchmark.header["firmware"] = QString::fromLatin1(version.readLine(256).trimmed());
        }
    }
#endif
    if (!QDir().mkpath(profile)) {
        qCritical() << "Cannot create profile" << profile;
        return 2;
    }
    // The launcher closes the reader before exporting USB storage.
    AssetBundle assets(parser.value("assets"), QStringLiteral(KOBALT_VERSION),
                       AssetBundle::Verification::UntilInvalidated);
    if (!assets.available() || !ui::initializeInterfaceFonts(assets)) {
        qCritical() << "Kobalt bundled assets are unavailable" << assets.root();
        return 2;
    }
    readerota::Installation running{ QDir(home), build, build, {}, readerota::Target::Kindle };
    QUrl feed;
    bool updated = false;
#ifndef KOBALT_DEVICE_EVAL
    if (qEnvironmentVariableIsSet("KOBALT_KINDLE_HOME") && profile == running.profile()) {
        // The supervisor preflighted this runtime and supplies its asset directory.
        QDir bundle(parser.value("assets"));
        if (!bundle.cdUp())
            return 2;
        if (bundle != running.home) {
            running.slot = bundle.dirName();
            if ((running.slot != "a" && running.slot != "b") || !bundle.cdUp()
                || !bundle.dirName().startsWith(".ota-"))
                return 2;
            running.base = bundle.dirName().mid(5).toInt();
            if (running.base <= 0 || running.base >= build || !bundle.cdUp()
                || bundle != running.home)
                return 2;
        }
#  ifdef KOBALT_READER_UPDATE_URL
        if (qgetenv("KOBALT_KINDLE_OTA") == "kindle-v1")
            feed = QUrl(QStringLiteral(KOBALT_READER_UPDATE_URL));
#  endif
        if (!readerota::readyForProfile(running, feed, updated))
            return 2;
    }
#endif
    const auto *screen =
            app.platformName() == QStringLiteral("kindle") ? app.primaryScreen() : nullptr;
    const int panelPpi = screen ? qRound(screen->physicalDotsPerInch()) : 300;
    readingPpi.store(panelPpi);
    ui::setDensity(panelPpi);
    const auto interfaceFont = ui::interfaceFont();
    app.setFont(interfaceFont);
    initializeDiagnostics(profile + "/diagnostics");
    const storage::Paths paths{ profile + "/config" };
    if (!QDir().mkpath(paths.directory)) {
        qCritical() << "Cannot create settings directory" << paths.directory;
        return 2;
    }
    if (QDir(paths.directory).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty()) {
        // Seed only a new profile. Existing reader settings and legacy book
        // preferences keep their current behavior.
        const QJsonObject defaults{ { sleep::preferenceKey, sleep::value(sleep::Mode::Cover) } };
        if (!storage::writePreferences(paths.preferences(), defaults)) {
            qCritical() << "Cannot save initial Kindle settings";
            return 2;
        }
    }
    const auto dictionaries = kindle::userDictionaries(paths.directory);
    mainthread::blocking("Create Kindle dictionary directory");
    if (!QDir().mkpath(dictionaries))
        qWarning() << "Cannot create Kindle dictionary directory" << dictionaries;
    auto fonts = engineFontInputs(assets, {}, profile + "/fonts");
    fonts.sources.sideloadDirectories.append(QStringLiteral("/mnt/us/fonts"));
    auto placeholder = interfaceFont.family();
    if (placeholder.isEmpty())
        placeholder = placeholderFontFamily(assets, fallbackCopies.emplace());
    kindle::Window window(paths, std::move(fonts), placeholder, library, running, feed);
    TerminationHandler termination;
    if (!termination.install(window)) {
        qCritical() << "Cannot install graceful termination handler";
        return 2;
    }
    window.resize(1236, 1648);
    if (preview) {
        window.setPreview(true);
        window.setWindowTitle(QStringLiteral("Kobalt Kindle Preview"));
        const auto bounds = app.primaryScreen()->availableGeometry().size() * .85;
        const auto scale = qMin(1.0, qMin(bounds.width() / 618.0, bounds.height() / 824.0));
        window.resize(qRound(618 * scale), qRound(824 * scale));
        window.show();
    } else if (useTestViewport) {
        // The minimal plugin reports a small dummy screen. Keep the PW5
        // viewport so the smoke check exercises the device's book layout.
        window.show();
    } else {
        if (app.primaryScreen())
            window.resize(app.primaryScreen()->geometry().size());
        window.showFullScreen();
    }
#ifndef KOBALT_KINDLE_NATIVE_TESTING
    if (QGuiApplication::platformName() == QStringLiteral("kindle"))
        window.startDeviceLifecycle();
#endif
    const auto book = QFileInfo(parser.value("book")).absoluteFilePath();
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    if (captures)
        kindle::captureScreens(window, book,
                               QFileInfo(parser.value("screenshots")).absoluteFilePath());
#endif
    if (smoke) {
        // Check before the event loop can start a deferred scan.
        auto *empty = window.findChild<QWidget *>("libraryEmpty");
        if (empty && empty->isVisible()) {
            qCritical() << "Kindle Library showed an empty shelf before scanning";
            return 1;
        }
#ifdef KOBALT_KINDLE_NATIVE_TESTING
        const auto host = kindle::readerServices(kindle::makeDevice(), paths.directory);
        kindle::checkFolderDictionary(window, profile, host.integrations);
        if (!host.integrations.kosyncSleepWake || !host.integrations.kosyncWifiControl
            || !host.integrations.syncNetwork || !host.integrations.syncNetwork()
            || !host.integrations.dictionaryWifiFallback) {
            qCritical() << "Kindle KOSync schedule or network service is missing";
            return 1;
        }
#endif
        const AboutPage about;
        const auto *platform = about.findChild<QLabel *>("aboutPlatform");
        const auto expected =
                strings::get("about.platform").arg(QT_VERSION >> 16).arg(QStringLiteral("Kindle"));
        if (!platform || platform->text() != expected) {
            qCritical() << "Kindle About platform label is incorrect:"
                        << (platform ? platform->text() : QString());
            return 1;
        }

        // Exercise the real reader controller and its saved checkpoint.
        // The outer timeout closes through the same draining path as Exit.
        struct SmokeState
        {
            int stage = 0;
            QString position, initialPosition;
            QByteArray initialImage, turnedImage;
            bool failed = false;
#ifdef KOBALT_KINDLE_NATIVE_TESTING
            bool rotationChecked = false, retirementChecked = false, checkingRescan = false;
#endif
        };

        auto state = std::make_shared<SmokeState>();
        auto fail = [&window, state](const QString &message) {
            if (state->failed)
                return;
            state->failed = true;
            qCritical().noquote() << "Kindle smoke failed:" << message;
            if (window.idle())
                QCoreApplication::exit(1);
            else
                window.closeBook();
        };
        QObject::connect(&window, &kindle::Window::bookFailed, &window, fail);
        auto *poll = new QTimer(&window);
        poll->setInterval(200);
        QObject::connect(&window, &kindle::Window::bookOpened, &window, [&window, state, poll] {
#ifdef KOBALT_KINDLE_NATIVE_TESTING
            if (state->checkingRescan)
                return;
#endif
            window.readerWindow()->checkpoint();
            state->stage = state->stage == 2 ? 3 : 1;
            poll->start();
        });
        QObject::connect(poll, &QTimer::timeout, &window, [&window, state, poll, book, fail, preview] {
            if (state->failed || !window.readerWindow())
                return;
            auto *reader = window.readerWindow();
            // Presentation readiness includes completed layout, viewport size
            // and image-resource loading. Do not compare an intermediate frame.
            if (!reader->readyForPresentation())
                return;
            QSize expectedPixels(1236, 1648);
#ifdef KOBALT_KINDLE_NATIVE_TESTING
            if (state->rotationChecked)
                expectedPixels.transpose();
#endif
            if (preview && reader->size() != expectedPixels) {
                fail(QStringLiteral("Scaled preview changed the PW5 reader layout dimensions"));
                return;
            }
            auto *page = reader->refreshPage();
            if (!page) {
                fail(QStringLiteral("Reader page is unavailable"));
                return;
            }
#ifdef KOBALT_KINDLE_NATIVE_TESTING
            if (!state->rotationChecked) {
                poll->stop();
                if (!kindle::checkReaderRotation(window, *page)) {
                    fail(QStringLiteral("Reader Layout rotation failed"));
                    return;
                }
                state->rotationChecked = true;
                poll->start();
                return;
            }
#endif
            const auto imageHash = pageImageHash(page->bodyImage());
            if (imageHash.isEmpty())
                return;
            reader->checkpoint();
            const auto saved = window.savedState(book);
            const auto position = saved.value("position").toString();
            if (position.isEmpty())
                return;
            if (state->stage == 1) {
                if (state->initialImage.isEmpty()) {
                    state->initialPosition = position;
                    state->initialImage = imageHash;
                } else if (position != state->initialPosition && imageHash != state->initialImage) {
                    state->position = position;
                    state->turnedImage = imageHash;
                    state->stage = 2;
                    poll->stop();
                    window.closeBook();
                }
                // Neighbour preparation can still be busy when opened fires.
                // Retry the input until a completed frame advances the page.
                if (state->stage == 1) {
                    QKeyEvent turn(QEvent::KeyPress, Qt::Key_PageDown, Qt::NoModifier);
                    QCoreApplication::sendEvent(window.windowHandle(), &turn);
                }
            } else if (state->stage == 3) {
#ifdef KOBALT_KINDLE_NATIVE_TESTING
                if (qEnvironmentVariableIsSet("KOBALT_KINDLE_MIGRATION_CHECK")
                    && !saved.value("kindle_migration_probe")
                                .toObject()
                                .value("preserve")
                                .toBool()) {
                    fail(QStringLiteral("SQLite migration lost the optional book-state field"));
                    return;
                }
#endif
                if (position != state->position) {
                    fail(QStringLiteral("Reopened book did not restore the saved position"));
                    return;
                }
                if (imageHash != state->turnedImage) {
                    fail(QStringLiteral("Reopened book did not restore the rendered page image"));
                    return;
                }
#ifdef KOBALT_KINDLE_NATIVE_TESTING
                poll->stop();
                if (!kindle::checkReaderInput(window)) {
                    fail(QStringLiteral("Reader pointer input regression"));
                    return;
                }
#endif
#ifdef KOBALT_KINDLE_NATIVE_TESTING
                QObject::connect(reader, &QObject::destroyed, &window, [&window, state, fail] {
                    // Resource cleanup can outlive the reader. Keep that real
                    // queue pending until the GUI checks the retained frame.
                    auto gate = std::make_shared<QSemaphore>();
                    QMetaObject::invokeMethod(
                            engineWorker(), [gate] { gate->tryAcquire(1, 2000); },
                            Qt::QueuedConnection);
                    QTimer::singleShot(0, &window, [&window, state, fail, gate] {
                        const auto frame = window.grab().toImage();
                        bool ink = false;
                        for (int y = 0; y < frame.height() && !ink; y += 4)
                            for (int x = 0; x < frame.width(); x += 4)
                                if (qGray(frame.pixel(x, y)) < 128) {
                                    ink = true;
                                    break;
                                }
                        state->retirementChecked = true;
                        gate->release();
                        if (!ink)
                            fail(QStringLiteral(
                                    "Reader deletion exposed a blank host before Library recovery"));
                    });
                });
#endif
                state->stage = 4;
                poll->stop();
                window.closeBook();
            }
        });
        QObject::connect(&window, &kindle::Window::bookClosed, &window, [&window, state, book, fail] {
            if (state->failed) {
                QCoreApplication::exit(1);
            } else if (state->stage == 2) {
                if (!window.libraryContains(book)) {
                    fail(QStringLiteral("Opened book is missing from the library"));
                    return;
                }
#ifdef KOBALT_KINDLE_NATIVE_TESTING
                // The rescan check drives its own opening and close. Then
                // verify the original book still restores the same page.
                if (state->checkingRescan)
                    return;
                state->checkingRescan = true;
                if (!kindle::checkLibraryRescan(window, book)) {
                    fail(QStringLiteral("Library rescan regression"));
                    return;
                }
                state->checkingRescan = false;
#endif
                QTimer::singleShot(0, &window, [&window, book] { window.openBook(book); });
            } else if (state->stage == 4) {
#ifdef KOBALT_KINDLE_NATIVE_TESTING
                if (!state->retirementChecked) {
                    fail(QStringLiteral("Reader retirement frame was not checked"));
                    return;
                }
                if (!kindle::checkLibraryInput(window)) {
                    fail(QStringLiteral("Library pointer input regression"));
                    return;
                }
                if (!kindle::checkLibrarySleep(window, book)) {
                    fail(QStringLiteral("Library sleep screen regression"));
                    return;
                }
                if (!kindle::requestLibraryExit(window)) {
                    fail(QStringLiteral("Library Exit Kobalt command is unavailable"));
                    return;
                }
#else
                window.close();
#endif
                qInfo() << "Kindle smoke passed: library, EPUB, changed page pixels, checkpoint, restored page pixels, close";
            }
        });
        QTimer::singleShot(60000, &window, [fail] { fail(QStringLiteral("60 second timeout")); });
    }
    const auto runDir = qEnvironmentVariable("KOBALT_KINDLE_RUN_DIR");
    const auto resumeFile = QDir(runDir).filePath("restart-book");
    if (parser.isSet("book") && !captures) {
        if (updated)
            window.announceUpdate(book);
        QTimer::singleShot(0, &window, [&window, book] { window.openBook(book); });
    } else if (qgetenv("KOBALT_KINDLE_RESTART") == "resume") {
        if (!runDir.isEmpty())
            window.resumeAfterUpdate(resumeFile, updated);
    } else if (updated) {
        window.announceUpdate({});
    }
#ifdef KOBALT_DEVICE_EVAL
    if (evaluate)
        window.startBenchmark(benchmark, paths.directory);
#endif
    const int result = app.exec();
    if (result)
        return result;
    // Publish only after the normal close has drained the book. The
    // supervisor owns this private directory and removes it on exit.
    if (window.restarting() && !runDir.isEmpty()) {
        mainthread::blocking("Write Kindle update handoff");
        QSaveFile file(resumeFile);
        const auto path = QFile::encodeName(window.restartBook());
        if (file.open(QFile::WriteOnly) && file.write(path) == path.size() && file.commit())
            return 75;
        qWarning() << "Could not request Kindle update restart";
        return 1;
    }
    return window.deviceFailed() ? 1 : 0;
}
