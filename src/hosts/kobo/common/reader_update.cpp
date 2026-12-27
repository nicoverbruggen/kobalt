#ifdef KOBALT_PACKAGE_READER
#  include "reader_coordinator.h"
#  include "library_session.h"
#  include "native_lifecycle.h"
#  include "native_authorization.h"
#  include "native_fallback.h"
#  include "native_publication.h"
#  include "native_recent.h"
#  include "update_return.h"
#  include <QApplication>
#  include <QDateTime>
#  include <QEvent>
#  include "native_progress.h"
#  include "reader_environment.h"
#  include "hosts/kobo/display/screen_density.h"
#  include "app/reader_window.h"
#  include "native_sync_network.h"
#  include "support/diagnostics.h"
#  include "support/qt_compat.h"
#  include "reading/reader_session.h"
#  include "support/strings.h"
#  include "validation_book.h"
#  include "update_window.h"
#  include "update_wifi.h"
#  include <QGuiApplication>
#  include <QScreen>
#  include <memory>
#  include <utility>

namespace kobalt::nickel {
CheckForUpdate ReaderCoordinator::updateCheck()
{
    if (!update::hasUpdateApi())
        return {};
    return [this](UpdateChannel channel, UpdateCheckMode mode, UpdateOffer offer) {
        const auto epoch = generation;
        auto *network = new NativeSyncNetwork(NativeProgress::syncQuery());
        network->setParent(run.reader);
        auto ready = [this, network, epoch, offer, channel](bool connected) {
            network->deleteLater();
            if (epoch != generation || !run.reader)
                return;
            if (!connected) {
                offer(strings::get("about.update_wifi_failed"), {});
                return;
            }
            environment_.updatePackage(
                    this, update::Operation::Check, {},
                    [this, epoch, offer, channel](update::Result result) {
                        if (epoch != generation || !run.reader)
                            return;
                        if (result.state != update::State::Available) {
                            if (result.state == update::State::Failed)
                                diagnostic("update-check-failed", { { "error", result.detail } },
                                           DiagnosticSeverity::Warning);
                            offer(strings::get(result.state == update::State::Current
                                                       ? "about.update_current"
                                                       : "about.update_failed"),
                                  {});
                            return;
                        }
                        offer(strings::get("about.available_notice").arg(result.detail),
                              [this, epoch, channel, receipt = result.releaseId] {
                                  qt::later(0, this, [this, epoch, receipt, channel] {
                                      if (epoch == generation && run.reader)
                                          installUpdate(receipt, channel);
                                  });
                              });
                    },
                    {}, channel);
        };
        if (mode == UpdateCheckMode::Automatic)
            ready(network->connected());
        else
            network->prepare(true, std::move(ready));
    };
}

std::function<void(std::function<void()>)> ReaderCoordinator::finishMigrationOnFirstPage()
{
    if (environment_.profileMigrationFinished)
        return {};
    return [this](std::function<void()> afterPage) {
        environment_.finishProfileMigration();
        afterPage();
    };
}

bool ReaderCoordinator::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::MouseButtonPress
        || event->type() == QEvent::KeyPress)
        cancelUpdateReturn();
    return false;
}

void ReaderCoordinator::cancelUpdateReturn()
{
    if (!awaitingReturn)
        return;
    diagnostic("installation-return-end", { { "ticket", !returnTicket.isEmpty() } });
    awaitingReturn = false;
    returnTicket.clear();
    qApp->removeEventFilter(this);
}

void ReaderCoordinator::tryUpdateReturn()
{
    if (!awaitingReturn || validationWindow || returnTicket.isEmpty() || !run.session)
        return;
    const auto ticket = returnTicket;
    cancelUpdateReturn();
    const auto skipped = [](const char *why) {
        diagnostic("installation-return-skipped", { { "reason", why } });
    };
    if (generation || !startupReady || !idle() || updating || !available() || !bindings_.enabled()
        || lifecycle->blocked() || NativeLifecycle::suspended()
        || !NativeLifecycle::stockStorageGeneration() || !NativeLifecycle::importIdle())
        return skipped("busy");
    if (!canReturnToBook())
        return skipped("screen");
    if (returnHash.isEmpty() || returnHash != run.session->sourceHash())
        return skipped("saved-state");
    LibraryOpening opening;
    const UpdateReturn book{ run.identity, run.filePath, authorization->currentAccountKey(),
                             run.session->sourceHash() };
    if (!book.matches(ticket, QDateTime::currentMSecsSinceEpoch(), opening.fromLibrary))
        return skipped("ticket");
    const auto identity = run.identity;
    const bool dispatched = openRecentVolume(identity, this, recentAction, opening);
    diagnostic("installation-return", { { "dispatched", dispatched } });
}

void ReaderCoordinator::closeValidationWindow()
{
    if (validationWindow) {
        validationWindow->accept();
        validationWindow.clear();
    }
}

void ReaderCoordinator::finishValidationWindow()
{
    if (!validationWindow)
        return;
    const int rest = UpdateWindow::minimumMs - int(validationWindow->shown.elapsed());
    if (rest <= 0) {
        closeValidationWindow();
        return;
    }
    // Sleep, USB and shutdown can still close it sooner.
    auto *window = validationWindow.data();
    qt::later(rest, window, [guard = QPointer<ReaderCoordinator>(this), window] {
        if (guard && guard->validationWindow == window) {
            guard->closeValidationWindow();
            guard->tryUpdateReturn();
        }
    });
}

bool ReaderCoordinator::canShowValidation() const
{
    return !library && !updating && !busy && !run.reader && !lifecycle->blocked()
            && !lifecycle->draining && !NativeLifecycle::suspended();
}

void ReaderCoordinator::showValidationWindow()
{
    NativeFontScaleScope building;
    ui::setDensity(currentScreenDensity());
    ui::setLargeText(nativeFontScale());
    auto *window = new UpdateWindow(UpdateWindow::Mode::Validation);
    validationWindow = window;
    connect(this, &QObject::destroyed, window, &QObject::deleteLater);
    window->coverScreen();
    window->show();
    window->raise();
    window->shown.start();
    qt::later(UpdateWindow::validationSeconds * 1000, window,
              [guard = QPointer<ReaderCoordinator>(this), window] {
                  if (guard && guard->validationWindow == window)
                      guard->validationTimedOut();
              });
    diagnostic("installation-window", { { "assets_checked", environment_.assetsAvailable() } });
}

void ReaderCoordinator::validationTimedOut()
{
    cancelUpdateReturn();
    diagnostic("installation-timeout", { { "validation", int(environment_.validation) } },
               DiagnosticSeverity::Warning);
    // The sample passed and a worker confirms the installation. A failure here
    // could restore the previous version during that. Wait for its result
    // without the window, so that Nickel is available again.
    if (environment_.validation == Validation::Saving) {
        closeValidationWindow();
        return;
    }
    environment_.installationFailed(strings::get("native_ui.validation_timeout"));
    cancelPreload();
}

void ReaderCoordinator::validateInstallation()
{
    if (environment_.validation != Validation::Pending)
        return;
    // The window would hide Nickel's import, and the import slows the sample down.
    const bool importing = !validationWindow
            && NativeLifecycle::shouldWaitForImport(bindings_.sinceStartup.elapsed());
    if (importing || !canPreload() || !environment_.canValidateInstallation()) {
        // The asset check or the font read can still be running. Show the window meanwhile.
        if (!validationWindow && !importing && canShowValidation()
            && environment_.loadValidationFonts())
            showValidationWindow();
        // Resume an interrupted opening only after Nickel returns the screen
        // and verification has finished on the current mount.
        if (!validationQueued && !lifecycle->shuttingDown()) {
            validationQueued = true;
            qt::later(importing ? 250 : 1000, this, [this] {
                validationQueued = false;
                validateInstallation();
            });
        }
        return;
    }
    if (!loadInterfaceFonts()) {
        environment_.installationFailed(strings::get("native_ui.missing_assets_message")
                                                .arg(environment_.installation.version));
        return;
    }
    NativeFontScaleScope building;
    auto preferences = environment_.sampleSettings;
    prepareInterface(preferences);
    environment_.validation = Validation::Rendering;
    if (!validationWindow)
        showValidationWindow();

    // A real book cannot claim this session. Keep building its controls
    // behind the modal while the engine draws the sample in memory.
    preload.session =
            std::make_unique<ReaderSession>(environment_.fonts(), environment_.placeholderFamily());
    preload.lease = std::make_shared<SourceLease>();
    const auto lease = preload.lease;
    const QPointer<ReaderCoordinator> guard(this);
    openValidationBook(
            *preload.session, QGuiApplication::primaryScreen()->size(), environment_.sampleSettings,
            lease, [guard, lease](ValidationResult outcome) {
                if (!guard || guard->preload.lease != lease)
                    return;
                auto &self = *guard;
                auto &environment = self.environment_;
                const bool interrupted = self.lifecycle->blocked() || self.lifecycle->draining
                        || NativeLifecycle::suspended() || outcome == ValidationResult::Interrupted;
                diagnostic("installation-sample",
                           { { "outcome", int(outcome) }, { "interrupted", interrupted } });
                if (interrupted) {
                    self.cancelPreload();
                    return;
                }
                environment.validation = Validation::Saving;
                self.cancelPreload();
                if (outcome != ValidationResult::Opened) {
                    self.closeValidationWindow();
                    environment.installationFailed(
                            strings::get("native_ui.validation_book_failed"));
                    return;
                }
                environment.acceptInstallation(
                        guard, [guard](bool accepted, bool current, const QString &ticket) {
                            auto &self = *guard;
                            auto &environment = self.environment_;
                            if (!accepted || !current || ticket.isEmpty() || !self.validationWindow)
                                self.cancelUpdateReturn();
                            if (self.awaitingReturn)
                                self.returnTicket = ticket;
                            if (accepted && current)
                                self.finishValidationWindow();
                            else
                                self.closeValidationWindow();
                            if (!accepted) {
                                if (!current) {
                                    environment.validation = Validation::Pending;
                                    self.validateInstallation();
                                } else {
                                    environment.installationFailed(
                                            strings::get("native_ui.validation_save_failed"));
                                }
                                return;
                            }
                            environment.sampleSettings = {};
                            environment.validation = Validation::Ready;
                            if (!current)
                                return; // The remount verifies assets before resuming startup.
                            self.prepareReaderControls();
                            self.preloadLastBook();
                        });
            });
}

void ReaderCoordinator::verifyUpdateRestart(UpdateWindow *dialog, PackagePermit permit,
                                            const QString &ticket)
{
    // Let Nickel paint the restart notice first. Recheck after the delay so a
    // USB handoff cannot turn into a delayed reboot on a different mount.
    dialog->finish(strings::get("about.update_restart_detail"), false);
    qt::later(3000, this, [this, window = QPointer<UpdateWindow>(dialog), permit, ticket] {
        if (!window)
            return;
        const auto stopped = [window] {
            window->finish(strings::get("about.update_recovery"), true);
        };
        const auto restart = [this, window, permit, stopped](bool allowed) {
            if (window && (!allowed || !lifecycle->restartInstalledPackage(permit)))
                stopped();
        };
        const auto verify = [this, window, permit, stopped, restart, ticket](bool allowed) {
            if (!window)
                return;
            if (!allowed) {
                stopped();
                return;
            }
            environment_.updatePackage(
                    this, update::Operation::VerifyRestart, ticket,
                    [this, window, permit, stopped, restart](update::Result checked) {
                        if (!window)
                            return;
                        if (checked.state == update::State::Done)
                            lifecycle->whenPackageCanRestart(permit, restart);
                        else
                            stopped();
                    });
        };
        // The device can go to sleep before either check. The restart then
        // continues after the wake.
        lifecycle->whenPackageCanRestart(permit, verify);
    });
}

void ReaderCoordinator::installUpdate(const QString &receipt, UpdateChannel channel)
{
    if (updating || lifecycle->blocked() || lifecycle->draining)
        return;
    QString ticket;
    if (run.reader && run.nativePublication && run.nativePublication->isLocalEpub()) {
        const UpdateReturn book{ run.identity, run.filePath, authorization->currentAccountKey(),
                                 run.expectedHash };
        ticket = book.ticket(QDateTime::currentMSecsSinceEpoch(), run.libraryOpening.fromLibrary);
    }
    diagnostic("installation-return-request", { { "eligible", !ticket.isEmpty() } });
    updating = true;
    updateSaveFailed = false;
    // Closing the book can release a silent KOSync connection before
    // the download job takes it over.
    disposeForTransition([this, receipt, channel, ticket,
                          wifi = std::make_shared<UpdateWifiUse>()] {
        if (updateSaveFailed || lifecycle->blocked()) {
            updating = false;
            pendingNotice = { strings::get("about.check_update"),
                              strings::get("about.update_cancelled"), "updateCancelled" };
            return;
        }
        if (bindings_.goHome)
            bindings_.goHome();
        auto *window = new UpdateWindow;
        window->setFixedWidth(QGuiApplication::primaryScreen()->availableGeometry().width() * 4
                              / 5);
        connect(this, &QObject::destroyed, window, &QObject::deleteLater);
        window->show();
        window->raise();
        const auto resume = connect(window, &QDialog::finished, this, [this] { updating = false; });
        const auto download = [this, window, receipt, channel, resume, ticket](bool connected) {
            if (lifecycle->blocked() || lifecycle->draining) {
                window->finish(strings::get("about.update_cancelled"), true);
                return;
            }
            if (!connected) {
                window->finish(strings::get("about.update_wifi_failed"), true, true);
                return;
            }
            environment_.updatePackage(
                    window, update::Operation::Update, receipt,
                    [guard = QPointer<ReaderCoordinator>(this), window, resume, ticket,
                     permit = lifecycle->packagePermit()](update::Result result) {
                        if (!guard)
                            return;
                        if (result.state == update::State::Restart
                            || result.state == update::State::RecoveryRequired) {
                            // The installed files may no longer match the loaded reader.
                            // Closing the warning must not resume this process's profile.
                            QObject::disconnect(resume);
                            guard->lifecycle->holdChangedPackage();
                            if (result.state == update::State::RecoveryRequired) {
                                window->finish(strings::get("about.update_recovery"), true);
                                return;
                            }
                            guard->verifyUpdateRestart(window, permit, ticket);
                            return;
                        }
                        if (result.state == update::State::StorageFailed
                            || result.state == update::State::NoSpace) {
                            window->finish(strings::get(result.state == update::State::NoSpace
                                                                ? "about.update_space"
                                                                : "about.update_storage_failed"),
                                           true);
                            return;
                        }

                        const auto message = result.retryDownload
                                ? strings::get("about.update_download_failed")
                                : result.state == update::State::Current
                                ? strings::get("about.update_current")
                                : result.detail.isEmpty() ? strings::get("about.update_failed")
                                                          : result.detail;
                        window->finish(message, true, result.retryDownload);
                    },
                    [window](update::Phase phase, int percent) {
                        window->progress(phase, percent);
                    },
                    channel);
        };
        window->retry = [this, window, download] {
            if (lifecycle->blocked() || lifecycle->draining) {
                download(false);
                return;
            }
            // The offer or Retry can stay open past the idle timeout.
            // Reconnect silently behind the modal window, respecting
            // airplane mode. Only a confirmed download can do this.
            auto *network = new NativeSyncNetwork(NativeProgress::syncQuery());
            network->setParent(window);
            network->prepare(false, [network, download](bool connected) {
                network->deleteLater();
                download(connected);
            });
        };
        window->retry();
    });
}
} // namespace kobalt::nickel
#endif
