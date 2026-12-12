#include "frame_handoff.h"
#include "tap_trace.h"
#include <time.h>
#include "home_progress.h"
#include "integration.h"
#include "associations.h"
#include "network.h"
#include "orientation.h"
#include "positions.h"
#include "sleep_art.h"
#include "power_logo.h"
#include "services.h"
#include "platform/api/reader_refresh.h"
#include "platform/posix/diagnostics.h"
#include "platforms/standalone/canvas.h"
#include "platforms/standalone/reader.h"
#include "platforms/standalone/start_screen.h"
#include "app/library/library_view.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "engine/engine_activity.h"
#include "engine/engine_worker.h"
#include "library/library_store.h"
#include "library/scanner.h"
#include "reading/reading_density.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include "storage/record_writer.h"
#include "ui/dialogs/modals.h"
#include <inkview.h>
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTextEdit>
#include <QLocalServer>
#include <QLocalSocket>
#include <QDeadlineTimer>
#include <sys/socket.h>
#include <unistd.h>
#include <QScreen>
#include <QSaveFile>
#include <QTimer>
#include <QWindow>
#include <utility>

namespace kobalt::pocketbook {
// A Home launch forwards its book to the task that owns the profile.
enum class ProfileClaim { Owner, Forwarded, Failed };

ProfileClaim claimProfile(QLocalServer &owner, const QString &book)
{
    const QString name = QStringLiteral("kobalt-pocketbook-%1").arg(geteuid());
    owner.setSocketOptions(QLocalServer::AbstractNamespaceOption);
    QDeadlineTimer deadline(10000);
    while (!deadline.hasExpired()) {
        if (owner.listen(name))
            return ProfileClaim::Owner;
        if (owner.serverError() != QAbstractSocket::AddressInUseError)
            return ProfileClaim::Failed;
        QLocalSocket previous;
        previous.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
        previous.connectToServer(name);
        if (!previous.waitForConnected(deadline.remainingTime())) {
            // The previous reader may have finished between listen and connect.
            if (previous.error() == QLocalSocket::ServerNotFoundError
                || previous.error() == QLocalSocket::ConnectionRefusedError)
                continue;
            return ProfileClaim::Failed;
        }
        if (!book.isEmpty()) {
            previous.write("open " + book.toUtf8().toBase64() + '\n');
            while (!previous.canReadLine()) {
                if (!previous.waitForReadyRead(deadline.remainingTime()))
                    return ProfileClaim::Failed;
            }
            return previous.readLine() == "accepted\n" ? ProfileClaim::Forwarded
                                                       : ProfileClaim::Failed;
        }
        previous.write("close\n");
        if (!previous.waitForBytesWritten(deadline.remainingTime()))
            return ProfileClaim::Failed;
        if (previous.state() != QLocalSocket::UnconnectedState
            && !previous.waitForDisconnected(deadline.remainingTime()))
            return ProfileClaim::Failed;
    }
    return ProfileClaim::Failed;
}

class Window final : public QStackedWidget
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder, QString books,
           bool launchedForBook)
        : external(launchedForBook),
          preferencesPath(paths.preferences()),
          bookFolder(std::move(books)),
          sensor(OrientationSensor::create(this)),
          controller(
                  paths, std::move(fonts), std::move(placeholder),
                  [this, profile = paths.directory] {
                      auto host = services(profile);
                      if (external)
                          host.backButtonLabel = strings::get("reader.exit");
                      host.bookClosed = [this](int page, int pages, bool finished,
                                               const QString &position) {
                          saveHomeProgress(page, pages, finished, position);
                      };
                      return host;
                  },
                  [this](Qt::ScreenOrientation value) {
                      if (auto *handle = windowHandle())
                          handle->reportContentOrientationChange(value);
                  },
                  sensor),
          store(paths.directory,
                std::make_shared<library::LocalSource>(
                        library::LocalSource::Options{ {}, {}, QStringLiteral(SDCARDDIR) }))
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
        qApp->installEventFilter(this);
        platform::setReaderRefreshWindow(this);
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationHidden || state == Qt::ApplicationSuspended) {
                        interactionTimer.stop();
                        if (auto *handle = windowHandle())
                            handle->setProperty(kobalt::pocketbook::handoff::requested, {});
                    }
                    updateSleepMode();
                    if (auto *reader = controller.window()) {
                        if (state == Qt::ApplicationHidden) {
                            if (get_keylock() > 0 && !reader->asleep())
                                reader->sleepReader(true);
                            else if (!reader->asleep())
                                reader->checkpoint();
                        } else if (state == Qt::ApplicationActive && reader->asleep()) {
                            reader->prepareWake();
                            reader->wakeReader();
                        }
                    }
                    if (state == Qt::ApplicationActive) {
                        if (sensor)
                            emit sensor->foregrounded();
                        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
                    }
                });
        auto host = services(paths.directory);
        start = new standalone::StartScreen(host.presentation, store, {}, this, bookFolder,
                                            QGraphicsItem::NoCache);
        start->setLibraryExitAction([this] { close(); }, [this] { showIntegration(true); });
        start->setKeyboardFactory(host.keyboard);
        start->applyLibraryTheme(controller.preferences(), controller.fontSources(),
                                 host.colorSchemes);
        canvas = new standalone::WidgetCanvas(this, QGraphicsItem::NoCache);
        addWidget(start);
        addWidget(canvas);
        canvas->framePainted = [this](const QRegion &) {
            if (auto *reader = controller.window()) {
                const auto refresh = platform::takeReaderRefresh(reader);
                if (auto *handle = windowHandle()) {
                    const bool color = qApp->property("kobalt.colorDisplay").toBool();
                    const bool eligible = !closing && !reader->asleep() && currentWidget() == canvas
                            && !QApplication::activeModalWidget() && refresh.pageTurn
                            && !refresh.clean && !refresh.strongPageTurn
                            && !platform::pageRefreshContent(reader).needsFullUpdate(reader->rect(),
                                                                                     color);
                    handle->setProperty("kobalt.pageTurnDirection",
                                        eligible ? refresh.animationDirection : 0);
                }
                if (refresh.clean && windowHandle())
                    windowHandle()->setProperty("kobalt.fullRefresh", true);
            }
        };
        canvas->viewportResized = [this] { canvas->fitContent(); };
        connect(start, &standalone::StartScreen::bookRequested, this,
                [this](const QString &path) { openBook(path); });
        connect(start, &standalone::StartScreen::passageRequested, this, &Window::openBook);
        connect(start, &standalone::StartScreen::exitRequested, this, [this] { close(); });
        connect(start, &standalone::StartScreen::removeBookRequested, &store,
                &library::Store::removeBook);
        connect(start, &standalone::StartScreen::markUnreadRequested, this,
                [this](const QString &key) {
                    if (controller.resetBook(key))
                        store.setMark(key, library::Book::Mark::Unread);
                });
        connect(&controller, &standalone::ReaderController::exitRequested, this, [this] {
            // An explicit book close clears the firmware boot target. A system
            // shutdown leaves the boot decision to PocketBook.
            if (!opened.isEmpty()) {
                markCurrentBook(opened, false);
            }
            controller.close();
        });
        connect(&controller, &standalone::ReaderController::openingProgress, start,
                &standalone::StartScreen::setProgress);
        connect(&controller, &standalone::ReaderController::openingCover, start,
                &standalone::StartScreen::setCover);
        connect(&controller, &standalone::ReaderController::reopeningBook, start,
                &standalone::StartScreen::setReopening);
        connect(&controller, &standalone::ReaderController::retiring, this, [this] {
            trialMenu.clear();
            endMenuTrial();
            finishOpening();
        });
        connect(&controller, &standalone::ReaderController::opened, this, [this] {
            auto *reader = controller.window();
            opened = controller.path();
            markCurrentBook(opened, true);
            if (!external || store.index().books.value(opened).mark != library::Book::Mark::None)
                store.setOpened(opened);
            const auto title = QFileInfo(opened).completeBaseName().toUtf8();
            SetSubtaskInfo(GetCurrentTask(), 0, title.constData(),
                           QFile::encodeName(opened).constData());
            if (menuComparison) {
                trialMenu = reader->findChild<QWidget *>("readingMenuControlsTop");
            }
            canvas->setContent(reader);
            // Reader construction registered its own widget. The canvas now
            // paints that widget into this host's native backing store.
            platform::setReaderRefreshWindow(this);
            setCurrentWidget(canvas);
            canvas->fitContent();
            reader->show();
            start->releaseOpening();
            finishOpening();
        });
        connect(&controller, &standalone::ReaderController::closed, this,
                [this, color = host.colorSchemes] {
                    if (!closing && !nextHomeBook.isEmpty()) {
                        if (!external && !opened.isEmpty()) {
                            const auto progress =
                                    library::savedProgress(controller.savedState(opened));
                            store.setProgress(opened, progress.percent, progress.finished);
                        }
                        opened.clear();
                        external = true;
                        finishOpening();
                        start->library()->setReaderPreferences(controller.preferences());
                        openBook(std::exchange(nextHomeBook, {}));
                        return;
                    }
                    if (external) {
                        if (!failed || closing)
                            close();
                        return;
                    }
                    if (!opened.isEmpty()) {
                        SetSubtaskInfo(GetCurrentTask(), 0, "Kobalt", "N/A");
                        const auto progress = library::savedProgress(controller.savedState(opened));
                        store.setProgress(std::exchange(opened, {}), progress.percent,
                                          progress.finished);
                    }
                    if (closing) {
                        close();
                        return;
                    }
                    start->applyLibraryTheme(controller.preferences(), controller.fontSources(),
                                             color);
                    if (!failed)
                        start->showLibrary();
                    controller.prepareReaderControls(contentsRect().size());
                    setCurrentWidget(start);
                });
        connect(&controller, &standalone::ReaderController::failed, this,
                [this](const QString &error) {
                    failed = true;
                    if (external) {
                        showError(error);
                        return;
                    }
                    setCurrentWidget(start);
                    start->showLibraryError(error);
                });
        if (!external) {
            if (controller.preferences().value("pocketbook_standalone_mode").toBool())
                showStandalone();
            else
                showIntegration(false);
        }
    }

    void showError(const QString &message)
    {
        auto *notice =
                new ui::NoticeModal(this, { message, strings::get("library.open_failed"), {} },
                                    { strings::get("reader.exit"), "pocketbookExit" });
        connect(notice->primaryButton(), &QPushButton::clicked, this, [this] { close(); });
        notice->dismissed = [this] { close(); };
        addWidget(notice);
        setCurrentWidget(notice);
    }

    ~Window() override
    {
        workActive = false;
        interactionTimer.stop();
        endMenuTrial();
        if (auto *handle = windowHandle())
            handle->setProperty(kobalt::pocketbook::handoff::requested, {});
        finishOpening();
        qApp->removeEventFilter(this);
        platform::setReaderRefreshWindow(nullptr);
        // StartScreen releases its callbacks while the library store still exists.
        delete start;
    }

    bool openFromHome(const QString &path)
    {
        if (closing || !QDir::isAbsolutePath(path)
            || !library::isBookName(QFileInfo(path).fileName()))
            return false;
        SetActiveTask(GetCurrentTask(), 0);
        nextHomeBook = path;
        // The current reader owns any save-error prompt. Keep it foreground
        // until its normal close finishes, then open the requested book.
        controller.close();
        return true;
    }

    void openBook(const QString &path, const QString &position = {})
    {
        if (closing || openingBook || !controller.idle())
            return;
        openingBook = true;
        if (diagnosticsActive())
            openTimer.start();
        updateSleepMode();
        const QString absolute = QFileInfo(path).absoluteFilePath();
        const char *profileName = GetCurrentProfile();
        homeProgress = std::make_shared<HomeProgress>(
                "/mnt/ext1/system/explorer-3/explorer-3.db", absolute,
                profileName && *profileName ? QString::fromUtf8(profileName)
                                            : QStringLiteral("default"));
        if (!external && !store.index().books.contains(absolute))
            store.addBook(absolute);
        failed = false;
        setCurrentWidget(start);
        start->showOpening(absolute);
        // Queue the read behind the previous book's close, even when the user
        // immediately reopens it from Kobalt's Library.
        ++pendingHomeWrites;
        homeWrites.post(
                [snapshot = homeProgress] {
                    DiagnosticOperation timing("pocketbook-progress-read");
                    return snapshot->capture();
                },
                [this, snapshot = homeProgress, absolute, position](bool) {
                    qt::invoke(
                            this,
                            [this, snapshot, absolute, position] {
                                --pendingHomeWrites;
                                if (snapshot != homeProgress)
                                    return;
                                if (closing) {
                                    close();
                                    return;
                                }
                                const auto observed = snapshot->observed();
                                const auto book = store.index().books.value(absolute);
                                // Explicit Library marks last until the next successful open,
                                // including a launch from PocketBook Home.
                                const bool restart = observed.status == 2
                                        || book.mark != library::Book::Mark::None
                                        || (!external && !observed.valid
                                            && book.status() == library::Status::Finished);
                                controller.setHostProgress(positionCodec(), observed);
                                start->afterOpeningPaint(
                                        [this, snapshot, absolute, restart, position] {
                                            if (!closing && homeProgress == snapshot)
                                                controller.open(absolute, contentsRect().size(), {},
                                                                restart, position,
                                                                start->openingThumbnail());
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
            if (widget && reader && (widget == reader || reader->isAncestorOf(widget))) {
                layoutRepairPending = true;
                QTimer::singleShot(0, this, [this] {
                    layoutRepairPending = false;
                    if (auto *reader = controller.window()) {
                        // Proxy layout can leave result rows with inherited updates disabled.
                        for (auto *child : reader->findChildren<QWidget *>())
                            if (!child->updatesEnabled()
                                && !child->testAttribute(Qt::WA_ForceUpdatesDisabled)
                                && child->parentWidget() && child->parentWidget()->updatesEnabled())
                                child->setUpdatesEnabled(true);
                    }
                });
            }
        }
        if (menuComparison && object == trialMenu && !closing) {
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
            const bool forward = key->key() == Qt::Key_Right || key->key() == Qt::Key_Down;
            const bool backward = key->key() == Qt::Key_Left || key->key() == Qt::Key_Up;
            if ((forward || backward) && currentWidget() == canvas && controller.reading()
                && !QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
                auto *reader = controller.window();
                // The graphics view owns application focus. The reader tracks its focused editor.
                auto *focus = reader->focusWidget();
                if (!qobject_cast<QLineEdit *>(focus) && !qobject_cast<QTextEdit *>(focus)) {
                    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat() && !closing)
                        reader->physicalPageButton(key->key(), forward ? 1 : -1);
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
            if (controller.idle()) {
                close();
            } else {
                closing = true;
                controller.closeForShutdown();
            }
            return true;
        }
        return QStackedWidget::eventFilter(object, event);
    }

    void closeEvent(QCloseEvent *event) override
    {
        if (controller.idle() && pendingHomeWrites) {
            closing = true;
            event->ignore();
            return;
        }
        if (controller.idle()) {
            event->accept();
            return;
        }
        event->ignore();
        if (!std::exchange(closing, true))
            controller.close();
    }

private:
    void markCurrentBook(const QString &path, bool open)
    {
        ++pendingHomeWrites;
        homeWrites.post(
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
                                homeWriteFinished();
                            },
                            Qt::QueuedConnection);
                });
    }

    void homeWriteFinished()
    {
        --pendingHomeWrites;
        if (closing && controller.idle() && !pendingHomeWrites)
            close();
    }

    void saveHomeProgress(int page, int pages, bool finished, const QString &position)
    {
        if (!homeProgress)
            return;
        ++pendingHomeWrites;
        homeWrites.post([snapshot = homeProgress, page, pages, finished,
                         position] { return snapshot->save(page, pages, finished, position); },
                        [this](bool saved) {
                            qt::invoke(
                                    this,
                                    [this, saved] {
                                        if (!saved)
                                            qInfo("PocketBook library progress unchanged");
                                        homeWriteFinished();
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

    Q_SLOT void updateWorkHold()
    {
        // InkView can suspend inside its next poll. Include recently queued work
        // so the worker can hand one search or pagination batch to the next.
        const bool busy = store.scanning() || !engineActivity().quiescent()
                || engineWorkQuietMilliseconds() < interactionTimer.interval();
        if (std::exchange(workActive, busy) == busy)
            return;
        const auto state = qApp->applicationState();
        if (!busy && !closing && state != Qt::ApplicationHidden
            && state != Qt::ApplicationSuspended)
            interactionTimer.start();
        updateSleepMode();
    }

    void updateSleepMode()
    {
        // A chapter frame can stay queued in Qt after input has settled.
        const auto state = qApp->applicationState();
        const bool pendingFrame = windowHandle()
                && windowHandle()->property(kobalt::pocketbook::handoff::requested).isValid();
        const bool holdMenu = menuTrialActive && menuTrial % 2 == 0;
        const bool keepAwake = (openingBook || workActive || pendingFrame || holdMenu
                                || interactionTimer.isActive())
                && state != Qt::ApplicationHidden && state != Qt::ApplicationSuspended;
        if (keepAwake && !restoreSleep && GetSleepmode() == 1) {
            iv_sleepmode(0);
            restoreSleep = true;
            pbtrace::mark("sleep-mode-changed", GetSleepmode());
        } else if (!keepAwake && std::exchange(restoreSleep, false)) {
            iv_sleepmode(1);
            pbtrace::mark("sleep-mode-changed", GetSleepmode());
        }
    }

    void showIntegration(bool standalone)
    {
        if (modeNotice)
            modeNotice->deleteLater();
        auto *notice = new Integration(this, start, defaultForEpub(userExtensions), standalone);
        modeNotice = notice;
        notice->dismissed = [this, standalone] {
            if (standalone)
                setCurrentWidget(start);
            else
                close();
        };
        connect(notice->apply, &QPushButton::clicked, this, [this, notice, standalone] {
            saveIntegration(standalone, notice->standaloneChoice->isChecked());
        });
        addWidget(notice);
        setCurrentWidget(notice);
    }

    void showStandalone()
    {
        start->showLibrary();
        setCurrentWidget(start);
        controller.prepareReaderControls(QGuiApplication::primaryScreen()->size());
        QVector<library::Folder> missing;
        for (const auto &root : { bookFolder, QStringLiteral(SDCARDDIR) }) {
            if (!store.index().hasFolder(root))
                missing.append({ root, QFileInfo(root).fileName() });
        }
        if (!missing.isEmpty())
            store.addFolders(missing);
        else if (store.index().settings.checkAtStart)
            store.scan();
    }

    void saveIntegration(bool wasStandalone, bool useStandalone)
    {
        setEnabled(false);
        auto result = std::make_shared<IntegrationResult>(IntegrationResult::PreferencesError);
        modeWrites.post(
                [path = preferencesPath, wasStandalone, useStandalone, result] {
                    const auto saveMode = [&path](bool on) {
                        return storage::updatePreferences(
                                path, {}, { { QStringLiteral("pocketbook_standalone_mode"), on } });
                    };
                    *result = selectIntegration(wasStandalone, useStandalone, saveMode,
                                                userExtensions, associationRecord());
                    return *result == IntegrationResult::Saved;
                },
                [this, wasStandalone, useStandalone, result](bool saved) {
                    qt::invoke(
                            this,
                            [this, wasStandalone, useStandalone, status = *result, saved] {
                                setEnabled(true);
                                if (external)
                                    return;
                                if (!saved) {
                                    if (status == IntegrationResult::RestoreError) {
                                        showIntegration(false);
                                        modeNotice->showWriteError(
                                                "pocketbook.integration_restore_error");
                                    } else {
                                        modeNotice->showWriteError(
                                                status == IntegrationResult::AssociationError
                                                        ? "pocketbook.integration_error"
                                                        : "reader.settings_write_error_description");
                                    }
                                } else if (!useStandalone) {
                                    close();
                                } else if (wasStandalone) {
                                    setCurrentWidget(start);
                                } else {
                                    showStandalone();
                                }
                            },
                            Qt::QueuedConnection);
                });
    }

    bool external;
    QString nextHomeBook;
    const QString preferencesPath, bookFolder;
    const bool menuComparison =
            pbtrace::tracing() && qEnvironmentVariableIsSet("KOBALT_PB_MENU_AB");
    QPointer<QWidget> trialMenu;
    int menuTrial = 0;
    bool menuTrialActive = false;
    bool layoutRepairPending = false;
    QTimer interactionTimer;
    storage::RecordWriter artworkWrites;
    Integration *modeNotice = nullptr;
    storage::RecordWriter modeWrites;
    storage::RecordWriter homeWrites{ storage::RecordWriter::Delivery::All };
    std::shared_ptr<HomeProgress> homeProgress;
    int pendingHomeWrites = 0;
    OrientationSensor *sensor;
    standalone::ReaderController controller;
    library::Store store;
    standalone::StartScreen *start = nullptr;
    standalone::WidgetCanvas *canvas = nullptr;
    QString opened;
    bool closing = false, failed = false;
    QElapsedTimer openTimer;
    bool openingBook = false, workActive = false, restoreSleep = false;
};
} // namespace kobalt::pocketbook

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
} // namespace

int main(int argc, char **argv)
{
    using namespace kobalt;
    if (argc == 2 && QByteArray(argv[1]) == "--connect-known-network")
        return pocketbook::connectKnownNetwork();
    FontCopies copies;
    PocketBookApplication app(argc, argv);
    const QDir home(QCoreApplication::applicationDirPath() + "/..");
    setDiagnosticSystem(platform::processDiagnosticSystem());
    AssetBundle assets(home.filePath("assets"), QStringLiteral(KOBALT_VERSION));
    if (!assets.available() || !ui::initializeInterfaceFonts(assets)) {
        qCritical() << "Cannot load bundled assets from" << assets.root();
        return 2;
    }
    for (const auto &font : bundledFontFiles(assets)) {
        if (QFontDatabase::addApplicationFont(font) < 0) {
            qCritical() << "Cannot register bundled font" << font;
            return 2;
        }
    }
    const int dpi = qRound(app.primaryScreen()->physicalDotsPerInch());
    readingPpi.store(dpi);
    ui::setDensity(dpi);
    app.setFont(ui::interfaceFont());
    storage::Paths paths{ home.filePath("profile/config") };
    if (!QDir().mkpath(paths.directory)) {
        qCritical() << "Cannot create settings directory" << paths.directory;
        return 2;
    }
    const QString books = QFileInfo(QStringLiteral("/mnt/ext1/books")).isDir()
            ? QStringLiteral("/mnt/ext1/books")
            : QStringLiteral("/mnt/ext1/Books");
    QString book;
    const auto arguments = app.arguments().mid(1);
    for (const QString &argument : arguments) {
        const QUrl url(argument);
        const auto path = url.isLocalFile() ? url.toLocalFile() : argument;
        if (library::isBookName(QFileInfo(path).fileName())) {
            book = path;
            break;
        }
    }
    const bool external =
            !arguments.isEmpty() || qEnvironmentVariableIsSet("KOBALT_POCKETBOOK_BOOK_LAUNCH");
    QLocalServer owner;
    const auto claim = pocketbook::claimProfile(
            owner, book.isEmpty() ? QString() : QFileInfo(book).absoluteFilePath());
    if (claim == pocketbook::ProfileClaim::Forwarded)
        return 0;
    if (claim == pocketbook::ProfileClaim::Failed) {
        QWidget background;
        ui::NoticeModal notice(&background,
                               { strings::get("error.profile_already_in_use"),
                                 strings::get("library.open_failed"),
                                 {} },
                               { strings::get("reader.exit"), "pocketbookExit" });
        QObject::connect(notice.primaryButton(), &QPushButton::clicked, &app, &QApplication::quit);
        notice.dismissed = [&app] { app.quit(); };
        background.showFullScreen();
        notice.show();
        return app.exec();
    }
    initializeDiagnostics(home.filePath("profile/diagnostics"));
    if (qEnvironmentVariableIsSet("KOBALT_PB_TAP_TRACE")) {
        app.traceType = QEvent::registerEventType();
        app.setProperty("kobalt.tapTraceType", app.traceType);
        pbtrace::mark("start");
    }
    auto fonts = engineFontInputs(assets, {}, home.filePath("profile/fonts"));
    fonts.sources.sideloadDirectories.append(QStringLiteral("/mnt/ext1/system/fonts"));
    pocketbook::Window window(paths, std::move(fonts), placeholderFontFamily(assets, copies), books,
                              external);
    QObject::connect(&owner, &QLocalServer::newConnection, &window, [&] {
        while (auto *peer = owner.nextPendingConnection()) {
            ucred credentials{};
            socklen_t length = sizeof(credentials);
            if (getsockopt(peer->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &length)
                        != 0
                || credentials.uid != geteuid()) {
                peer->deleteLater();
                continue;
            }
            constexpr int requestLimit = 8192;
            peer->setReadBufferSize(requestLimit);
            QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            const auto request = [peer, &window] {
                if (!peer->canReadLine()) {
                    if (peer->bytesAvailable() >= requestLimit)
                        peer->abort();
                    return;
                }
                const auto line = peer->readLine();
                if (line == "close\n") {
                    window.close();
                } else {
                    const bool accepted = line.startsWith("open ")
                            && window.openFromHome(QString::fromUtf8(
                                    QByteArray::fromBase64(line.mid(5).trimmed())));
                    peer->write(accepted ? "accepted\n" : "failed\n");
                    peer->disconnectFromServer();
                }
            };
            QObject::connect(peer, &QLocalSocket::readyRead, &window, request);
            request();
        }
    });
    window.resize(app.primaryScreen()->size());
    if (!book.isEmpty())
        window.openBook(book);
    else if (external)
        window.showError(strings::get("pocketbook.no_book"));
    window.showFullScreen();
    return app.exec();
}

#include "main.moc"
