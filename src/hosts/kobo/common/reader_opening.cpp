#include "app/reader/window/opening.h"
#include "reader_coordinator.h"
#include "book_menu.h"
#include "engine_positions.h"
#include "home_sleep_screen.h"
#include "library_session.h"
#include "native_authorization.h"
#include "native_fallback.h"
#include "native_font_scale.h"
#include "native_lifecycle.h"
#include "native_progress.h"
#include "native_publication.h"
#include "native_symbol.h"
#include "native_tile_cover.h"
#include "orientation.h"
#include "progress_policy.h"
#include "reader_environment.h"
#include "reader_host_services.h"
#include "app/messages/opening_message.h"
#include "app/messages/recovery_message.h"
#include "storage/profile_database.h"
#include "hosts/kobo/display/screen_density.h"
#include "platform/api/reader_orientation.h"
#include "publication/book_provider.h"
#include "publication/local_resources.h"
#include "reading/appearance_settings.h"
#include "reading/reader_session.h"
#include "reading/rendering_mode.h"
#include "storage/annotation_database.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "storage/record_writer.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QScreen>
#include <utility>

namespace kobalt::nickel {
namespace {
void turnWithDiagnostics(Qt::ScreenOrientation target)
{
    const auto before = shownOrientation(QGuiApplication::primaryScreen());
    turnReaderScreen(target);
    const auto *screen = QGuiApplication::primaryScreen();
    const auto size = screen ? screen->size() : QSize();
    diagnostic("reader-orientation-turn",
               { { "before_orientation", int(before) },
                 { "target_orientation", int(target) },
                 { "shown_orientation", int(shownOrientation(screen)) },
                 { "screen_width", size.width() },
                 { "screen_height", size.height() } },
               false);
}

// Until the modal is visible, a second tap could navigate Nickel away from
// the book being opened. Leave power events and other windows alone.
class OpeningInput final : public QObject
{
public:
    explicit OpeningInput(QDialog *dialog) : QObject(dialog), dialog(dialog)
    {
        qApp->installEventFilter(this);
    }

    bool eventFilter(QObject *target, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::TouchBegin: {
            const auto *widget = qobject_cast<QWidget *>(target);
            return widget && dialog && !dialog->isVisible() && dialog->parentWidget()
                    && widget->window() == dialog->parentWidget()->window();
        }
        default:
            return false;
        }
    }

private:
    QPointer<QDialog> dialog;
};
} // namespace

// A profile path as the user finds it on the Kobo's storage over USB.
QString ReaderCoordinator::usbPath(QString path)
{
    if (path.startsWith(QLatin1String("/mnt/onboard/")))
        path.remove(0, int(qstrlen("/mnt/onboard/")));
    return path;
}

bool ReaderCoordinator::begin(const RetainOpening &retainOpening, LibraryOpening opening)
{
    QElapsedTimer openingStarted;
    openingStarted.start();
    if (updating)
        return true;
#ifdef KOBALT_PACKAGE_READER
    // A verified, previously accepted release can retain the tap while
    // its font files are prepared. Other startup consumers still wait.
    if (environment_.validation == Validation::CheckingAssets) {
        if (!environment_.verifiedOpeningPendingFonts)
            return false;
    } else if (environment_.validation != Validation::Ready) {
        return environment_.validation != Validation::Failed;
    }
#endif
    if (!available() || !environment_.interface() || !environment_.assetsAvailable())
        return false;
    if (lifecycle->blocked() || lifecycle->draining)
        return true;
    if (!bindings_.enabled() || kobalt::NativeLifecycle::suspended())
        return false;
    // Ignore another opening while this request owns the modal loading UI.
    if (!library.isNull() || busy || run.reader || run.fallbackAlert)
        return true;
    auto request = retainOpening();
    if (!request)
        return false;
    if (!readerBookFormatSupported(request->volume()))
        return false;
    run.cpus.acquire();
    run.openingDiagnostics = std::make_unique<OpeningDiagnostics>();
    // A preload that is still running gives way to the book that was tapped.
    // One that finished is the kept book in run.session.
    cancelPreload();
    run.opening = std::move(request);
    run.libraryOpening = std::move(opening);
    busy = true;
    watch();
    run.openingTimer = openingStarted;
    run.openingTimings = qt::object({ { "handoff_ms", double(openingStarted.elapsed()) } });
    const auto preferences = run.prepareLoading(environment_);
    connect(run.loading->window(), &QDialog::rejected, this, [this] { cancelOpening(); });
    run.openingInput = new OpeningInput(run.loading->window());
    if (bindings_.beginOpeningFeedback && !run.libraryOpening.fromLibrary)
        bindings_.beginOpeningFeedback(run.loading->window(), run.libraryOpening.tap.press);
    const auto epoch = generation;
    const QPointer<ReaderCoordinator> guard(this);
    environment_.whenOpeningFontsReady([guard, epoch, preferences] {
        if (guard && epoch == guard->generation && guard->busy && guard->run.opening
            && guard->run.loading && guard->run.loading->window())
            guard->showLoading(preferences);
    });
    return true;
}

QJsonObject ReaderCoordinator::ReadingRun::prepareLoading(const ReaderEnvironment &environment)
{
    QWidget *background = QApplication::activeWindow();
    for (auto *window : QApplication::topLevelWidgets())
        if (window->isVisible() && window->inherits("MainWindowView")) {
            background = window;
            break;
        }
    interface = environment.interface();
    const auto settings = storage::readPreferencesOnly(environment.paths.preferences());
    const auto preferences = settings.object;
    const bool openingDark = preferences.value("dark_mode").toBool(false);
    loading = interface->createOpeningSurface(background, openingDark,
                                              readerHostServices().display.presentation);
    const bool showCover = (settings.status == storage::ReadStatus::Ok
                            || settings.status == storage::ReadStatus::Missing)
            && preferences.value("show_opening_cover").toBool(true);
    const auto mode = renderingMode::effective(renderingMode::fromPreferences(preferences));
    screen = openingScreen(mode, showCover);
    loading->setCover(nativeOpeningCover(opening->volume(), screen));
    return preferences;
}

void ReaderCoordinator::ReadingRun::openingStep(const char *name) const
{
    diagnostic("opening-step",
               { { "step", QString::fromLatin1(name) },
                 { "elapsed_ms", double(openingTimer.elapsed()) } });
}

bool ReaderCoordinator::configureLoading(QJsonObject &preferences)
{
    kobalt::markMemoryBase();
    if (!kobalt::ui::initializeOpeningFonts(environment_.assets)) {
        missingAssets(environment_.assetsAvailable());
        return false;
    }
    run.openingStep("fonts");
    run.interface->setDensity(currentScreenDensity());
    run.interface->setLargeText(nativeFontScale());
    // The reader saves the migration when it opens.
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    run.openingStep("screen");
    ui::setInterfaceWeight(ui::heavierTextSteps);
    return true;
}

void ReaderCoordinator::showLoading(QJsonObject preferences)
{
    ignoreNativeFontScale(run.loading->window());
    if (!configureLoading(preferences))
        return;
    ui::setInterfaceAddedWeight(preferences.value("ui_added_weight").toInt());
    run.startProgress();
    run.openingStep("surface");
    const auto epoch = generation;
    run.loading->afterFirstPaint([this, epoch] {
        if (epoch != generation || !busy || !run.loading)
            return;
        const auto elapsed = double(run.openingTimer.elapsed());
        run.openingTimings["first_frame_ms"] = elapsed;
        run.openingTimings["loading_frame_ms"] = elapsed;
        diagnostic("opening-first-frame", { { "elapsed_ms", elapsed } });
    });
    // A loading paint can block Nickel on the display driver even after the
    // worker has finished. Only expose the dialog while loading is pending.
    auto *dialog = run.loading->window();
    auto *delay = new QTimer(dialog);
    delay->setTimerType(Qt::PreciseTimer);
    delay->setSingleShot(true);
    connect(delay, &QTimer::timeout, this, [this, epoch, preferences, delay] {
        if (epoch != generation || !busy || !run.loading || lifecycle->blocked()
            || lifecycle->draining || NativeLifecycle::suspended())
            return;
        const QPointer<QDialog> window = run.loading->window();
        if (!window)
            return;
        const bool showing = window->isVisible();
        const int progressDelay = openingProgressDelay(run.sinceOpeningRelease());
        const int remaining = showing ? progressDelay : run.loadingDelay();
        if (remaining > 0) {
            delay->start(remaining);
            return;
        }
        run.showLateControls(preferences, progressDelay == 0);
        if (progressDelay > 0)
            delay->start(progressDelay);
        if (!showing && window) {
            window->show();
            if (window && window->isVisible())
                window->raise();
        }
    });
    // Leave Nickel's opener before touching its database.
    qt::invoke(
            this,
            [this, epoch, preferences, delay] {
                if (epoch != generation || !busy || !run.opening || !run.loading)
                    return;
                if (lifecycle->blocked() || lifecycle->draining || NativeLifecycle::suspended()
                    || !run.loading->window()) {
                    cancelOpening();
                    return;
                }
                delay->start(run.loadingDelay());
                startLoading(preferences);
            },
            Qt::QueuedConnection);
}

void ReaderCoordinator::startLoading(QJsonObject preferences)
{
    measureEventDelay("start-loading");
    run.openingStep("start-loading");
    QString nextIdentity, nextPath;
    const auto route = readerBookCandidateRoute(run.opening->volume(), &nextIdentity, &nextPath);
    run.openingTimings["candidate_ms"] = double(run.openingTimer.elapsed());
    if (route == ReaderBookRoute::Unsupported) {
        returnToNickel();
        return;
    }
    const bool prepared = run.session && nextIdentity == run.identity && nextPath == run.filePath;
    run.retainedOpening = prepared;
    const bool discardRetained = run.session && !prepared;
    run.identity = nextIdentity;
    const auto values = symbol<QVariantMap (*)(const void *)>("_ZNK6Volume11getDbValuesEv");
    homeSleep->setOpeningBook(nextIdentity, values ? values(run.opening->volume()) : QVariantMap());
    run.filePath = nextPath;
    const bool armed =
            storage::writeJson(activePath, kobalt::qt::object({ { "book", run.identity } }));
    run.openingStep("armed");
    if (!armed || !authorization->begin(run.identity)) {
        if (!armed)
            diagnostic("session-arm-failed", {}, DiagnosticSeverity::Error);
        returnToNickel();
        return;
    }
    run.openingStep("authorized");
    if (discardRetained) {
        // The last document releases the font manager. Give the next book
        // its own empty session first so unchanged fonts stay registered.
        // Closing for USB still releases both sessions and their mappings.
        if (route == ReaderBookRoute::Direct && !preparedSession) {
            auto fonts = environment_.fonts();
            if (fonts == run.session->fontInputs())
                preparedSession = std::make_unique<ReaderSession>(std::move(fonts),
                                                                  environment_.placeholderFamily());
        }
        if (run.sourceLease)
            run.sourceLease->cancel();
        run.session.reset();
        run.sourceLease.reset();
    }
    prepareOpening(route, preferences);
}

void ReaderCoordinator::returnToNickel()
{
    auto fallback = std::move(run.opening);
    release();
    run.openingDiagnostics.reset();
    if (fallback && !lifecycle->blocked() && !lifecycle->draining && !NativeLifecycle::suspended())
        fallback->openStock();
}

void ReaderCoordinator::missingAssets(bool assetsReady)
{
    kobalt::diagnostic(assetsReady ? "interface-fonts-unavailable" : "assets-unavailable");
    const bool filesystemRecovery =
            !assetsReady && environment_.assets.hasFilesystemRecoveryFiles();
    if (filesystemRecovery) {
        kobalt::diagnostic("asset-filesystem-recovery");
    }
    auto fallback = std::move(run.opening);
    release();
    run.fallbackAlert =
            kobalt::showMissingAssetsAlert(QStringLiteral(KOBALT_VERSION), filesystemRecovery);
    if (!run.fallbackAlert) {
        kobalt::diagnostic("assets-alert-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
        status("stock");
        run.openingDiagnostics.reset();
        if (fallback && !lifecycle->blocked() && !lifecycle->draining
            && !kobalt::NativeLifecycle::suspended()) {
            fallback->openStock();
        }
        return;
    }
    busy = true;
    watch();
    const auto epoch = generation;
    connect(run.fallbackAlert.data(), &QDialog::finished, this, [this, epoch] {
        if (epoch == generation) {
            busy = false;
            run.fallbackAlert.clear();
            status("ready");
        }
    });
    status("assets-unavailable");
    run.openingDiagnostics.reset();
}

void ReaderCoordinator::retryOpeningWorker(const char *worker, std::function<void()> retry)
{
    diagnostic("opening-worker-unavailable",
               { { "worker", QString::fromLatin1(worker) }, { "retry", bool(retry) } },
               DiagnosticSeverity::Warning);
    if (!retry) {
        fail(strings::get("opening.resources_detail"), OpeningFallback::Resources);
        return;
    }
    const auto epoch = generation;
    qt::later(500, this, [this, epoch, retry = std::move(retry)] {
        if (epoch != generation || !busy || !run.opening || !run.loading || run.reader)
            return;
        if (lifecycle->blocked() || lifecycle->draining || NativeLifecycle::suspended()) {
            cancelOpening();
            return;
        }
        // A revocation disposes of the opening. A deferred check can also
        // mean that Nickel's database is busy, not that the EPUB is broken.
        if (!authorization->checkNow()) {
            if (epoch == generation && !lifecycle->draining && run.opening
                && !authorization->invalidated())
                fail(strings::get("reader_controller.native_authorization_is_unavailable"),
                     OpeningFallback::Resources);
            return;
        }
        retry();
    });
}

void ReaderCoordinator::prepareOpening(kobalt::ReaderBookRoute candidate, QJsonObject preferences,
                                       bool retry)
{
    // Nickel initializes its own database and imports books during startup.
    // Wait until a reading request, after Nickel returns from its opener,
    // before opening our database or importing the profile's saved files.
    if (!profilePrepared || storage::profileNeedsCheck()) {
        if (!storage::tryStartWriterThread()) {
            std::function<void()> again;
            if (retry)
                again = [this, candidate, preferences] {
                    prepareOpening(candidate, preferences, false);
                };
            retryOpeningWorker("profile", std::move(again));
            return;
        }
        kobalt::storage::ProfileRecovery recovery;
        {
            DiagnosticOperation preparation("prepare-profile");
            profilePrepared = storage::prepareProfile(environment_.paths, &recovery);
        }
        if (!profilePrepared) {
            using Problem = storage::ProfileRecovery::Problem;
            const auto fallback = recovery.problem == Problem::Backup ? OpeningFallback::Backup
                    : recovery.problem == Problem::Write         ? OpeningFallback::DatabaseWrite
                    : recovery.problem == Problem::FreshDatabase ? OpeningFallback::FreshDatabase
                                                                 : OpeningFallback::Storage;
            fail(profileProblemMessage(recovery.problem), fallback);
            return;
        }
        if (recovery.database)
            historyProfile.reset();
        // Profile preparation can replace damaged settings with defaults.
        preferences = kobalt::storage::readPreferences(environment_.paths.preferences()).object;
        if (recovery.needsNotice())
            pendingNotice = kobalt::profileRecoveryNotice(recovery);
    }
    if (!historyProfile && kobalt::annotationDatabaseEnabled()) {
        QString error;
        if (profilePrepared)
            historyProfile =
                    kobalt::ReadingHistory::openProfile(environment_.paths.directory, &error);
        if (!historyProfile) {
            fail(error == "profile-in-use" ? strings::get("error.profile_already_in_use")
                                           : strings::get("error.saved_data_unavailable"));
            return;
        }
    }
    status("loading");
    const bool assetsReady = environment_.assetsAvailable();
    bool fontsChanged = false;
    // Loaded faces stay valid until USB releases the assets. Loading them again
    // would read and hash the same files and reset the private text caches.
    if (!interfaceFontsLoaded || !assetsReady)
        interfaceFontsLoaded = assetsReady
                && kobalt::ui::initializeInterfaceFonts(environment_.assets, &fontsChanged);
    if (!interfaceFontsLoaded) {
        missingAssets(assetsReady);
        return;
    }
    if (fontsChanged) {
        run.loading->refreshFonts();
    }
    run.openingStep("interface-fonts");
    QString identity, path;
    const BookProvider *provider = nullptr;
    auto inspected = std::make_shared<InspectedSource>();
    const auto route = candidate == kobalt::ReaderBookRoute::Direct
            ? kobalt::readerBookRoute(run.opening->volume(), &identity, &path, &provider,
                                      inspected.get())
            : candidate;
    if (route == kobalt::ReaderBookRoute::Protected) {
        fail(QString(), kobalt::OpeningFallback::Protected);
    } else if (route == kobalt::ReaderBookRoute::Remembered) {
        fail(QString(), kobalt::OpeningFallback::Remembered);
    } else if (route == kobalt::ReaderBookRoute::Failed) {
        fail(strings::get("opening.failed"));
    } else if (route != kobalt::ReaderBookRoute::Direct || !provider || identity != run.identity
               || path != run.filePath) {
        fail(strings::get(
                "reader_controller.native_publication_does_not_match_the_opening_request"));
    } else if (provider->input == BookProvider::Input::Document
               && provider == BookProviders::builtIn().resolve({ path })) {
        // Use the same identity, parser and local progress as the Library.
        // Nickel's chapter paths and EPUB position writer do not apply here.
        if (!authorization->checkNow()) {
            if (!lifecycle->draining)
                fail(strings::get("reader_controller.native_authorization_is_unavailable"));
            return;
        }
        std::shared_ptr<NativeOpening> request = std::move(run.opening);
        release();
        run.openingDiagnostics.reset();
        const auto fallback = [this, request, epoch = generation] {
            if (generation == epoch && idle() && !lifecycle->blocked()
                && !NativeLifecycle::suspended())
                request->openStock();
        };
        showLibraryPage();
        if (!library) {
            fallback();
            return;
        }
        // Return an unsupported file (e.g. non-UTF-8 TXT) to its original reader.
        library->documentFallback = fallback;
        library->openDocument(path);
    } else {
        run.openingStep("route");
        run.orientation = std::make_unique<kobalt::ReaderOrientation>(
                kobalt::nativeOrientationSensor(), turnWithDiagnostics, kobalt::ownReaderRotation,
                kobalt::NativeLifecycle::pinScreenActive);
        run.orientation->configure(preferences);
        run.statePath = environment_.paths.bookState(run.identity);
        load(preferences, *provider, std::move(inspected));
    }
}

void ReaderCoordinator::ReadingRun::startProgress()
{
    retainedOpening = false;
    openingStage = OpeningStage::Content;
    openingPercent = -1;
    progressPainted = -1000;
    updateOpening(OpeningStage::Content, 0);
}

int ReaderCoordinator::ReadingRun::loadingDelay() const
{
    return openingScreenDelay(screen, openingStage, openingTimer.elapsed(), sinceOpeningRelease(),
                              retainedOpening || !opening);
}

qint64 ReaderCoordinator::ReadingRun::sinceOpeningRelease() const
{
    const auto &release = libraryOpening.tap.release;
    return release.isValid() ? release.elapsed() : openingTimer.elapsed();
}

void ReaderCoordinator::ReadingRun::showLateControls(const QJsonObject &preferences, bool slow)
{
    const auto &press = libraryOpening.tap.press;
    if (!slow && screen == OpeningScreen::Splash) {
        if (!preferences.value("dark_mode").toBool())
            loading->window()->setProperty("kobalt_opening_logo", true);
        diagnostic("opening-logo",
                   { { "stage", int(openingStage) },
                     { "release_ms", double(sinceOpeningRelease()) },
                     { "tap_ms", press.isValid() ? double(press.elapsed()) : -1.0 } });
        return;
    }
    loading->window()->setProperty("kobalt_opening_logo", QVariant());
    diagnostic(slow ? "opening-slow" : "opening-controls-late",
               { { "tap_ms", double(press.isValid() ? press.elapsed() : openingTimer.elapsed()) },
                 { "release_ms", double(sinceOpeningRelease()) } });
    NativeFontScaleScope building;
    loading->prepareControls(preferences, slow ? OpeningControls::Slow : OpeningControls::Waiting);
    loading->setProgress(
            kobalt::openingProgressPercent(openingStage, openingPercent, openingTimer.elapsed()));
}

void ReaderCoordinator::ReadingRun::updateOpening(kobalt::OpeningStage stage, int percent)
{
    if (!loading || int(stage) < int(openingStage))
        return;
    percent = qBound(0, percent, 100);
    const bool changedStage = stage != openingStage;
    if (!changedStage && percent <= openingPercent)
        return;
    // Limit display work on e-ink. Stage changes and completion are immediate.
    const auto now = openingTimer.elapsed();
    if (!changedStage && percent != 100 && now - progressPainted < 200)
        return;
    if (changedStage || percent == 100)
        kobalt::diagnostic("opening-stage",
                           kobalt::qt::object({ { "stage", int(stage) },
                                                { "percent", percent },
                                                { "elapsed_ms", double(now) } }));
    openingStage = stage;
    openingPercent = percent;
    progressPainted = now;
    // A progress repaint can hold the next E Ink update for hundreds of
    // milliseconds. Leave the first refresh for the page on short openings.
    if (now >= 1000)
        loading->showProgress(kobalt::openingProgressPercent(stage, percent, now));
}

void ReaderCoordinator::hideLoading()
{
    if (bindings_.endOpeningFeedback)
        bindings_.endOpeningFeedback(run.reader && !busy);
    if (!run.reader && readerPage && readerPage->heldPage())
        releaseReaderPage();
    if (run.openingInput)
        qApp->removeEventFilter(run.openingInput);
    if (run.loading) {
        if (auto *window = run.loading->window())
            window->disconnect(this);
        run.loading.reset();
    }
}

void ReaderCoordinator::cancelOpening()
{
    // The loading dialog has already uncovered the previous frame. Give the
    // page back to the Library before disposal can pop it while a hidden
    // reader finishes saving. The reader is gone before openLibrary runs.
    if (run.libraryOpening.fromLibrary && readerPage && readerPage->heldPage()
        && !lifecycle->blocked() && !NativeLifecycle::suspended())
        libraryPage = std::move(readerPage);
    const auto cancelled = [this] {
        if (run.libraryOpening.fromLibrary)
            openLibrary();
        // Sleep, USB or a disabled tab can prevent the Library from opening.
        if (libraryPage && library.isNull()) {
            preparedControls.reset();
            libraryPage.reset();
        }
    };
    if (run.reader && busy) {
        disposeForTransition(cancelled);
        return;
    }
    release();
    run.openingDiagnostics.reset();
    status("cancelled");
    cancelled();
}

void ReaderCoordinator::fail(const QString &reason, kobalt::OpeningFallback state,
                             bool publicationRejected)
{
    const bool automatic = state == kobalt::OpeningFallback::Protected
            || state == kobalt::OpeningFallback::Remembered;
    const bool protectedBook = state == kobalt::OpeningFallback::Protected;
    kobalt::diagnostic(protectedBook       ? "opening-protected-handoff"
                               : automatic ? "opening-remembered-handoff"
                                           : "opening-failed",
                       { { "error_code", kobalt::diagnosticErrorCode(reason) } });
    auto fallback = std::move(run.opening);
    // Keep the splash on screen while releasing failed loading resources.
    auto view = std::move(run.loading);
    if (view && view->window()) {
        view->window()->setProperty("kobalt_opening_logo", QVariant());
        view->window()->disconnect(this);
    }
    release(false);
    status("stock", reason);
    run.openingDiagnostics.reset();
    run.loading = std::move(view);
    if (fallback && run.loading && !lifecycle->blocked() && !lifecycle->draining
        && !kobalt::NativeLifecycle::suspended()) {
        const auto epoch = generation;
        const auto retained =
                std::make_shared<std::unique_ptr<kobalt::NativeOpening>>(std::move(fallback));
        busy = true;
        watch();
        if (!run.loading->window()->isVisible()) {
            run.loading->window()->show();
            run.loading->window()->raise();
        }
        run.loading->showFallback(state, readerBrandName(readerBrand()));
        run.fallbackAlert = run.loading->window();
        kobalt::bindReaderFallback(
                this, run.fallbackAlert,
                [this, epoch, retained, publicationRejected] {
                    if (epoch != generation)
                        return;
                    busy = false;
                    run.fallbackAlert.clear();
                    hideLoading();
                    const bool allowed = !lifecycle->blocked() && !lifecycle->draining
                            && !kobalt::NativeLifecycle::suspended() && authorization->checkNow();
                    authorization->end();
                    if (allowed) {
                        if (publicationRejected)
                            kobalt::rememberNativeBook(run.identity, run.filePath, false);
                        (*retained)->openStock();
                    }
                },
                automatic ? 3000 : -1);
        if (run.fallbackAlert)
            connect(run.fallbackAlert.data(), &QDialog::finished, this, [this, epoch](int result) {
                if (epoch == generation) {
                    busy = false;
                    run.fallbackAlert.clear();
                    hideLoading();
                    authorization->end();
                    if (result == QDialog::Rejected && run.libraryOpening.fromLibrary)
                        openLibrary();
                }
            });
    } else {
        hideLoading();
        authorization->end();
    }
}

void ReaderCoordinator::load(const QJsonObject &globalPreferences, const BookProvider &provider,
                             std::shared_ptr<InspectedSource> inspected)
{
    if (kobalt::NativeLifecycle::suspended()) {
        cancelOpening();
        return;
    }
    run.orientation->start(kobalt::shownOrientation(QGuiApplication::primaryScreen()));
    // Check Nickel on every opening, before a provider or cached book can be used.
    if (!authorization->checkNow()) {
        if (!lifecycle->draining)
            fail(strings::get("reader_controller.native_authorization_is_unavailable"));
        return;
    }
    QString error;
    run.nativePublication = std::make_unique<kobalt::NativePublication>(provider);
    if (!run.nativePublication->open(
                run.opening->volume(), run.opening->bookmark(), &error,
                bindings_.publicationKeys ? bindings_.publicationKeys(*run.opening) : nullptr,
                inspected.get())) {
        fail(error);
        return;
    }
    if (run.nativePublication->identity() != run.identity
        || run.nativePublication->path() != run.filePath) {
        if (bindings_.publicationMismatch)
            bindings_.publicationMismatch(*run.nativePublication, run.identity, run.filePath);
        fail(strings::get(
                "reader_controller.native_publication_does_not_match_the_opening_request"));
        return;
    }
    run.openingStep("publication");
    run.sourceLease = std::make_shared<kobalt::SourceLease>();
    inspected->leaseGeneration = run.sourceLease->generation();
    inspected->providerCacheKey = provider.cacheKey();
    inspected->allowDocumentCache = provider.allowsDiskCache();
    findMovedBook(globalPreferences, true, std::move(inspected));
}

void ReaderCoordinator::findMovedBook(const QJsonObject &globalPreferences, bool mayRetry,
                                      std::shared_ptr<const InspectedSource> inspected)
{
    if (!mayRetry && !sameBook()) {
        fail(strings::get("reader_controller.native_publication_service_closed"));
        return;
    }
    const auto stored = storage::readBookState(environment_.paths, run.identity, run.statePath);
    if (stored.status != storage::ReadStatus::Missing) {
        loadResources(globalPreferences, true, std::move(inspected));
        return;
    }
    if (!lastBook)
        lastBook = std::make_unique<storage::RecordWriter>();
    QPointer<ReaderCoordinator> guard(this);
    const auto epoch = generation;
    const bool queued = lastBook->tryPost([guard, epoch, globalPreferences, inspected,
                                           paths = environment_.paths, identity = run.identity] {
        const auto result = storage::readOpeningBookState(paths, identity,
                                                          inspected->publication.fingerprint());
        const bool ok = result.status == storage::ReadStatus::Ok
                || result.status == storage::ReadStatus::Missing;
        qt::invoke(
                qApp,
                [guard, epoch, globalPreferences, inspected, ok] {
                    if (!guard || epoch != guard->generation || !guard->busy || !guard->run.opening
                        || !guard->run.loading || guard->run.reader)
                        return;
                    if (guard->lifecycle->blocked() || guard->lifecycle->draining
                        || NativeLifecycle::suspended()) {
                        guard->cancelOpening();
                        return;
                    }
                    guard->run.openingStep("moved-book");
                    // A failed copy can leave the destination missing. Opening
                    // it as a new book would lose the original reading position.
                    if (!ok) {
                        guard->fail(strings::get("error.saved_data_unavailable"));
                        return;
                    }
                    guard->loadResources(globalPreferences, true, inspected);
                },
                Qt::QueuedConnection);
        return true;
    });
    if (!queued) {
        std::function<void()> again;
        if (mayRetry)
            again = [this, globalPreferences, inspected] {
                findMovedBook(globalPreferences, false, inspected);
            };
        retryOpeningWorker("moved-book", std::move(again));
    }
}

void ReaderCoordinator::loadResources(const QJsonObject &globalPreferences, bool mayRetry,
                                      std::shared_ptr<const InspectedSource> inspected)
{
    if (!mayRetry && !sameBook()) {
        fail(strings::get("reader_controller.native_publication_service_closed"));
        return;
    }
    auto resources = run.nativePublication->resources(run.sourceLease);
    if (!resources) {
        std::function<void()> again;
        if (mayRetry)
            again = [this, globalPreferences, inspected] {
                loadResources(globalPreferences, false, inspected);
            };
        retryOpeningWorker("publication", std::move(again));
        return;
    }
    run.openingTimings["prepare_ms"] = run.openingTimer.elapsed();
    run.layoutStarted = run.openingTimer.elapsed();
    const auto stored =
            kobalt::storage::readBookState(environment_.paths, run.identity, run.statePath);
    if (stored.status != kobalt::storage::ReadStatus::Ok
        && stored.status != kobalt::storage::ReadStatus::Missing) {
        fail(strings::get("error.saved_data_unavailable"));
        return;
    }
    run.openingStep("book-state");
    auto saved = stored.object;
    if (saved.value("book").toString() != run.identity)
        saved = {};
    run.nativeProgress = std::make_unique<kobalt::NativeProgress>(
            run.identity, isKoboCloudBook(run.opening->volume()));
    run.diskBaseline = run.nativeProgress->readOpening();
    const auto savedBaseline =
            kobalt::ReadingProgress::fromJson(saved.value("nickel_progress").toObject());
    const bool hasLocal = !saved.value("position").toString().isEmpty();
    const bool unread = kobalt::resetNativeUnread(saved, run.diskBaseline);
    const bool preferNative = kobalt::preferNativeProgress(run.diskBaseline, savedBaseline);
    const bool retry =
            !unread && !preferNative && retryLegacyCfi(run.diskBaseline, savedBaseline, saved);
    const bool useNative = unread || preferNative || retry;
    kobalt::diagnostic("opening-native-progress",
                       { { "has_local", hasLocal },
                         { "native_valid", run.diskBaseline.valid },
                         { "baseline_valid", savedBaseline.valid },
                         { "same_position", run.diskBaseline.samePosition(savedBaseline) },
                         { "newer",
                           run.diskBaseline.valid && savedBaseline.valid
                                   && run.diskBaseline.modified > savedBaseline.modified },
                         { "unread", unread },
                         { "retry_legacy_cfi", retry },
                         { "use_native", useNative } });
    run.baseline = run.diskBaseline.valid ? run.diskBaseline : savedBaseline;
    const auto localFallbackPosition =
            useNative && !unread ? saved.value("position").toString() : QString();
    if (useNative) {
        saved.remove("position");
        saved.remove("finished_position");
    }
    if (!run.session)
        run.session = takePreparedSession();
    const auto originalAppearance = saved;
    QJsonObject temporaryAppearance;
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
    if (useBenchmarkTypography(run.identity))
        temporaryAppearance = kobalt::appearance::benchmarkTypography();
#endif
    auto preferences = kobalt::appearance::readerPreferences(globalPreferences, saved);
    if (!temporaryAppearance.isEmpty())
        kobalt::appearance::applyBenchmarkLayout(preferences);
    kobalt::renderingMode::apply(preferences);
    run.orientation->configure(preferences);
    saved["dark_mode"] = preferences.value("dark_mode").toBool(false);
    saved["bold_reading"] = preferences.value("bold_reading").toString("off");
    saved["avoid_wasteful_styling"] = preferences.value("avoid_wasteful_styling").toBool(true);
    const auto screen = QGuiApplication::primaryScreen()->size();
    const auto size = run.interface->readingViewport(screen, preferences);
    const auto nativeLocation = unread
            ? QString()
            : (useNative ? run.diskBaseline.location : run.nativePublication->location());
    run.session->setScreenSize(screen);
    const auto bookDefaults =
            kobalt::appearance::bookDefaults(preferences, run.session->marginLimit());
    const bool restart = run.diskBaseline.valid && run.diskBaseline.status == 2;
    run.session->setPublisherPageNumbers(preferences.value("publisher_page_numbers").toBool());
    run.session->open(
            { run.identity,
              run.filePath,
              size,
              saved,
              nativeLocation,
              run.sourceLease,
              std::move(resources),
              positionCodec(run.nativeProgress->isKoboCloud()
                            || nativeCfiStart(run.baseline.location) >= 0),
              environment_.paths.documentCache(),
              temporaryAppearance,
              originalAppearance,
              environment_.paths.directory + "/userstyle.css",
              bookDefaults,
              {},
              restart,
              environment_.paths.customPins(),
              dictionariesToPrepare(),
              true,
              {},
              localFallbackPosition,
              QT_VERSION < QT_VERSION_CHECK(6, 0, 0),
              false,
              false,
              std::move(inspected),
              true },
            [this](const kobalt::OpeningResult &outcome) {
                run.openingTimings["load_and_layout_ms"] =
                        run.openingTimer.elapsed() - run.layoutStarted;
                if (!outcome.ready()) {
                    fail(kobalt::openingMessage(outcome), kobalt::OpeningFallback::Failure,
                         outcome.rememberRejection());
                    return;
                }
                if (!sameBook()) {
                    fail(strings::get("reader_controller.native_publication_service_closed"));
                    return;
                }
                dictionariesPrepared = true;
                run.nativeProgress->setPackagePath(outcome.packagePath);
                run.expectedHash = run.session->sourceHash();
                run.openingTimings["resource_cache"] = run.session->resourceStats();
                showReader();
            },
            [this](kobalt::OpeningStage stage, int percent) { run.updateOpening(stage, percent); },
            {},
            [this] {
                if (run.loading)
                    run.loading->setReopening();
            });
}

} // namespace kobalt::nickel
