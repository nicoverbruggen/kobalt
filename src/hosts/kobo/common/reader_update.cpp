#ifdef KOBALT_PACKAGE_READER
#  include "reader_coordinator.h"
#  include "native_lifecycle.h"
#  include "native_progress.h"
#  include "reader_environment.h"
#  include "app/messages/recovery_message.h"
#  include "app/reader_window.h"
#  include "library_session.h"
#  include "native_sync_network.h"
#  include "support/diagnostics.h"
#  include "support/qt_compat.h"
#  include "reading/reader_session.h"
#  include "storage/profile_database.h"
#  include "storage/reader_storage.h"
#  include "storage/record_writer.h"
#  include "support/strings.h"
#  include "trial_book.h"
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

std::function<void(std::function<void()>)>
ReaderCoordinator::firstPageAcceptance(std::function<bool()> readerOpen)
{
    if (!environment_.presentationTrial.isEmpty()) {
        const auto epoch = generation;
        return [this, epoch, readerOpen](std::function<void()> afterAcceptance) {
            if (generation != epoch || lifecycle->blocked() || !readerOpen())
                return;
            environment_.acceptTrial(this, [this, epoch, afterAcceptance](bool accepted) {
                if (accepted) {
                    environment_.recordSuccessfulLaunch(NativeLifecycle::stockStorageGeneration);
                    environment_.finishProfileMigration();
                    if (generation == epoch && !lifecycle->blocked())
                        afterAcceptance();
                } else if (generation == epoch && !lifecycle->blocked()) {
                    recoverFailedTrial();
                }
            });
        };
    }
    if (!environment_.profileMigrationFinished) {
        // Without a trial, the first page from the migrated profile is enough.
        return [this](std::function<void()> afterPage) {
            environment_.finishProfileMigration();
            afterPage();
        };
    }
    return {};
}

void ReaderCoordinator::checkTrial()
{
    if (environment_.presentationTrial.isEmpty() || updating || trialPassed)
        return;
    // Sleep, USB or an opening can interrupt the check. Look again until the
    // version is accepted, here or by the first page of an opened book.
    if (!trialCheckQueued) {
        trialCheckQueued = true;
        qt::later(10000, this, [this] {
            trialCheckQueued = false;
            checkTrial();
        });
    }
    if (trialPreparing || !canPreload() || !environment_.assetsAvailable())
        return;
    if (!lastBook)
        lastBook = std::make_unique<storage::RecordWriter>();

    struct Prepared
    {
        storage::ProfileRecovery recovery;
        TrialBook book;
        bool profile = false, storage = false;
    };

    QPointer<ReaderCoordinator> guard(this);
    trialPreparing = lastBook->tryPost([guard, paths = environment_.paths,
                                        permit = NativeLifecycle::stockStorageGeneration()] {
        const auto result = std::make_shared<Prepared>();
        {
            // USB revokes storage before draining this same lock.
            std::lock_guard<std::mutex> storage(ReaderEnvironment::stockStorageWork());
            const auto current = [permit] {
                return permit && NativeLifecycle::stockStorageGeneration() == permit;
            };
            if (current()) {
                result->profile = storage::prepareProfile(paths, &result->recovery)
                        && storage::profileTransaction(paths.directory,
                                                       [](QSqlDatabase &) { return true; });
                result->book = prepareTrialBook(paths.directory + "/cache");
                result->storage = current();
            }
        }
        qt::invoke(
                qApp,
                [guard, result] {
                    if (!guard)
                        return;
                    auto &self = *guard;
                    self.trialPreparing = false;
                    if (!result->storage || self.environment_.presentationTrial.isEmpty()
                        || !self.canPreload())
                        return;
                    const auto &recovery = result->recovery;
                    if (!result->profile || recovery.recovered() || !result->book.source) {
                        diagnostic("trial-check-failed",
                                   { { "profile", result->profile },
                                     { "recovered", recovery.recovered() },
                                     { "book", bool(result->book.source) } },
                                   DiagnosticSeverity::Error);
                        self.recoverFailedTrial();
                        return;
                    }
                    if (recovery.needsNotice() && self.pendingNotice.message.isEmpty())
                        self.pendingNotice = profileRecoveryNotice(
                                recovery, usbPath(self.environment_.paths.directory + "/backups"));
                    self.profilePrepared = true;
                    self.openTrial(result->book);
                },
                Qt::QueuedConnection);
        return true;
    });
}

void ReaderCoordinator::openTrial(const TrialBook &book)
{
    markMemoryBase();
    preload.session = takePreparedSession();
    preload.lease = std::make_shared<SourceLease>();
    preload.started.start();
    QPointer<ReaderCoordinator> guard(this);
    const auto *session = preload.session.get();
    openTrialBook(*preload.session, book, QGuiApplication::primaryScreen()->size(), preload.lease,
                  [guard, session](TrialOpening outcome) {
                      if (!guard || guard->preload.session.get() != session)
                          return;
                      auto &self = *guard;
                      const bool current = !self.lifecycle->blocked() && !self.lifecycle->draining
                              && !NativeLifecycle::suspended();
                      diagnostic("trial-check-end",
                                 { { "outcome", int(outcome) },
                                   { "current", current },
                                   { "elapsed_ms", double(self.preload.started.elapsed()) } });
                      self.cancelPreload();
                      if (!current || outcome == TrialOpening::Interrupted)
                          return;
                      if (outcome == TrialOpening::Failed) {
                          self.recoverFailedTrial();
                          return;
                      }
                      self.trialPassed = true;
                      self.environment_.acceptTrial(guard, [guard](bool accepted) {
                          // A refused acceptance keeps the trial. Opening a book asks again.
                          if (!accepted) {
                              diagnostic("trial-check-not-accepted", {},
                                         DiagnosticSeverity::Warning);
                              return;
                          }
                          // The first page of a real book still finishes the profile migration.
                          guard->environment_.recordSuccessfulLaunch(
                                  NativeLifecycle::stockStorageGeneration);
                          guard->prepareReaderControls();
                          guard->preloadLastBook();
                      });
                  });
}

void ReaderCoordinator::recoverFailedTrial()
{
    updating = true;
    // A local trial book can be open in Kobalt Library. Close and
    // save it first, as USB and shutdown do, so nothing takes input while
    // the disposal below closes the profile.
    if (library) {
        library->finish([this] {
            // deleteLater() leaves the pointer set. Clear it, so the call
            // below takes the disposal path.
            closeLibrary();
            library.clear();
            recoverFailedTrial();
        });
        return;
    }
    disposeForTransition([this] {
        if (lifecycle->blocked()) {
            updating = false;
            return;
        }
        if (bindings_.goHome)
            bindings_.goHome();
        // Leave the attempt marker intact. The bootstrap restores both the
        // package and the profile before loading any code on the next boot.
        NativeLifecycle::restartForPackageUpdate();
    });
}

void ReaderCoordinator::verifyUpdateRestart(UpdateWindow *dialog, PackagePermit permit)
{
    // Let Nickel paint the restart notice first. Recheck after the delay so a
    // USB handoff cannot turn into a delayed reboot on a different mount.
    dialog->finish(strings::get("about.update_restart_detail"), false);
    qt::later(3000, this, [this, window = QPointer<UpdateWindow>(dialog), permit] {
        if (!window)
            return;
        const auto stopped = [window] {
            window->finish(strings::get("about.update_recovery"), true);
        };
        const auto restart = [this, window, permit, stopped](bool allowed) {
            if (window && (!allowed || !lifecycle->restartInstalledPackage(permit)))
                stopped();
        };
        const auto verify = [this, window, permit, stopped, restart](bool allowed) {
            if (!window)
                return;
            if (!allowed) {
                stopped();
                return;
            }
            environment_.updatePackage(
                    this, update::Operation::VerifyRestart, {},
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
    updating = true;
    updateSaveFailed = false;
    // Closing the book can release a silent KOSync connection before
    // the download job takes it over.
    disposeForTransition([this, receipt, channel, wifi = std::make_shared<UpdateWifiUse>()] {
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
        const auto download = [this, window, receipt, channel, resume](bool connected) {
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
                    [guard = QPointer<ReaderCoordinator>(this), window, resume,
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
                            guard->verifyUpdateRestart(window, permit);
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
