#include "frame_handoff.h"
#ifdef KOBALT_DEVICE_EVAL
#  include "tools/scenario/device.h"
#  include "tools/scenario/sync_server.h"
#endif
#include "exit_request.h"
#include "launch_frame.h"
#include "tap_trace.h"
#include <time.h>
#include "home_progress.h"
#include "home_return.h"
#include "instance_lock.h"
#include "integration.h"
#include "launcher.h"
#include "associations.h"
#include "network.h"
#include "book_transfer.h"
#include "hosts/shared/updates/ota.h"
#include "hosts/shared/updates/success.h"
#include "build_info.h"
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <cerrno>
#include <cstring>
#include "orientation.h"
#include "page_keys.h"
#include "positions.h"
#include "sleep_art.h"
#include "power_logo.h"
#include "services.h"
#include "platform/api/reader_refresh.h"
#include "platform/posix/diagnostics.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/library_progress.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "hosts/shared/start_screen.h"
#include "app/library/library_view.h"
#include "app/reader_refresh_page.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "engine/engine_activity.h"
#include "engine/engine_worker.h"
#include "library/library_store.h"
#include "library/scanner.h"
#include "support/reading_density.h"
#include "support/diagnostics.h"
#include "support/document_title.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include "storage/record_writer.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "app/messages/recovery_message.h"
#include <inkview.h>
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QTextEdit>
#include <QElapsedTimer>
#include <QUrl>
#include <QScreen>
#include <QSaveFile>
#include <QStyleHints>
#include <QTimer>
#include <QThread>
#include <QWindow>
#include <future>
#include <utility>

namespace {
// The PocketBook sysroot predates the libc name for Linux CLOCK_BOOTTIME.
#ifdef CLOCK_BOOTTIME
constexpr clockid_t bootClock = CLOCK_BOOTTIME;
#else
constexpr clockid_t bootClock = 7;
#endif

double clockMs(clockid_t clock)
{
    timespec stamp{};
    return clock_gettime(clock, &stamp) == 0 ? stamp.tv_sec * 1000.0 + stamp.tv_nsec / 1e6 : -1;
}
} // namespace

namespace kobalt::pocketbook {
namespace {
bool prepareLaunchFrame(LaunchFrame mode)
{
    auto *input = qApp->property("kobalt.inkviewInput").value<QObject *>();
    if (!input)
        return false;
    QImage frame(qApp->primaryScreen()->size(), QImage::Format_Grayscale8);
    if (frame.isNull())
        return false;
    QPainter painter(&frame);
    paintLaunchFrame(painter, frame.rect(), mode);
    painter.end();
    return QMetaObject::invokeMethod(input, "launchFrame", Qt::DirectConnection,
                                     Q_ARG(QImage, frame),
                                     Q_ARG(bool, mode == LaunchFrame::Starting));
}
} // namespace

class Window final : public QStackedWidget
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder, QString books,
           bool launchedForBook, bool restarting, bool offerIntegration,
           const readerota::Installation &running, const QUrl &feed)
        : external(launchedForBook),
          preferencesPath(paths.preferences()),
          bookFolder(std::move(books)),
          check(readerota::updater(
                  this, running, feed, network,
                  [this] {
                      if (auto *reader = controller.window())
                          return reader->palette();
                      return start->palette();
                  },
                  [this](int build, std::function<void()> cancel) {
                      if (!closing) {
                          cancelUpdate = std::move(cancel);
                          stagedUpdate = build;
                          tryUpdate();
                      }
                  })),
          sensor(OrientationSensor::create(this)),
          controller(
                  paths, std::move(fonts), std::move(placeholder),
                  [this, profile = paths.directory] {
                      auto host = services(profile);
                      host.lifecycle.monotonicMilliseconds = [] {
                          return qint64(clockMs(bootClock));
                      };
                      host.integrations.checkForUpdate = check;
                      host.integrations.updateWifiConnected = [] { return network()->connected(); };
#ifdef KOBALT_DEVICE_EVAL
                      scenario::useSyncServer(host);
#endif
                      host.display.parent = canvas->content;
                      host.integrations.showKobaltLibrary = [this] { return libraryEnabled; };
                      host.integrations.setShowKobaltLibrary =
                              [this](bool on, std::function<void(bool)> done) {
                                  setLibraryVisible(on, std::move(done));
                              };
                      host.lifecycle.exitCancelled = [this] {
                          // Keep Reading after a failed switch returns to the original
                          // book. Do not retry a rejected reload of that same book.
                          if (!closing && controller.reading()) {
                              auto *reader = controller.window();
                              if (nextHomeBook != opened
                                  && (reader->homePositionPending || !nextHomeBook.isEmpty())) {
                                  resumeBook();
                                  return;
                              }
                              reader->homePositionPending = false;
                          }
                          delete replacementSplash.data();
                          nextHomeBook.clear();
                          homeReturn.activate();
                      };
#ifndef KOBALT_DEVICE_EVAL
                      host.lifecycle.publishProgress =
                              [this](int page, int pages, bool finished, const QString &position,
                                     ReaderLifecycle::Acknowledge acknowledge) {
                                  // The interactive shutdown publishes its final progress only
                                  // after saving. Discarding a failed save skips this callback.
                                  if (closing && restart.build)
                                      restart.saved = true;
                                  saveHomeProgress(page, pages, finished, position,
                                                   std::move(acknowledge));
                              };
#endif
                      return host;
                  },
                  [this](Qt::ScreenOrientation value) {
                      if (auto *handle = windowHandle())
                          handle->reportContentOrientationChange(value);
                  },
                  sensor, {}, {}, nullptr,
                  launchedForBook ? ReaderLifecycleController::Startup::OpeningBook
                                  : ReaderLifecycleController::Startup::Idle),
          store(paths.directory,
                std::make_shared<library::LocalSource>(
                        library::LocalSource::Options{ {}, QStringLiteral(SDCARDDIR) }))
    {
        interactionTimer.setSingleShot(true);
        interactionTimer.setInterval(2000);
        connect(&interactionTimer, &QTimer::timeout, this, [this] {
            pbtrace::mark("interaction-idle");
            updateSleepMode();
        });
        if (auto *input = qApp->property("kobalt.inkviewInput").value<QObject *>())
            connect(input, SIGNAL(beforeFirmwarePoll()), this, SLOT(updateWorkHold()));
        // Earlier packages installed firmware logo overrides. Relinquish them
        // once on upgrade, even if the user opens only the application tile.
        artworkWrites.tryPost([backup = paths.directory + "/native-artwork/"] {
            const auto lock = restoreFirmwareArtwork(
                    QStringLiteral(USERDATA "/resources/Line/taskmgr_lock_background.bmp"),
                    backup + "lock");
            if (lock == ArtworkResult::Changed && get_keylock() == 0) {
                const int task = FindTaskByAppName("taskmgr.app");
                if (task > 0)
                    SendEventTo(task, EVT_CONFIGCHANGED, 0, 0);
            }
            return restorePowerLogo(backup + "off-selection")
                    && restoreFirmwareArtwork(QStringLiteral(USEROFFLOGOPATH "/Kobalt.bmp"),
                                              backup + "off")
                    != ArtworkResult::Failed
                    && lock != ArtworkResult::Failed;
        });
        controller.setUserDictionaryDirectory(userDictionaries(paths.directory));
        controller.setDocumentCacheDirectory(paths.documentCache());
        // The firmware can suspend while the reading page stays visible.
        controller.setReadingClock([] { return qint64(clockMs(bootClock)); });
        qApp->installEventFilter(this);
        platform::setReaderRefreshWindow(this);
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationHidden || state == Qt::ApplicationSuspended) {
                        // PocketBook may background us for its own connection dialog.
                        if (transfer.active()
                            && (!transfer.prompting() || state == Qt::ApplicationSuspended
                                || get_keylock() > 0))
                            transfer.finish();
                        interactionTimer.stop();
                        if (auto *handle = windowHandle())
                            handle->setProperty(kobalt::pocketbook::handoff::requested, {});
                    }
                    if (auto *reader = controller.window()) {
                        if (state == Qt::ApplicationHidden) {
                            if (get_keylock() > 0 && !reader->asleep())
                                reader->sleepReader(true);
                            else if (controller.reading() && !reader->asleep() && !closing
                                     && !homeReturn.parked()) {
                                ++launch;
                                homeReturn.activate();
                                reader->checkpointForBackground([](bool) { });
                                backgrounded = true;
                            } else if (!reader->asleep())
                                reader->checkpoint();
                        } else if (state == Qt::ApplicationActive && reader->asleep()) {
                            reader->prepareWake();
                            reader->wakeReader();
                        }
                    }
                    if (state == Qt::ApplicationHidden && start && start->libraryShown()
                        && get_keylock() > 0)
                        start->library()->prepareForSleep();
                    updateSleepMode();
                    if (state == Qt::ApplicationActive) {
                        refreshTransferState();
                        // The task switcher can foreground Kobalt without a launcher request.
                        if (!closing && controller.reading() && !nextHomeBook.isEmpty())
                            closeForReplacement();
                        else if (!closing && controller.reading()
                                 && (backgrounded || homeReturn.parked()))
                            resumeBook();
                        else if (!closing && controller.idle() && homeReturn.parked())
                            resumeApplication();
                        if (sensor)
                            emit sensor->foregrounded();
                        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
                    }
                });
        auto host = services(paths.directory);
        using InitialPage = shell::StartScreen::InitialPage;
        start = new shell::StartScreen(host.display.presentation, store, {}, this, bookFolder,
                                       QGraphicsItem::NoCache, {},
                                       external ? InitialPage::Book : InitialPage::Library);
        if (check)
            start->setUpdates(check);
        start->setLibraryExitAction([this] { returnHome(); }, [this] { showIntegration(true); },
                                    shell::StartScreen::Destination::Home);
        start->setKeyboardFactory(host.integrations.keyboard);
        start->setTransferAction({ [this](QWidget *owner) { return transferBooks(owner); },
                                   [this] { return transferReason(); } });
        transfer.stopped = [this](bool books) {
            updateSleepMode();
            if (shutdownPending) {
                shutdownPending = false;
                controller.closeForShutdown();
                return;
            }
            if (closing) {
                close();
                return;
            }
            if (!transfer.active() && launcher && currentWidget() == launcher)
                launcher->setFocus();
            if (books) {
                // Home can stop the receiver before the user opens PocketBook Library.
                requestBookScan(bookFolder + "/Kobalt");
                pendingBooks = true;
            }
            refreshTransferState();
        };
        const auto preferences = controller.preferences();
        libraryEnabled = preferences.value("pocketbook_standalone_mode").toBool();
#ifdef KOBALT_DEVICE_EVAL
        libraryEnabled = true;
#endif
        start->applyLibraryTheme(preferences, controller.fontInputs(), host.display.colorSchemes);
        canvas = new shell::WidgetCanvas(this, QGraphicsItem::NoCache);
        // Keep one proxy and one page. The controller can prepare and reuse
        // the controls here without reparenting them when a book opens.
        canvas->setContent(new QWidget);
        addWidget(start);
        addWidget(canvas);
        canvas->framePainted = [this](const QRegion &) {
            if (auto *reader = controller.window()) {
                const auto refresh = platform::takeReaderRefresh(reader);
                if (auto *handle = windowHandle()) {
                    const bool color = qApp->property("kobalt.colorDisplay").toBool();
                    const bool turning = !closing && !reader->asleep() && currentWidget() == canvas
                            && !QApplication::activeModalWidget() && refresh.pageTurn
                            && !refresh.clean;
                    QRect body;
                    if (turning && color) {
                        if (auto *page = reader->refreshPage()) {
                            body = page->rect().adjusted(0, page->topHeight(), 0,
                                                         -page->bottomHeight());
                            body.translate(page->mapTo(canvas->content, QPoint()));
                        }
                    }
                    handle->setProperty("kobalt.pageTurnBody", body);
                    const bool eligible = turning && !refresh.strongPageTurn
                            && !platform::pageRefreshContent(reader).needsFullUpdate(reader->rect(),
                                                                                     color);
                    handle->setProperty("kobalt.pageTurnDirection",
                                        eligible ? refresh.animationDirection : 0);
                }
                if (refresh.clean && windowHandle())
                    windowHandle()->setProperty("kobalt.fullRefresh", true);
            }
        };
        canvas->viewportResized = [this] { fitReader(); };
        connect(start, &shell::StartScreen::bookRequested, this,
                [this](const QString &path) { openBook(path); });
        connect(start, &shell::StartScreen::passageRequested, this, &Window::openBook);
        start->bindOpening(controller, [this] {
            if (controller.idle() && openingBook) {
                // Invalidate the queued progress read and its first-paint callback.
                homeProgress.reset();
                finishOpening();
                if (!homeReturn.toLibrary(libraryEnabled || tryingLibrary))
                    homeReturn.request();
            }
            controller.close();
        });
        connect(start, &shell::StartScreen::removeBookRequested, &store,
                &library::Store::removeBook);
        connect(start, &shell::StartScreen::markUnreadRequested, this, [this](const QString &key) {
            if (controller.resetBook(key))
                store.setMark(key, library::Book::Mark::Unread);
        });
        connect(&controller, &ReaderLifecycleController::retiring, this, [this] {
            ++launch;
            backgrounded = false;
            // A launch during the reader's save already chose Applications.
            if (!homeReturn.toLibrary(libraryEnabled || tryingLibrary) && !closing && !failed
                && nextHomeBook.isEmpty())
                homeReturn.request();
            // The e-ink panel already has the last frame. Do not copy it or
            // flush an empty canvas between two books.
            if ((controller.switchingBooks() || !nextHomeBook.isEmpty())
                && currentWidget() == canvas)
                holdFrame();
            trialPage.clear();
            endMenuTrial();
            finishOpening();
        });
        connect(start, &shell::StartScreen::openingPresented, this, &Window::releaseFrame);
        connect(&controller, &ReaderLifecycleController::opened, this, [this] {
            if (external)
                store.setRecentSource(homeProgress->recentSource(store.profileDirectory(),
                                                                 QStringLiteral("/mnt/ext1"),
                                                                 QStringLiteral(SDCARDDIR)));
            controller.enableRecentBooks(store);
            auto *reader = controller.window();
            opened = controller.path();
            homeReturn.setOrigin(HomeReturn::Origin::Reader);
            reader->returnHome = [this] {
                if (tryingLibrary)
                    controller.window()->close();
                else
                    backgroundBook();
            };
            markCurrentBook(opened, true);
            // A firmware launch can also have a tile in Kobalt Library.
            store.setOpened(opened);
            const auto title = documentTitle(opened).toUtf8();
            SetSubtaskInfo(GetCurrentTask(), 0, title.constData(),
                           QFile::encodeName(opened).constData());
            if (menuComparison)
                trialPage = reader->refreshPage();
            // Reader construction registered its own widget. The canvas now
            // paints that widget into this host's native backing store.
            platform::setReaderRefreshWindow(this);
            setCurrentWidget(canvas);
            fitReader();
            reader->show();
            releaseFrame();
            start->releaseOpening();
            finishOpening();
        });
        connect(&controller, &ReaderLifecycleController::closed, this,
                [this, color = host.display.colorSchemes] {
                    const auto recent = controller.takeRecentBook(store);
                    start->releaseOpening();
                    if ((recent.isEmpty() && nextHomeBook.isEmpty()) || closing)
                        releaseFrame();
                    // A normal close clears the firmware boot target, including when
                    // a selected recent book disappeared during the save. A system
                    // shutdown leaves the boot decision to PocketBook.
                    if (!closing && !opened.isEmpty())
                        markCurrentBook(opened, false);
                    const bool reopening = !opened.isEmpty() && opened == nextHomeBook;
                    if (store.index().books.contains(opened))
                        shell::recordLibraryProgress(controller, store, opened);
                    else
                        opened.clear();
                    homeProgress.reset();
                    backPending = false;
                    if (closing) {
                        close();
                        return;
                    }
                    if (!nextHomeBook.isEmpty() && !reopening) {
                        releaseFrame();
                        openExternalBook(std::exchange(nextHomeBook, {}));
                        return;
                    }
                    // A retry keeps its catalogue, just like a Recent switch.
                    if (reopening || !recent.isEmpty()) {
                        if (!external)
                            start->applyLibraryTheme(controller.preferences(),
                                                     controller.fontInputs(), color);
                        const auto path = reopening ? std::exchange(nextHomeBook, {}) : recent;
                        beginBook(path, {}, {}, HomeReturn::Origin::Reader);
                        return;
                    }
                    SetSubtaskInfo(GetCurrentTask(), 0, "Kobalt", "N/A");
                    if (external)
                        store.setRecentSource({});
                    if (failed)
                        return;
                    if (homeReturn.pending()) {
                        finishHomeReturn();
                        return;
                    }
                    if (external) {
                        resumeApplication();
                        return;
                    }
                    start->applyLibraryTheme(controller.preferences(), controller.fontInputs(),
                                             color);
                    start->showLibrary();
                    controller.prepareReaderControls(contentsRect().size());
                    setCurrentWidget(start);
                });
        connect(&controller, &ReaderLifecycleController::failed, this,
                [this](const QString &error) {
                    failed = true;
                    releaseFrame();
                    if (!homeReturn.toLibrary(libraryEnabled || tryingLibrary)) {
                        showError(error);
                        return;
                    }
                    if (external) {
                        store.setRecentSource({});
                        resumeApplication();
                    }
                    setCurrentWidget(start);
                    start->showLibraryError(error);
                });
        if (offerIntegration && !preferences.contains("pocketbook_standalone_mode"))
            showIntegration(false);
        else if (!external)
            showApplication(restarting);
    }

#ifdef KOBALT_DEVICE_EVAL
    void startBenchmark(scenario::DeviceRun &run, const QString &config)
    {
        run.header["target"] = "pocketbook";
        run.header["model"] = QString::fromUtf8(GetDeviceModel());
        run.header["firmware"] = QString::fromUtf8(GetSoftwareVersion());
        run.start(*this, controller, *canvas, services(config),
                  [this](const QString &path) { openBook(path); });
    }
#endif

    void announceUpdate(const QString &book)
    {
        if (store.available())
            readerota::announceUpdate(this, controller, start, book);
    }

    void showError(const QString &message)
    {
        auto *notice = new ui::NoticeModal(this, { message, strings::get("opening.failed"), {} },
                                           { strings::get("reader.exit"), "pocketbookExit" });
        connect(notice->primaryButton(), &QPushButton::clicked, this, [this] { close(); });
        showMessage(notice);
    }

    void showMessage(ui::ModalOverlay *message)
    {
        message->dismissed = [this] { close(); };
        // This window has no theme of its own.
        ui::applyReaderPalette(message, start->palette());
        addWidget(message);
        setCurrentWidget(message);
    }

    ~Window() override
    {
        workActive = false;
        interactionTimer.stop();
        trialPage.clear();
        endMenuTrial();
        if (auto *handle = windowHandle())
            handle->setProperty(kobalt::pocketbook::handoff::requested, {});
        finishOpening();
        qApp->removeEventFilter(this);
        platform::setReaderRefreshWindow(nullptr);
        // StartScreen releases its callbacks while the library store still exists.
        delete start;
    }

    struct Restart
    {
        int build = 0;
        QString book;
        bool external = false;
        bool saved = false;
    };

    Restart completedUpdate() const
    {
        return closedForUpdate && restart.saved && controller.idle() && !pendingWrites ? restart
                                                                                       : Restart{};
    }

    bool isClosing() const { return closing || finishingSettings; }

    bool activateFromLauncher()
    {
        if (closing)
            return false;
        // Applications can race a new book launch. Bring the current task
        // forward without cancelling an opening or its save prompt.
        if (!transfer.active() && controller.idle() && !openingBook && !(external && failed))
            resumeApplication();
        else if (controller.reading() && nextHomeBook.isEmpty()
                 && !controller.window()->exitPending())
            resumeBook();
        else if (external)
            homeReturn.launchDuringRead(controller.window() && controller.window()->exitPending());
        SetActiveTask(GetCurrentTask(), 0);
        return true;
    }

    bool openFromHome(const QString &path)
    {
        if (closing || !QDir::isAbsolutePath(path)
            || !HomeProgress::supportsFileName(QFileInfo(path).fileName()))
            return false;
        if (transfer.active())
            transfer.finish();
        if (controller.idle()) {
            start->finishSettingsForOpen([this, path](bool ok) {
                if (!ok || closing)
                    return;
                // A Recent switch may still be reading the next book's progress.
                releaseFrame();
                openExternalBook(path);
            });
            SetActiveTask(GetCurrentTask(), 0);
            return true;
        }
        if (controller.reading() && !controller.window()->exitPending() && opened == path)
            resumeBook();
        else {
            if (controller.reading() && opened != path && !controller.window()->exitPending()
                && !replacementSplash) {
                auto *splash = new ReplacementSplash(controller.window()->refreshPage());
                replacementSplash = splash;
                if (qApp->applicationState() != Qt::ApplicationActive)
                    prepareLaunchFrame(splash->frame());
            }
            replaceBook(path);
        }
        SetActiveTask(GetCurrentTask(), 0);
        return true;
    }

    void replaceBook(const QString &path)
    {
        ++launch;
        backgrounded = false;
        homeReturn.activate();
        nextHomeBook = path;
        if (!controller.reading())
            controller.close();
        else if (qApp->applicationState() == Qt::ApplicationActive)
            closeForReplacement();
    }

    void closeForReplacement()
    {
        // InkView can deliver the file before it activates the task. The
        // reader cannot finish an interactive close or ask for a retry while hidden.
        if (!controller.window()->exitPending())
            controller.window()->close();
    }

    static QString currentProfile()
    {
        const char *name = GetCurrentProfile();
        return name && *name ? QString::fromUtf8(name) : QStringLiteral("default");
    }

    void resumeBook()
    {
        store.nativeRecentBooksChanged();
        delete replacementSplash.data();
        nextHomeBook.clear();
        homeReturn.activate();
        const auto request = ++launch;
        // A forwarded launch can arrive before InkView activates the task.
        // Start the resume check once, when its opening sync can run.
        backgrounded = qApp->applicationState() != Qt::ApplicationActive;
        if (backgrounded)
            return;
        if (!homeProgress)
            return;
        controller.window()->homePositionPending = true;
        // The tap went to the launcher. Give the firmware read the same
        // idle grace as an interaction inside Kobalt.
        interactionTimer.start();
        updateSleepMode();
        // Check behind all earlier Home writes. A later launch, Home, or
        // retirement invalidates this decision even for the same path.
        ++pendingWrites;
        auto result = std::make_shared<HomeProgress::Resume>();
        writes.post(
                [snapshot = homeProgress, profile = currentProfile(), result] {
                    *result = snapshot->checkResume(profile);
                    return result->valid;
                },
                [this, request, result](bool valid) {
                    qt::invoke(
                            this,
                            [this, request, valid, candidate = result->moved] {
                                writeFinished();
                                if (!resumeCurrent(request))
                                    return;
                                if (!valid)
                                    replaceBook(opened);
                                else if (!candidate)
                                    finishResume();
                                else
                                    controller.window()->resumeHostProgress(
                                            candidate->observed(),
                                            [this, request] { return resumeCurrent(request); },
                                            [this, candidate](bool exact) {
                                                if (!exact) {
                                                    replaceBook(opened);
                                                    return;
                                                }
                                                homeProgress = candidate;
                                                finishResume();
                                            });
                            },
                            Qt::QueuedConnection);
                });
    }

    bool resumeCurrent(quint64 request) const
    {
        return !closing && request == launch && controller.reading()
                && !controller.window()->exitPending();
    }

    void finishResume()
    {
        diagnostic("pocketbook-resumed");
        controller.window()->syncOnResume();
        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
    }

    void openBook(const QString &path, const QString &position = {},
                  const QString &fingerprint = {})
    {
        beginBook(path, position, fingerprint,
                  external ? HomeReturn::Origin::PocketBook : HomeReturn::Origin::Library);
    }

    void beginBook(const QString &path, const QString &position, const QString &fingerprint,
                   HomeReturn::Origin origin)
    {
        if (closing || openingBook || !controller.idle() || (!external && homeReturn.parked()))
            return;
        homeReturn.activate();
        homeReturn.setOrigin(origin);
        openingBook = true;
        if (diagnosticsActive())
            openTimer.start();
        updateSleepMode();
        const QString absolute = QFileInfo(path).absoluteFilePath();
        homeProgress = std::make_shared<HomeProgress>("/mnt/ext1/system/explorer-3/explorer-3.db",
                                                      absolute, currentProfile());
        if (!external && !store.index().books.contains(absolute))
            store.addBook(absolute);
        failed = false;
        using Origin = shell::StartScreen::Origin;
        // Only a switch inside Kobalt can rely on the previous frame.
        // Bringing the task back from Home can leave a blank panel.
        start->showOpening(absolute,
                           holdingFrame       ? Origin::HeldFrame
                                   : external ? Origin::Splash
                                              : Origin::Library);
        // Hide any previous notice so its buttons cannot receive a tap while
        // the panel still shows the previous frame.
        setCurrentWidget(start);
        // Queue the read behind the previous book's close, even when the user
        // immediately reopens it from Kobalt's Library.
        ++pendingWrites;
        writes.post(
                [snapshot = homeProgress] {
                    DiagnosticOperation timing("pocketbook-progress-read");
                    return snapshot->capture();
                },
                [this, snapshot = homeProgress, absolute, position, fingerprint](bool) {
                    qt::invoke(
                            this,
                            [this, snapshot, absolute, position, fingerprint] {
                                writeFinished();
                                if (closing || snapshot != homeProgress)
                                    return;
                                const auto observed = snapshot->observed();
                                const auto book = store.index().books.value(absolute);
                                // Explicit Library marks last until the next successful open,
                                // including a launch from PocketBook Home.
                                const bool restart = observed.status == 2
                                        || book.mark != library::Book::Mark::None
                                        || (!external && !observed.valid
                                            && book.status() == library::Status::Finished);
                                const bool epub = HomeProgress::supportsFileName(
                                        QFileInfo(absolute).fileName());
                                controller.setHostProgress(epub ? positionCodec() : PositionCodec{},
                                                           observed);
                                start->whenOpeningReady([this, snapshot, absolute, restart,
                                                         position, fingerprint] {
                                    if (!closing && homeProgress == snapshot)
                                        controller.open(absolute, contentsRect().size(), {},
                                                        restart, position,
                                                        start->openingThumbnail(), fingerprint);
                                });
                            },
                            Qt::QueuedConnection);
                });
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (!layoutRepairPending
            && (event->type() == QEvent::Show || event->type() == QEvent::Resize)) {
            auto *widget = qobject_cast<QWidget *>(object);
            auto *reader = controller.window();
            if (widget && reader && (widget == reader || reader->isAncestorOf(widget)))
                shell::deferChildUpdateRepair(this, layoutRepairPending,
                                              [this] { return controller.window(); });
        }
        if (menuComparison && !closing
            && (event->type() == QEvent::Show || event->type() == QEvent::Hide) && trialPage
            && trialPage->isRefreshToolbar(object)) {
            if (event->type() == QEvent::Show && !menuTrialActive) {
                ++menuTrial;
                menuTrialActive = true;
                pbtrace::mark(menuTrial % 2 ? "menu-idle-control" : "menu-idle-hold", menuTrial);
                updateSleepMode();
            } else if (event->type() == QEvent::Hide) {
                endMenuTrial();
            }
        }
        if (object == windowHandle() && !closing) {
            switch (event->type()) {
            case QEvent::DynamicPropertyChange:
                if (static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()
                    == kobalt::pocketbook::handoff::requested) {
                    const auto ticket = object->property(kobalt::pocketbook::handoff::requested);
                    if (ticket.isValid())
                        interactionTimer.stop();
                    pbtrace::mark("chapter-frame-hold", ticket.toInt());
                    updateSleepMode();
                }
                break;
            case QEvent::TouchBegin:
            case QEvent::TouchUpdate:
            case QEvent::TouchEnd:
            case QEvent::KeyPress:
            case QEvent::KeyRelease: {
                const bool first = !interactionTimer.isActive();
                interactionTimer.start();
                if (first) {
                    pbtrace::mark("interaction-awake");
                    updateSleepMode();
                }
                break;
            }
            default:
                break;
            }
        }
        if (object == windowHandle()
            && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
            const auto *key = static_cast<QKeyEvent *>(event);
            for (auto *child : children()) {
                auto *modal = dynamic_cast<ui::ModalOverlay *>(child);
                if (modal && modal->isVisible() && modal->inputBarrier())
                    return true;
            }
            const int remoteDirection = remotePageDirection(key->key());
            if (remoteDirection && currentWidget() == canvas && controller.reading()
                && !QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
                auto *reader = controller.window();
                // The graphics view owns application focus. The reader tracks its focused editor.
                auto *focus = reader->focusWidget();
                if (!qobject_cast<QLineEdit *>(focus) && !qobject_cast<QTextEdit *>(focus)) {
                    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat() && !closing)
                        reader->physicalPageButton(key->key(), remoteDirection);
                    return true;
                }
            }
            if (key->key() == Qt::Key_PageDown || key->key() == Qt::Key_PageUp) {
                const int direction = key->key() == Qt::Key_PageDown ? 1 : -1;
                pbtrace::mark(event->type() == QEvent::KeyPress ? "qt-page-key-down"
                                                                : "qt-page-key-up",
                              direction);
                const bool pressed = event->type() == QEvent::KeyPress && !key->isAutoRepeat();
                if (currentWidget() == canvas && controller.reading()) {
                    if (pressed && !closing)
                        controller.window()->physicalPageButton(physicalPageKey(direction),
                                                                direction);
                    return true;
                }
                if (currentWidget() == start && start->libraryShown()) {
                    if (pressed && !closing)
                        start->library()->pageButton(direction);
                    return true;
                }
            }
        }
        if (object == qApp && event->type() == QEvent::Close) {
            // USB and firmware exit must drain even a parked document.
            restart = {};
            stagedUpdate = 0;
            readerota::cancelTransfers();
            closing = true;
            if (transfer.active()) {
                shutdownPending = true;
                transfer.finish();
            } else
                controller.closeForShutdown();
            return true;
        }
        return QStackedWidget::eventFilter(object, event);
    }

    void closeEvent(QCloseEvent *event) override
    {
        readerota::cancelTransfers();
        if (transfer.active()) {
            closing = true;
            event->ignore();
            transfer.finish();
            return;
        }
        if (controller.idle() && pendingWrites) {
            closing = true;
            event->ignore();
            return;
        }
        if (controller.idle()) {
            closing = true;
            closedForUpdate = restart.build != 0;
            event->accept();
            return;
        }
        event->ignore();
        if (!std::exchange(closing, true))
            controller.close();
    }

private:
    void fitReader()
    {
        canvas->fitContent();
        if (auto *reader = controller.window())
            reader->resize(canvas->content->size());
    }

    void holdFrame()
    {
        if (!std::exchange(holdingFrame, true))
            setUpdatesEnabled(false);
    }

    void releaseFrame()
    {
        if (std::exchange(holdingFrame, false))
            setUpdatesEnabled(true);
    }

    void openExternalBook(const QString &path)
    {
        tryingLibrary = false;
        external = true;
        finishOpening();
        start->setReaderPreferences(controller.preferences());
        openBook(path);
    }

    void showApplication(bool restarting = false)
    {
        // The launcher cannot start an update. A non-firmware restart resumes
        // the shelf or a book opened there, even when the next launch uses the menu.
        tryingLibrary = restarting && !libraryEnabled;
        if (libraryEnabled || tryingLibrary) {
            showLibrary();
            return;
        }
        if (!launcher) {
            launcher = new Launcher(
                    this, start,
                    [this] {
                        tryingLibrary = true;
                        showLibrary();
                    },
                    [this] { transferBooks(launcher); }, [this] { showIntegration(false); },
                    [this] { close(); });
            addWidget(launcher);
        }
        setCurrentWidget(launcher);
        launcher->setFocus();
    }

    void resumeApplication()
    {
        homeReturn.activate();
        if (external || !libraryEnabled) {
            external = false;
            start->applyLibraryTheme(controller.preferences(), controller.fontInputs(),
                                     qApp->property("kobalt.colorDisplay").toBool());
            showApplication();
        }
    }

    void returnHome()
    {
        if (closing || openingBook || !controller.idle())
            return;
        homeReturn.request();
        finishHomeReturn();
    }

    void backgroundBook()
    {
        if (closing || !controller.reading() || homeReturn.pending()
            || !controller.window()->isEnabled())
            return;
        const auto request = ++launch;
        auto *reader = controller.window();
        backPending = true;
        reader->setEnabled(false);
        reader->checkpointForBackground([this, reader, request](bool saved) {
            if (controller.reading() && controller.window() == reader) {
                backPending = false;
                reader->setEnabled(true);
            }
            if (closing || request != launch || !saved)
                return;
            reader->homePositionPending = true;
            homeReturn.request(true);
            finishHomeReturn();
        });
    }

    void finishHomeReturn()
    {
        if (!homeReturn.take(controller.idle(), pendingWrites, closing,
                             controller.reading() && !controller.window()->exitPending()))
            return;
        interactionTimer.stop();
        updateSleepMode();
        const auto state = qApp->applicationState();
        if (state != Qt::ApplicationHidden && state != Qt::ApplicationSuspended)
            OpenMainMenu();
        if (controller.idle())
            controller.prepareReaderControls(contentsRect().size());
    }

    void markCurrentBook(const QString &path, bool open)
    {
#ifdef KOBALT_DEVICE_EVAL
        // Never set the firmware boot target to the benchmark fixture.
        return;
#endif
        if (!HomeProgress::supportsFileName(QFileInfo(path).fileName()))
            return;
        ++pendingWrites;
        writes.post(
                [bytes = QFile::encodeName(path), open] {
                    mainthread::blocking("PocketBook current book marker");
                    const auto marker = QString::fromLatin1(CURRENTBOOK);
                    if (QFileInfo(marker).isSymLink())
                        return false;
                    if (open) {
                        QSaveFile file(marker);
                        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()
                                && file.commit();
                    }
                    QFile file(marker);
                    if (!file.open(QIODevice::ReadOnly) || file.read(bytes.size() + 1) != bytes)
                        return true;
                    return file.remove();
                },
                [this](bool saved) {
                    qt::invoke(
                            this,
                            [this, saved] {
                                if (!saved)
                                    qInfo("PocketBook current book marker unavailable");
                                writeFinished();
                            },
                            Qt::QueuedConnection);
                });
    }

    void writeFinished()
    {
        --pendingWrites;
        if (closing && controller.idle() && !pendingWrites)
            close();
        else
            finishHomeReturn();
    }

    void saveHomeProgress(int page, int pages, bool finished, const QString &position,
                          ReaderLifecycle::Acknowledge acknowledge)
    {
        if (!homeProgress || !HomeProgress::supportsFileName(QFileInfo(opened).fileName()))
            return;
        ++pendingWrites;
        writes.post(
                [snapshot = homeProgress, page, pages, finished, position,
                 acknowledge = std::move(acknowledge)] {
                    if (!snapshot->save(page, pages, finished, position))
                        return false;
                    if (acknowledge)
                        acknowledge(snapshot->observed());
                    // Physical Home can show the shelf before the checkpoint commits.
                    // Ask it to read the new progress, as PBReader does.
                    mainthread::blocking("PocketBook bookshelf notification");
                    const int shelf = FindTaskByAppName("/ebrmain/bin/bookshelf.app");
                    if (shelf > 0)
                        SendEventTo(shelf, EVT_FSCHANGED, 0, 0);
                    return true;
                },
                [this](bool saved) {
                    qt::invoke(
                            this,
                            [this, saved] {
                                if (!saved)
                                    qInfo("PocketBook library progress unchanged");
                                writeFinished();
                            },
                            Qt::QueuedConnection);
                });
    }

    void finishOpening()
    {
        if (openTimer.isValid()) {
            diagnostic("pocketbook-open",
                       { { "elapsed_ms", openTimer.nsecsElapsed() / 1e6 },
                         { "canvas_shown", currentWidget() == canvas } },
                       false);
            openTimer.invalidate();
        }
        openingBook = false;
        updateSleepMode();
    }

    void endMenuTrial()
    {
        if (std::exchange(menuTrialActive, false)) {
            pbtrace::mark("menu-idle-dismissed", menuTrial);
            updateSleepMode();
        }
    }

    void tryUpdate()
    {
        // Do not steal focus from Home or interrupt an open, switch or sleep.
        if (!stagedUpdate || transfer.active() || isClosing() || openingBook || backPending
            || homeReturn.pending() || homeReturn.parked() || !nextHomeBook.isEmpty()
            || qApp->applicationState() != Qt::ApplicationActive)
            return;
        if (controller.reading()) {
            auto *reader = controller.window();
            if (reader->asleep() || reader->exitPending() || reader->homePositionPending)
                return;
            restart = { std::exchange(stagedUpdate, 0), opened, external, false };
            close();
        } else if (controller.idle()) {
            finishingSettings = true;
            start->finishSettingsForOpen([this](bool saved) {
                finishingSettings = false;
                if (!saved) {
                    stagedUpdate = 0;
                    cancelUpdate();
                    return;
                }
                if (closing || qApp->applicationState() != Qt::ApplicationActive)
                    return;
                restart = { std::exchange(stagedUpdate, 0), {}, false, true };
                close();
            });
        }
    }

    Q_SLOT void updateWorkHold()
    {
        if (stagedUpdate)
            tryUpdate();
        // InkView can suspend inside its next poll. Include recently queued work
        // so the worker can hand one search or pagination batch to the next.
        const bool busy = readerota::transferActive() || store.scanning()
                || !engineActivity().quiescent()
                || engineWorkQuietMilliseconds() < interactionTimer.interval();
        const bool changed = std::exchange(workActive, busy) != busy;
        if (!changed && syncHold == syncNeedsCpu())
            return;
        const auto state = qApp->applicationState();
        if (changed && !busy && !closing && state != Qt::ApplicationHidden
            && state != Qt::ApplicationSuspended)
            interactionTimer.start();
        updateSleepMode();
    }

    bool syncNeedsCpu() const
    {
        if (closing || !controller.reading())
            return false;
        const auto *reader = controller.window();
        // Back must reach its callback even if Qt delivers the timeout late.
        // Hidden readers release the CPU at the elapsed deadline instead.
        return kobalt::pocketbook::syncNeedsCpu(reader->pendingNetworkSync(), reader->asleep(),
                                                qApp->applicationState() == Qt::ApplicationActive,
                                                backPending || reader->pendingOpeningSync());
    }

    void updateSleepMode()
    {
        const bool previousHold = std::exchange(syncHold, syncNeedsCpu());
        // A chapter frame can stay queued in Qt after input has settled.
        const auto state = qApp->applicationState();
        const bool pendingFrame = windowHandle()
                && windowHandle()->property(kobalt::pocketbook::handoff::requested).isValid();
        const bool holdMenu = menuTrialActive && menuTrial % 2 == 0;
        const bool keepAwake = transfer.running() || syncHold
                || (!homeReturn.parked()
                    && (openingBook || workActive || pendingFrame || holdMenu
                        || interactionTimer.isActive())
                    && state != Qt::ApplicationHidden && state != Qt::ApplicationSuspended);
        if (keepAwake && !restoreSleep && GetSleepmode() == 1) {
            iv_sleepmode(0);
            restoreSleep = true;
            pbtrace::mark("sleep-mode-changed", GetSleepmode());
        } else if (!keepAwake && std::exchange(restoreSleep, false)) {
            iv_sleepmode(1);
            pbtrace::mark("sleep-mode-changed", GetSleepmode());
        }
        if (previousHold != syncHold)
            diagnostic("pocketbook-sync-hold",
                       { { "requested", syncHold },
                         { "sleep_mode", GetSleepmode() },
                         { "active", state == Qt::ApplicationActive } },
                       false);
    }

    // Keep the existing key so updates preserve the Applications tile choice.
    static bool saveLibraryPreference(const QString &path, bool visible)
    {
        return storage::updatePreferences(
                path, {}, { { QStringLiteral("pocketbook_standalone_mode"), visible } });
    }

    void setLibraryVisible(bool visible, std::function<void(bool)> done)
    {
        ++pendingWrites;
        writes.post(
                [path = preferencesPath, visible] { return saveLibraryPreference(path, visible); },
                [this, visible, done = std::move(done)](bool saved) {
                    qt::invoke(
                            this,
                            [this, visible, saved, done] {
                                if (saved)
                                    libraryEnabled = visible;
                                done(saved);
                                writeFinished();
                            },
                            Qt::QueuedConnection);
                });
    }

    QString transferReason() const
    {
        if (closing || transfer.active() || openingBook || !controller.idle())
            return strings::get("transfer.checking");
        return {};
    }

    library::TransferDialog *transferBooks(QWidget *owner)
    {
        if (!transferReason().isEmpty())
            return nullptr;
        const auto folder = bookFolder + "/Kobalt";
        auto index = library::transferCatalog(store, bookFolder);
        index.booksDirectory = bookFolder;
        HomeProgress::addTransferCaches(index,
                                        QStringLiteral("/mnt/ext1/system/explorer-3/explorer-3.db"),
                                        store.profileDirectory(), QStringLiteral("/mnt/ext1"));
        auto *view = transfer.show(owner, folder, std::move(index));
        updateSleepMode();
        return view;
    }

    void refreshTransferState()
    {
        if (closing || !start || currentWidget() != start || !start->libraryShown()
            || qApp->applicationState() != Qt::ApplicationActive)
            return;
        start->library()->refreshTransferAvailability();
        if (!pendingBooks)
            return;
        pendingBooks = false;
        store.scan();
    }

    void showIntegration(bool fromLibrary)
    {
        if (integrationNotice)
            integrationNotice->deleteLater();
        const IntegrationChoices initial{ defaultForEpub(userExtensions), libraryEnabled };
        auto *notice = new Integration(this, start, initial);
        integrationNotice = notice;
        notice->dismissed = [this, fromLibrary] {
            if (fromLibrary)
                setCurrentWidget(start);
            else
                showApplication();
        };
        connect(notice->apply, &QPushButton::clicked, this, [this, notice, fromLibrary, initial] {
            saveIntegration(fromLibrary, initial, notice->choices());
        });
        addWidget(notice);
        setCurrentWidget(notice);
    }

    void showLibrary()
    {
        start->showLibrary();
        setCurrentWidget(start);
        controller.prepareReaderControls(QGuiApplication::primaryScreen()->size());
#ifdef KOBALT_DEVICE_EVAL
        // The benchmark opens its fixture directly. Skip the SD card scan.
        return;
#endif
        QVector<library::Folder> missing;
        for (const auto &root : { bookFolder, QStringLiteral(SDCARDDIR) }) {
            if (!store.index().hasFolder(root))
                missing.append({ root, QFileInfo(root).fileName() });
        }
        if (!missing.isEmpty())
            store.addFolders(missing);
        else if (pendingBooks || store.index().settings.checkAtStart)
            store.scan();
        pendingBooks = false;
    }

    void saveIntegration(bool fromLibrary, IntegrationChoices initial, IntegrationChoices selected)
    {
        setEnabled(false);
        ++pendingWrites;
        auto result = std::make_shared<IntegrationResult>(IntegrationResult::PreferencesError);
        writes.post(
                [path = preferencesPath, initial, selected, result] {
                    const auto save = [&path](bool on) { return saveLibraryPreference(path, on); };
                    *result = selectIntegration(initial, selected, save, userExtensions,
                                                associationRecord());
                    return *result == IntegrationResult::Saved;
                },
                [this, fromLibrary, selected, result](bool) {
                    qt::invoke(
                            this,
                            [this, fromLibrary, selected, status = *result] {
                                writeFinished();
                                setEnabled(true);
                                if (closing || external)
                                    return;
                                if (status == IntegrationResult::RestoreError) {
                                    libraryEnabled = controller.preferences()
                                                             .value("pocketbook_standalone_mode")
                                                             .toBool();
                                    showIntegration(fromLibrary);
                                    integrationNotice->showWriteError(
                                            "pocketbook.integration_restore_error");
                                } else if (status != IntegrationResult::Saved) {
                                    integrationNotice->showWriteError(
                                            status == IntegrationResult::AssociationError
                                                    ? "pocketbook.integration_error"
                                                    : "reader.settings_write_error_description");
                                } else {
                                    libraryEnabled = selected.showLibrary;
                                    tryingLibrary = false;
                                    if (!selected.showLibrary)
                                        showApplication();
                                    else if (fromLibrary)
                                        setCurrentWidget(start);
                                    else
                                        showLibrary();
                                }
                            },
                            Qt::QueuedConnection);
                });
    }

    // Selects the firmware Recent source and opening splash. Navigation
    // depends on the opening origin and the applied Library preference.
    bool external;
    HomeReturn homeReturn;
    quint64 launch = 0;
    bool backgrounded = false, syncHold = false, backPending = false;
    bool holdingFrame = false;
    QPointer<QWidget> replacementSplash;
    QString nextHomeBook;
    const QString preferencesPath, bookFolder;
    const bool menuComparison =
            pbtrace::tracing() && qEnvironmentVariableIsSet("KOBALT_PB_MENU_AB");
    QPointer<ReaderRefreshPage> trialPage;
    int menuTrial = 0;
    bool menuTrialActive = false;
    bool layoutRepairPending = false;
    QTimer interactionTimer;
    storage::RecordWriter artworkWrites;
    Launcher *launcher = nullptr;
    bool tryingLibrary = false;
    QPointer<Integration> integrationNotice;
    BookTransfer transfer;
    bool pendingBooks = false, shutdownPending = false;
    bool libraryEnabled = false;
    storage::RecordWriter writes{ storage::RecordWriter::Delivery::All };
    std::shared_ptr<HomeProgress> homeProgress;
    int pendingWrites = 0;
    int stagedUpdate = 0;
    std::function<void()> cancelUpdate;
    Restart restart;
    bool closedForUpdate = false, finishingSettings = false;
    CheckForUpdate check;
    OrientationSensor *sensor;
    ReaderLifecycleController controller;
    library::Store store;
    shell::StartScreen *start = nullptr;
    shell::WidgetCanvas *canvas = nullptr;
    QString opened;
    bool closing = false, failed = false;
    QElapsedTimer openTimer;
    bool openingBook = false, workActive = false, restoreSleep = false;
};
} // namespace kobalt::pocketbook

namespace {
// Read cpu0's kernel counters only at chapter frame boundaries. Continuous
// polling would itself give the interactive governor more work to do.
QByteArray cpuPolicyValue(const char *entry)
{
    QFile file(QStringLiteral("/sys/devices/system/cpu/cpu0/cpufreq/") + QLatin1String(entry));
    return file.open(QIODevice::ReadOnly) ? file.read(4096).trimmed() : QByteArray();
}

void addCpuClockSample(QJsonObject &fields, bool opening)
{
    const auto start = clockMs(CLOCK_MONOTONIC);
    bool ok = false;
    const auto khz = cpuPolicyValue("scaling_cur_freq").toInt(&ok);
    fields["cpu0_policy_khz"] = ok ? QJsonValue(khz) : QJsonValue(QJsonValue::Null);
    const auto residency = cpuPolicyValue("stats/time_in_state");
    fields["cpu0_time_in_state"] = residency.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                       : QJsonValue(QString::fromLatin1(residency));
    if (opening) {
        fields["cpu0_governor"] = QString::fromLatin1(cpuPolicyValue("scaling_governor"));
        fields["cpu0_min_khz"] = QString::fromLatin1(cpuPolicyValue("scaling_min_freq"));
        fields["cpu0_max_khz"] = QString::fromLatin1(cpuPolicyValue("scaling_max_freq"));
    }
    fields["cpu_sample_ms"] = clockMs(CLOCK_MONOTONIC) - start;
}

class PocketBookApplication final : public QApplication
{
public:
    using QApplication::QApplication;
    int traceType = 0;
    int sequence = 0;
    int chapterTicket = 0;

    bool notify(QObject *target, QEvent *event) override
    {
        if (traceType) {
            if (target == this && event->type() == traceType) {
                const auto *sample = static_cast<pbtrace::Event *>(event);
                QJsonObject fields{ { "wall_ms", clockMs(CLOCK_MONOTONIC) },
                                    { "sample_boot_ms", clockMs(bootClock) },
                                    { "gui_cpu_ms", clockMs(CLOCK_THREAD_CPUTIME_ID) },
                                    { "seq", ++sequence },
                                    { "stage", sample->stage },
                                    { "detail", sample->detail } };
                const QByteArrayView stage(sample->stage);
                if (stage == "chapter-frame-hold")
                    chapterTicket = sample->detail;
                if (chapterTicket
                    && (stage == "chapter-frame-hold" || stage == "chapters-rows-ready"
                        || stage == "chapters-redrawn" || stage == "backing-paint-begin"
                        || stage == "backing-paint-end" || stage == "chapter-frame-submitted")) {
                    fields["chapter_ticket"] = chapterTicket;
                    addCpuClockSample(fields, stage == "chapter-frame-hold");
                }
                if (!sample->bounds.isEmpty()) {
                    fields["x"] = sample->bounds.x();
                    fields["y"] = sample->bounds.y();
                    fields["width"] = sample->bounds.width();
                    fields["height"] = sample->bounds.height();
                }
                kobalt::diagnostic("pb-tap-trace", fields, false);
                return true;
            }
            if (target->isWindowType() || target->isWidgetType()) {
                const char *stage = nullptr;
                switch (event->type()) {
                case QEvent::TouchBegin:
                    stage = "qt-touch-begin";
                    break;
                case QEvent::TouchEnd:
                    stage = "qt-touch-end";
                    break;
                case QEvent::TouchCancel:
                    stage = "qt-touch-cancel";
                    break;
                default:
                    break;
                }
                if (stage)
                    pbtrace::mark(stage, target->isWidgetType());
            }
        }
        return QApplication::notify(target, event);
    }
};
#ifndef KOBALT_DEVICE_EVAL
// InkView owns the task for the lifetime of this PID. Replace the image
// before Qt tears down the platform plugin and tells InkView to exit.
void execRuntime(const QDir &home, const QString &root, const QString &suffix, char **args)
{
    kobalt::mainthread::blocking("Start PocketBook runtime");
    auto libraries = qgetenv("LD_LIBRARY_PATH").split(':');
    libraries.removeAll(QFile::encodeName(home.filePath("lib" + suffix)));
    libraries.removeAll(QByteArray());
    libraries.prepend(QFile::encodeName(root + "/lib" + suffix));
    if (!qputenv("QT_PLUGIN_PATH", QFile::encodeName(root + "/plugins" + suffix))
        || !qputenv("LD_LIBRARY_PATH", libraries.join(':')))
        return;
    auto target = QFile::encodeName(root + "/bin" + suffix + "/kobalt");
    args[0] = target.data();
    execv(target.constData(), args);
    qCritical("Cannot start the PocketBook runtime: %s", strerror(errno));
}

bool prepareRestart(kobalt::pocketbook::InstanceLock &instance, bool external)
{
    // Do not leak old Qt, InkView or profile handles into the next runtime.
    kobalt::mainthread::blocking("Prepare PocketBook descriptor handoff");
    DIR *dir = opendir("/proc/self/fd");
    if (!dir)
        return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const auto *entry = readdir(dir);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        const int fd = QByteArray(entry->d_name).toInt();
        if (fd <= STDERR_FILENO)
            continue;
        if (fcntl(fd, F_SETFD, FD_CLOEXEC) != 0 && errno != EBADF) {
            ok = false;
            break;
        }
    }
    closedir(dir);
    qunsetenv("KOBALT_PB_LAUNCH_UPTIME");
    return ok && qputenv("KOBALT_PB_EXTERNAL", external ? "1" : "0") && instance.passToRestart();
}
#endif
} // namespace

int main(int argc, char **argv)
{
    using namespace kobalt;
    QElapsedTimer startup;
    startup.start();
    const auto entered = clockMs(bootClock);
    const auto initialCpu = clockMs(CLOCK_THREAD_CPUTIME_ID);
    QString book;
    for (int i = 1; i < argc; ++i) {
        const auto argument = QString::fromLocal8Bit(argv[i]);
        const QUrl url(argument);
        const auto path = url.isLocalFile() ? url.toLocalFile() : argument;
        if (pocketbook::HomeProgress::supportsFileName(QFileInfo(path).fileName())) {
            book = path;
            break;
        }
    }
    bool external = argc > 1 || qEnvironmentVariableIsSet("KOBALT_POCKETBOOK_BOOK_LAUNCH");
#ifdef KOBALT_DEVICE_EVAL
    if (external)
        return 2;
#endif
    // The launcher uses an absolute path for both ABIs. Resolve the same
    // executable as Qt before InkView opens the screen.
    auto executable = QFile::symLinkTarget(QStringLiteral("/proc/self/exe"));
    if (executable.isEmpty() && argc > 0)
        executable = QFileInfo(QFile::decodeName(argv[0])).canonicalFilePath();
    if (executable.isEmpty())
        return 2;
    const QDir home(QDir::cleanPath(QFileInfo(executable).absolutePath() + "/.."));
    QUrl feed;
    QDir installation = home;
    const auto number = QString::fromLatin1(kobaltBuildNumber).toInt();
    readerota::Installation running{ home, number, number, {} };
    if (home.dirName() == "a" || home.dirName() == "b") {
        running.slot = home.dirName();
        if (!installation.cdUp() || !installation.dirName().startsWith(".ota-"))
            return 2;
        running.base = installation.dirName().mid(5).toInt();
        if (!installation.cdUp() || running.base <= 0 || running.base >= number)
            return 2;
        running.home = installation;
    }
    // Let a running reader use its fonts, assets and profile. A malformed
    // Home launch must never be treated as an Applications request.
    pocketbook::InstanceLock instance(QByteArray::number(running.base));
    const bool inherited = qEnvironmentVariableIsSet("KOBALT_PB_RESTART");
    if (inherited) {
        if (!instance.ownsRestartSocket())
            return 2;
        external = qgetenv("KOBALT_PB_EXTERNAL") == "1";
        qunsetenv("KOBALT_PB_EXTERNAL");
        // The Library also opens local files that PocketBook Home cannot launch.
        if (!external && argc == 2)
            book = QFile::decodeName(argv[1]);
    }
    const bool missingBook = external && book.isEmpty();
    // Even an unused InkView screen clears the current-book marker on exit.
    // A forwarded launch needs only the existing task's display.
    const auto path = book.isEmpty() ? QString() : QFileInfo(book).absoluteFilePath();
    auto claim = inherited ? pocketbook::ProfileClaim::Available
            : missingBook  ? pocketbook::ProfileClaim::Failed
                           : instance.forward(path);
    if (claim == pocketbook::ProfileClaim::Forwarded)
        return 0;
#ifndef KOBALT_DEVICE_EVAL
    const QString suffix = QFileInfo(executable).dir().dirName() == "bin-armhf"
            ? QStringLiteral("-armhf")
            : QString();
    if (!inherited && running.slot.isEmpty() && claim == pocketbook::ProfileClaim::Available) {
        if (!readerota::selectRuntime(running, running.slot)) {
            qCritical("Cannot select the PocketBook runtime. Check the update state and storage.");
            return 2;
        }
        if (!running.slot.isEmpty()) {
            execRuntime(home, running.runtime(), suffix, argv);
            return 2;
        }
    }
#endif
#ifdef KOBALT_READER_UPDATE_URL
    feed = QUrl(QStringLiteral(KOBALT_READER_UPDATE_URL));
#endif
    // Keep early samples in memory. A forwarding process never opens the
    // profile log, and the first screen need not wait for the log writer.
    QJsonObject wall, cpu;
    const auto mark = [&](const char *name) {
        wall[name] = startup.nsecsElapsed() / 1e6;
        cpu[name] = clockMs(CLOCK_THREAD_CPUTIME_ID) - initialCpu;
    };
    mark("probe");
    // USB storage export closes this process. A new task verifies the bundle again.
    AssetBundle assets(home.filePath("assets"), QStringLiteral(KOBALT_VERSION),
                       AssetBundle::Verification::UntilInvalidated);
    const bool parallel = QThread::idealThreadCount() > 1;
    std::future<ui::OpeningFonts> splash;
    if (claim == pocketbook::ProfileClaim::Available && parallel)
        splash = std::async([&assets] { return ui::readSplashFonts(assets); });
    PocketBookApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral(KOBALT_VERSION));
    // Text fields draw a steady cursor. Without this, Qt would still repaint
    // it, and so refresh the screen, twice a second.
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    mark("qt_screen");
    if (splash.valid()) {
        mainthread::blocking("PocketBook splash fonts");
        ui::setPreparedOpeningFonts(assets, splash.get());
    }
    if (inherited) {
        if (!instance.adoptRestartSocket())
            return 2;
        claim = pocketbook::ProfileClaim::Owner;
    } else if (claim == pocketbook::ProfileClaim::Available)
        claim = instance.claimProfile(path);
    if (claim == pocketbook::ProfileClaim::Forwarded)
        return 0;

    setDiagnosticSystem(platform::processDiagnosticSystem());
    mark("claim");
    const bool owner = claim == pocketbook::ProfileClaim::Owner;
#ifdef KOBALT_DEVICE_EVAL
    scenario::DeviceRun benchmark;
    if (!owner || !benchmark.prepare(home.absolutePath())) {
        qCritical("Cannot prepare the PocketBook benchmark");
        return 2;
    }
    const auto profile = benchmark.directory + "/profile";
#else
    const auto profile = installation.filePath("profile");
    // Diagnostics and update confirmation can create profile evidence themselves.
    const bool firstLauncherStart = owner && !external && !inherited && running.slot.isEmpty()
            && !pocketbook::hasPriorProfile(profile);
#endif
    std::future<bool> verification;
    if (owner && ui::initializeOpeningFonts(assets)) {
        mark("opening_fonts");
        // The splash uses its own checked bytes. Verify the rest of the
        // bundle while InkView draws it, before the window takes input.
        if (parallel)
            verification = std::async([&assets] { return assets.available(); });
        if (pocketbook::prepareLaunchFrame(pocketbook::LaunchFrame::Starting))
            mark("splash_submitted");
    }
    if (owner)
        initializeDiagnostics(profile + "/diagnostics");
    mark("diagnostics");
    mainthread::blocking("PocketBook startup asset verification");
    const bool verified = verification.valid() ? verification.get() : assets.available();
    mark("verify_assets");
    const auto startupFailure = [&] {
#ifndef KOBALT_DEVICE_EVAL
        QString previous;
        if (inherited && owner && readerota::abortTrial(running, previous)
            && prepareRestart(instance, external)) {
            running.slot = previous;
            execRuntime(home, running.runtime(), suffix, argv);
        }
#endif
        return 2;
    };
    if (!verified || !ui::initializeInterfaceFonts(assets)) {
        qCritical() << "Cannot load bundled assets from" << assets.root();
        return startupFailure();
    }
    mark("interface_fonts");
#ifndef KOBALT_DEVICE_EVAL
    bool updated = false;
    if (owner && !readerota::readyForProfile(running, feed, updated))
        return startupFailure();
#endif
    const int dpi = qRound(app.primaryScreen()->physicalDotsPerInch());
    readingPpi.store(dpi);
    ui::setDensity(dpi);
    // Qt already owns the interface faces, including the placeholder family.
    // The engine gets the full reading catalogue separately.
    const auto interfaceFont = ui::interfaceFont();
    app.setFont(interfaceFont);
    const auto launchError = [&app](const QString &message) {
        const pocketbook::ExitRequest request(app);
        QWidget background;
        background.setPalette(ui::readerPalette(background.palette(), false));
        ui::NoticeModal notice(&background, { message, strings::get("opening.failed"), {} },
                               { strings::get("reader.exit"), "pocketbookExit" });
        QObject::connect(notice.primaryButton(), &QPushButton::clicked, &app, &QApplication::quit);
        notice.dismissed = [&app] { app.quit(); };
        background.showFullScreen();
        notice.show();
        return app.exec();
    };
    if (missingBook)
        return launchError(strings::get("pocketbook.no_book"));
    if (claim == pocketbook::ProfileClaim::Failed)
        return launchError(strings::get("error.profile_already_in_use"));
    // History resolves the profile directory before taking its lock. Keep
    // the same database path across recovery, history and saved book state.
    storage::Paths paths{ QDir::cleanPath(profile + "/config") };
    if (!QDir().mkpath(paths.directory)) {
        qCritical() << "Cannot create settings directory" << paths.directory;
        return 2;
    }
#ifdef KOBALT_DEVICE_EVAL
    const bool offerIntegration = false;
    const auto books = benchmark.directory + "/kobalt-eval";
#else
    const bool offerIntegration = pocketbook::takeIntegrationOffer(
            profile, firstLauncherStart && !updated, pocketbook::userExtensions,
            pocketbook::associationRecord());
    const QString books = QFileInfo(QStringLiteral("/mnt/ext1/books")).isDir()
            ? QStringLiteral("/mnt/ext1/books")
            : QStringLiteral("/mnt/ext1/Books");
#endif
    mark("profile");
    if (qEnvironmentVariableIsSet("KOBALT_PB_TAP_TRACE")) {
        app.traceType = QEvent::registerEventType();
        app.setProperty("kobalt.tapTraceType", app.traceType);
        pbtrace::mark("start");
    }
    auto fonts = engineFontInputs(assets, {}, profile + "/fonts");
    fonts.sources.sideloadDirectories.append(QStringLiteral("/mnt/ext1/system/fonts"));
    const auto fontCount = int(fonts.sources.bundled.size());
    mark("engine_inputs");
    auto host = std::make_unique<pocketbook::Window>(paths, std::move(fonts),
                                                     interfaceFont.family(), books, external,
                                                     inherited, offerIntegration, running, feed);
    auto &window = *host;
    instance.handleRequests(
            window, [&window](const QString &path) { return window.openFromHome(path); },
            [&window] { window.close(); }, [&window] { return window.activateFromLauncher(); },
            [&window] { return window.isClosing(); });
    window.resize(app.primaryScreen()->size());
    mark("window");
    if (!book.isEmpty())
        window.openBook(book);
    window.showFullScreen();
#ifdef KOBALT_DEVICE_EVAL
    window.startBenchmark(benchmark, paths.directory);
#else
    if (updated)
        window.announceUpdate(path);
#endif
    mark("show");
    bool known = false;
    const double launched = qgetenv("KOBALT_PB_LAUNCH_UPTIME").toDouble(&known) * 1000;
    diagnostic("pocketbook-startup",
               { { "launcher_ms", known && entered >= launched ? entered - launched : -1 },
                 { "wall_ms", wall },
                 { "gui_cpu_ms", cpu },
                 { "fonts", fontCount },
                 { "book", !book.isEmpty() } },
               false);
    const int result = app.exec();
#ifndef KOBALT_DEVICE_EVAL
    const auto request = host->completedUpdate();
    if (result == 0 && request.build && !app.property("kobalt.firmwareClosing").toBool()) {
        mainthread::AllowBlocking stopped("application quits");
        host.reset();
        QString target;
        if (!prepareRestart(instance, request.external)
            || !readerota::schedule(running, request.build)
            || !readerota::selectRuntime(running, target, nullptr, true)) {
            qCritical("Cannot prepare the PocketBook update restart");
            return 2;
        }
        auto file = QFile::encodeName(request.book);
        char *args[] = { nullptr, file.isEmpty() ? nullptr : file.data(), nullptr };
        readerota::Installation trial{ running.home, running.base, request.build, target };
        execRuntime(home, trial.runtime(), suffix, args);
        QString previous;
        if (readerota::abortTrial(trial, previous))
            execRuntime(QDir(trial.runtime()), running.runtime(), suffix, args);
        return 2;
    }
#endif
    return result;
}

#include "main.moc"
