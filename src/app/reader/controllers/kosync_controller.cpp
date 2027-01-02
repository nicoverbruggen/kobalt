#include "kosync_controller.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/views/kosync_notice.h"
#include "app/reader/views/reading_page.h"
#include "app/reader/views/sync_choice.h"
#include "platform/api/reader_host_services.h"
#include "reading/reading_book.h"
#include "reading/reader_session.h"
#include "settings/features.h"
#include "support/qt_compat.h"
#include "support/diagnostics.h"
#include "reading/crosspoint.h"
#include "reading/highlight_session.h"
#include "reading/bookmark_session.h"
#include "support/strings.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/action_menu.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/look.h"
#include <QAbstractEventDispatcher>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace kobalt::reader {
namespace {
// A dismissed prompt can still deliver a callback while another owns the book.
auto promptIsCurrent(KosyncController &controller)
{
    return [owner = QPointer<KosyncController>(&controller),
            prompt = QPointer<ui::ModalOverlay>(controller.dialog())] {
        return owner && prompt && owner->dialog() == prompt.data();
    };
}
} // namespace

KosyncController::KosyncController(QWidget &surface, ReadingBook &book,
                                   const QJsonObject &preferences)
    : surface(surface), book(book), session(book.session()), preferences(preferences)
{
}

KosyncController::~KosyncController()
{
    detachSettings();
    if (activeDialog) {
        activeDialog->dismissed = {};
        if (auto *notice = dynamic_cast<KosyncNotice *>(activeDialog.data()))
            notice->completed = {};
    }
}

bool KosyncController::automatic() const
{
    // Performance runs can pause automatic syncs for the whole process.
    return features::enabled(preferences, features::Kosync) && client->automatic()
            && !kosync::automaticPaused();
}

bool KosyncController::automaticAccount() const
{
    return client->signedIn() && automatic();
}

bool KosyncController::toolbarAvailable() const
{
    return client && features::enabled(preferences, features::Kosync) && client->signedIn()
            && !client->setupPending() && !book.usesNativeCloudSync()
            && (!client->automatic() || client->schedule().alwaysShowSyncButton);
}

bool KosyncController::busy() const
{
    return coordinator && coordinator->busy();
}

bool KosyncController::finalPending() const
{
    return coordinator && coordinator->finalPending();
}

void KosyncController::resume()
{
    if (coordinator)
        coordinator->resume();
}

void KosyncController::persistSyncTime()
{
    if (client)
        client->persistSyncTime();
}

void KosyncController::queueSyncTime()
{
    if (client)
        client->queueSyncTime();
}

void KosyncController::returnFromPause()
{
    pause = Pause::Ready;
    showChoice();
    if (!std::exchange(retryOnReturn, false) || !automaticAccount() || !coordinator->annotations
        || !callbacks.lifecycle().active() || book.deviceTransition())
        return;
    // Qt may have suspended an in-flight reply. Pull again before sending
    // pending edits, even when the reading position has not changed.
    coordinator->syncPausedAnnotations();
}

void KosyncController::deferOnPause(const std::function<bool(const QJsonObject &)> &defer)
{
    // Android can report inactive, hidden and suspended for the same pause.
    if (pause == Pause::Handled)
        return;
    if (!book.usesNativeCloudSync() && automatic() && client->signedIn() && !book.pendingProgress()
        && !book.deviceTransition() && !session->busy() && !session->temporaryTypography()
        && session->pages() > 0) {
        const bool pending = coordinator->pendingProgress();
        if (pending && !coordinator->annotations)
            return;
        // A rejected handoff can be retried without cancelling or restarting
        // the independent annotation exchange from the first checkpoint.
        const bool first = pause == Pause::Ready;
        if (first && !pending)
            cancel();
        pause = Pause::Handled;
        if (!pending) {
            auto job = client->deferredAccount();
            job["document"] = QString::fromLatin1(document());
            job["progress"] = kosync::uploadPosition(session->state().value("position").toString());
            job["percentage"] = percentage();
            job["baseline"] = coordinator->deferredBaseline();
            job["device"] = client->deviceName();
            if (client->sendMetadata())
                job["metadata"] = qt::object({ { "filename", session->syncFilename() },
                                               { "title", session->title().trimmed() },
                                               { "authors", session->author().trimmed() } });
            if (!defer(job))
                pause = Pause::RetryProgress;
        }
        if (first) {
            retryOnReturn = bool(coordinator->annotations);
            coordinator->syncPausedAnnotations();
        }
    }
}

void KosyncController::applyFeaturePreference()
{
    configureAnnotations();
    if (features::enabled(preferences, features::Kosync))
        return;
    cancel();
    client->cancel();
    coordinator->resetProgress();
    hideOpening();
}

void KosyncController::dismissForSleep()
{
    annotationRetry.stop();
    hideOpening();
    dismissEditors();
    if (settingsPage) {
        settingsPage->clearPassword();
        settingsPage->setStatus(lastMessage, false);
    }
    syncStarted = false;
    if (activeDialog) {
        activeDialog->hide();
        activeDialog->deleteLater();
        activeDialog = nullptr;
    }
}

void KosyncController::beginWake()
{
    cancel();
    syncStarted = false;
    waking = true;
    coordinator->resetBackgroundFailures();
}

void KosyncController::flushForSleep(std::function<void()> finished)
{
    flush(std::move(finished), client->schedule().onSleepWake, "sleep", true);
}

void KosyncController::flushForClose(std::function<void()> finished)
{
    flush(std::move(finished), client->schedule().onClose, "close", false);
}

void KosyncController::flushForHome(std::function<void()> finished)
{
    flush(std::move(finished), client->schedule().onClose, "home", true);
}

void KosyncController::addEditorOverlay(OverlayManager::Inventory &inventory) const
{
    if (settingsPage)
        inventory.add({ { settingsPage->editorDialog.data(), OverlayManager::Role::Popup,
                          OverlayManager::Removal::Editors } });
}

// Pin dialogs sit above the editor but below a pending sync choice.
void KosyncController::addBookPrompt(OverlayManager::Inventory &inventory) const
{
    inventory.add({ { activeDialog.data(), OverlayManager::Role::BookPrompt,
                      OverlayManager::Removal::Retained } });
}

ui::ModalOverlay *KosyncController::dialog() const
{
    return activeDialog.data();
}

bool KosyncController::completingNotice() const
{
    auto *notice = dynamic_cast<KosyncNotice *>(activeDialog.data());
    return notice && notice->completing();
}

void KosyncController::detachSettings()
{
    if (settingsPage) {
        settingsPage->detach();
        settingsPage = nullptr;
    }
    if (general) {
        general->kosyncSchedule.modeChanged = {};
        general->kosyncSchedule.scheduleChanged = {};
        general->zenPage.scheduleRequested = {};
        general->zenPage.syncRequested = {};
        general->clearDeferredKosyncBinding();
        general = nullptr;
    }
}

bool KosyncController::detectServer(bool afterSync, std::function<void()> finished)
{
    if (book.usesNativeCloudSync() || !client->signedIn())
        return false;
    if (client->canSyncAnnotations()) {
        if (client->needsAnnotationOffer()) {
            pendingOffer = true;
            if (!afterSync)
                showChoice();
        }
        return false;
    }
    // Probe an unknown custom server once per book, never on every interval.
    // An explicit visit to Sync can retry a failed discovery.
    if ((afterSync && checkedAfterSync) || !coordinator->connected())
        return false;
    if (afterSync)
        checkedAfterSync = true;
    return client->detectSavedServer(
            [this](const QString &system) {
                if (settingsPage && (settingsPage->syncReady() || client->setupPending())
                    && settingsPage->server() == client->server()) {
                    settingsPage->setServerSystem(system);
                    settingsPage->setSendMetadata(client->sendMetadata());
                }
                configureAnnotations();
                pendingOffer = client->needsAnnotationOffer();
                if (callbacks.settingsVisible() && callbacks.lifecycle().canRefresh())
                    callbacks.fitSettings();
                showChoice();
            },
            std::move(finished));
}

void KosyncController::showSettings()
{
    configureAnnotations();
    settingsPage->setServerType(client->serverType(), client->basicAuth());
    settingsPage->setAccount(client->server(), client->username(), client->signedIn(),
                             client->mode(), client->serverSystemLabel(), client->setupPending(),
                             client->headers());
    settingsPage->setLastSync(client->lastSync());
    settingsPage->setFilenameMatching(client->filenameMatching());
    settingsPage->setSendMetadata(client->sendMetadata());
    settingsPage->setDeviceName(client->customDeviceName(), client->defaultDeviceName());
    settingsPage->setStatus(lastMessage, coordinator->busy());
}

QByteArray KosyncController::document() const
{
    return client->filenameMatching() ? session->syncFilenameDigest() : session->syncDigest();
}

double KosyncController::percentage() const
{
    if (session->state().contains("book_fraction"))
        return session->progressFraction();
    return session->pages() > 1 ? double(session->page()) / (session->pages() - 1) : 0;
}

void KosyncController::setStatus(const QString &message)
{
    lastMessage = message;
    if (settingsPage) {
        settingsPage->setCancellable(inlineSync || coordinator->preparingWake());
        settingsPage->setLastSync(client->lastSync());
        settingsPage->setStatus(message, coordinator->busy());
    }
    callbacks.showZenSettings();
    callbacks.updateToolbar();
    if (callbacks.settingsVisible() && callbacks.lifecycle().canRefresh()) {
        callbacks.fitSettings();
        if (!inlineSync)
            callbacks.refresh();
    }
}

void KosyncController::stopWakeRecovery()
{
    wakeRecovery.stop();
    disconnect(recoveryAwake);
}

void KosyncController::armWakeRecovery(int delay)
{
    wakeRecovery.start(delay);
    if (!intervalClock.usesHostClock())
        return;
    // InkView can suspend inside its event loop. Qt timers count awake time,
    // so shorten the outstanding wait on return using the boot clock. Never
    // wake the CPU or run an exchange inside the dispatcher's signal.
    const auto due = intervalClock.elapsed() + delay;
    recoveryAwake = connect(QAbstractEventDispatcher::instance(), &QAbstractEventDispatcher::awake,
                            this, [this, due] {
                                const auto remaining =
                                        qMax<qint64>(0, due - intervalClock.elapsed());
                                if (!remaining) {
                                    disconnect(recoveryAwake);
                                    wakeRecovery.start(0);
                                } else if (wakeRecovery.remainingTime() > remaining + 50) {
                                    wakeRecovery.start(int(remaining));
                                }
                            });
}

void KosyncController::initialize(ReadingPage &readingPage, const ReaderIntegrations &integrations,
                                  ReaderBrand hostBrand, const QString &deviceName,
                                  ReadingTimer::Clock clock, Callbacks bindings)
{
    openingGrace.setParent(&surface);
    page = &readingPage;
    callbacks = std::move(bindings);
    brand = hostBrand;
    // Once the wake budget expires, watch briefly for firmware reconnection.
    // These checks neither hold the CPU nor request Wi-Fi.
    wakeRecovery.setParent(&surface);
    wakeRecovery.setObjectName("kosyncWakeRecovery");
    wakeRecovery.setSingleShot(true);
    connect(&wakeRecovery, &QTimer::timeout, this, [this] {
        stopWakeRecovery();
        if (!automaticAccount() || !client->schedule().onSleepWake || callbacks.suspended()
            || !callbacks.lifecycle().canRefresh() || coordinator->busy()) {
            coordinator->finishWakeRecovery();
            return;
        }
        const bool online = coordinator->connected();
        ++recoveryChecks;
        diagnostic("kosync-wake-check",
                   { { "check", recoveryChecks },
                     { "connected", online },
                     { "elapsed_ms", intervalClock.elapsed() - submitted } },
                   false);
        if (recoveryChecks < 3)
            armWakeRecovery(5000 << recoveryChecks);
        if (online)
            startSync(false, {}, true);
        if (!wakeRecovery.isActive())
            coordinator->finishWakeRecovery();
    });
    sleepWakeSupported = integrations.kosyncSleepWake;
    wifiControlSupported = integrations.kosyncWifiControl;
    // The host determines whether standby counts. Keep one origin throughout
    // this opening so a failed sample cannot make a sync suddenly due.
    intervalClock = ReadingTimer(std::move(clock));
    intervalClock.start();
    if (integrations.kosyncHttp)
        http = integrations.kosyncHttp();
    client = std::make_unique<kosync::Client>(book.paths().syncAccount(), nullptr, http.get());
    using Coordinator = kosync::SyncCoordinator;
    coordinator = std::make_unique<Coordinator>(
            *client, integrations.syncNetwork,
            [this] {
                Coordinator::Context state;
                state.document = document();
                state.local.position = session->state().value("position").toString();
                state.local.percentage = percentage();
                state.metadata = { session->syncFilename(), session->title().trimmed(),
                                   session->author().trimmed() };
                const auto lifecycle = callbacks.lifecycle();
                state.suspended = callbacks.suspended();
                const bool hidden = lifecycle.hidden || state.suspended
                        || (!surface.isVisible() && !openingNotice);
                const bool waiting = book.pendingProgress() || book.deviceTransition()
                        || lifecycle.closing || session->busy() || session->hasPendingTurn()
                        || session->temporaryTypography() || lifecycle.savingExit;
                state.readiness = hidden ? Coordinator::Readiness::Hidden
                        : waiting        ? Coordinator::Readiness::Waiting
                                         : Coordinator::Readiness::Ready;
                state.finalWriteAllowed = !book.pendingProgress() && !book.deviceTransition();
                state.queueSyncTime = lifecycle.hidden && !lifecycle.closing;
                state.waitEvidence = qt::object({ { "model_busy", session->busy() },
                                                  { "pending_turn", session->hasPendingTurn() },
                                                  { "hidden", !surface.isVisible() },
                                                  { "suspended", state.suspended },
                                                  { "pending_progress", book.pendingProgress() },
                                                  { "device_transition", book.deviceTransition() },
                                                  { "exporting", lifecycle.savingExit } });
                state.releaseBlockingReason = lifecycle.closing || lifecycle.savingExit
                        ? "wifi-off while closing"
                        : lifecycle.hidden ? "wifi-off at sleep"
                                           : nullptr;
                return state;
            },
            [this](const Coordinator::Event &event) {
                switch (event.kind) {
                case Coordinator::EventKind::Status:
                    setStatus(event.message);
                    progressMessage = coordinator->busy() ? event.message : QString();
                    break;
                case Coordinator::EventKind::InteractiveReady:
                    if (!inlineSync)
                        showOpening();
                    break;
                case Coordinator::EventKind::Cancelled:
                    stopWakeRecovery();
                    syncAfterAnnotations = false;
                    annotationDecision = {};
                    inlineSync = false;
                    openingSync = false;
                    ++choiceEpoch;
                    openingGrace.stop();
                    presentationReady = {};
                    hideOpening();
                    if (!progressMessage.isEmpty() && lastMessage == progressMessage)
                        setStatus({});
                    break;
                case Coordinator::EventKind::FinalStarted:
                    syncAfterAnnotations = false;
                    annotationDecision = {};
                    inlineSync = false;
                    openingSync = false;
                    hideOpening();
                    break;
                case Coordinator::EventKind::Completed: {
                    annotationDecision = {};
                    inlineSync = false;
                    openingSync = false;
                    if (event.wakeNetworkUnavailable) {
                        recoveryChecks = 0;
                        armWakeRecovery(5000);
                    }
                    const bool fallback = client->fallbackPending() && coordinator->annotations;
                    if (fallback) {
                        annotationRetry.stop();
                        retryOnReturn = false;
                        configureAnnotations();
                        if (settingsPage && settingsPage->syncReady()) {
                            settingsPage->setServerType(client->serverType(), false);
                            settingsPage->setServerSystem(client->serverSystemLabel());
                        }
                    }
                    const bool syncKeptPosition = std::exchange(syncAfterAnnotations, false);
                    const QPointer<KosyncController> guard(this);
                    finish(fallback ? strings::get("crosspoint.fallback_title") : event.message,
                           event.finalUpload);
                    if (guard && syncKeptPosition)
                        synchronize(true);
                    if (guard && event.interactiveConnectionFailed && !callbacks.settingsVisible()
                        && callbacks.lifecycle().active()) {
                        page->notice = event.message;
                        page->update();
                    }
                    break;
                }
                }
            },
            features::enabled(preferences, features::Kosync) && client->signedIn()
                    && !book.usesNativeCloudSync(),
            &surface);
    coordinator->discoverServer = [this](Coordinator::Done finished) {
        return detectServer(true, std::move(finished));
    };
    coordinator->comparePositions = [this](const QString &position, Coordinator::Compared done) {
        session->describeSyncedPosition(position, [done](SyncedPositionDescription info) {
            using Order = Coordinator::Order;
            const auto &result = info.comparison;
            if (result.status == PositionComparison::Status::Stale)
                done(Order::Stale);
            else if (result.status != PositionComparison::Status::Compared)
                done(Order::Unknown);
            else
                done(result.direction > 0           ? Order::RemoteAhead
                             : result.direction < 0 ? Order::LocalAhead
                                                    : Order::Same);
        });
    };
    client->setDefaultDeviceName(deviceName.isEmpty() ? QStringLiteral("Kobalt")
                                                      : deviceName + QStringLiteral(" (Kobalt)"));
    const auto status = book.usesNativeCloudSync()
            ? strings::get("kosync.native_sync")
            : strings::get(client->signedIn() ? "kosync.signed_in" : "kosync.signed_out");
    setStatus(client->storageError().isEmpty() ? status : client->storageError());
    openingGrace.setObjectName("kosyncOpeningGrace");
    openingGrace.setSingleShot(true);
    connect(&openingGrace, &QTimer::timeout, this, [this] {
        if (openingNotice && !coordinator->annotations)
            showOpening();
        finishPresentation();
    });
}

void KosyncController::attachSettings(SettingsPanel &settings)
{
    general = &settings;
    settings.kosyncSchedule.modeChanged = [this](kosync::Mode mode) {
        const bool hadJump = smartJumpPending();
        if (!client->setMode(mode))
            setStatus(strings::get("kosync.storage_error"));
        else {
            if (mode == kosync::Mode::Automatic)
                restart();
            if (hadJump && mode != kosync::Mode::ManualSmartSync) {
                coordinator->requireProgressChoice();
                lastMessage = strings::get("kosync.pending");
            }
        }
        refreshAccount();
        setStatus(lastMessage);
    };
    settings.kosyncSchedule.scheduleChanged = [this](const kosync::Schedule &schedule) {
        const auto previous = client->schedule();
        if (!client->setSchedule(schedule))
            setStatus(strings::get("kosync.storage_error"));
        else if (previous.alwaysShowSyncButton == schedule.alwaysShowSyncButton)
            coordinator->resetBackgroundFailures();
        refreshAccount();
        setStatus(lastMessage);
    };
    settings.zenPage.syncRequested = [this] { synchronize(true); };
    settings.zenPage.scheduleRequested = [this, &settings] {
        if (!client->signedIn() || book.nativeSyncPolicy().enabled || coordinator->busy())
            return;
        const bool preview = callbacks.ereaderPreview();
        settings.kosyncSchedule.open(
                &surface, client->mode(), client->schedule(),
                { sleepWakeSupported || preview, wifiControlSupported || preview });
    };
}

void KosyncController::bindAnnotations(HighlightSession &highlights, BookmarkSession &bookmarks)
{
    marks = &highlights;
    pins = &bookmarks;
    annotationRetry.setSingleShot(true);
    connect(&annotationRetry, &QTimer::timeout, this, [this] {
        if (annotationsDirty())
            syncWhileReading();
    });
    configureAnnotations();
}

bool KosyncController::annotationsDirty() const
{
    return marks && coordinator->annotations
            && (marks->generation() != syncedMarks || pins->editGeneration() != syncedPins);
}

void KosyncController::configureAnnotations()
{
    if (settingsPage)
        settingsPage->setAnnotations(client->canSyncAnnotations(),
                                     client->setupAnnotations() || client->syncAnnotations());
    if (!marks)
        return;
    const bool enabled = client->syncAnnotations()
            && features::enabled(preferences, features::Kosync) && !book.usesNativeCloudSync()
            && crosspoint::supportsBook(book.identity()) && !document().isEmpty();
    marks->syncPolicy = pins->syncPolicy = enabled ? crosspoint::policy : AnnotationSyncPolicy{};
    if (!enabled)
        setReviews({});
    coordinator->annotations = {};
    if (enabled)
        coordinator->annotations = [this](QObject *owner,
                                          kosync::SyncCoordinator::AnnotationDone done) {
            crosspoint::synchronize(
                    owner, *client, *session, *marks, *pins,
                    [this, done](QString error, kosync::AnnotationResult result,
                                 QVector<crosspoint::Review> items) {
                        setReviews(std::move(items));
                        if (result == kosync::AnnotationResult::Committed) {
                            retryOnReturn = false;
                            annotationRetry.stop();
                            syncedMarks = marks->generation();
                            syncedPins = pins->editGeneration();
                        }
                        done(error, result);
                    },
                    std::exchange(annotationDecision, crosspoint::Review{}));
        };
}

void KosyncController::setReviews(QVector<crosspoint::Review> items)
{
    reviews = std::move(items);
    if (settingsPage)
        settingsPage->setReviewCount(reviews.size());
}

void KosyncController::reviewAnnotations()
{
    if (!settingsPage || !settingsPage->dashboard() || !offerReady() || reviews.isEmpty()
        || coordinator->pendingProgress() || !client->syncAnnotations())
        return;
    if (reviews.size() == 1)
        return compareAnnotation(reviews.first());
    auto *menu = KosyncPage::reviewMenu(
            &surface, reviews, [guard = QPointer<KosyncController>(this)](crosspoint::Review item) {
                if (guard)
                    guard->compareAnnotation(std::move(item));
            });
    activeDialog = menu;
    menu->dismissed = [this, menu, current = promptIsCurrent(*this)] {
        if (!current())
            return;
        activeDialog = nullptr;
        menu->hide();
        menu->deleteLater();
        callbacks.refresh();
    };
    menu->show();
    menu->raise();
    callbacks.refresh();
}

void KosyncController::compareAnnotation(crosspoint::Review review)
{
    if (!settingsPage || !settingsPage->dashboard() || !offerReady() || !client->syncAnnotations())
        return;
    const auto comparison = KosyncPage::reviewDialog(&surface, review);
    auto *dialog = comparison.overlay;
    activeDialog = dialog;
    const auto choose = [this, dialog, review,
                         current = promptIsCurrent(*this)](crosspoint::Review::Choice choice) {
        if (!current())
            return;
        activeDialog = nullptr;
        dialog->hide();
        dialog->deleteLater();
        if (choice != crosspoint::Review::Undecided && client->syncAnnotations()) {
            auto decision = review;
            decision.choice = choice;
            synchronize(true, std::move(decision));
        }
        callbacks.refresh();
    };
    dialog->dismissed = [choose] { choose(crosspoint::Review::Undecided); };
    connect(comparison.server, &QPushButton::clicked, this,
            [choose] { choose(crosspoint::Review::Server); });
    connect(comparison.local, &QPushButton::clicked, this,
            [choose] { choose(crosspoint::Review::Local); });
    dialog->show();
    dialog->raise();
    callbacks.refresh();
}

bool KosyncController::offerReady() const
{
    const auto life = callbacks.lifecycle();
    if (!life.canRefresh() || life.exiting || callbacks.suspended() || !surface.isVisible()
        || activeDialog || coordinator->busy() || book.deviceTransition()
        || !features::enabled(preferences, features::Kosync))
        return false;
    if (callbacks.settingsVisible())
        return settingsPage && settingsPage->isVisible()
                && (settingsPage->syncReady() || settingsPage->reviewingSetup())
                && !settingsPage->editing();
    return !callbacks.menuVisible() && !callbacks.choiceBlocked() && !book.pendingProgress()
            && !coordinator->pendingProgress() && !session->busy() && !session->hasPendingTurn()
            && !session->temporaryTypography();
}

bool KosyncController::confirmAnnotations(std::function<void()> accept)
{
    if (callbacks.settingsVisible())
        return settingsPage->confirmAnnotations(std::move(accept));
    auto *dialog = KosyncPage::annotationDialog(&surface);
    activeDialog = dialog;
    const auto current = promptIsCurrent(*this);
    const auto dismiss = [this, dialog, current] {
        if (!current())
            return;
        dialog->hide();
        dialog->deleteLater();
        activeDialog = nullptr;
        callbacks.refresh();
    };
    dialog->dismissed = dismiss;
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [current, dismiss, accept] {
        if (current()) {
            dismiss();
            accept();
        }
    });
    dialog->setGeometry(surface.rect());
    dialog->show();
    dialog->raise();
    dialog->secondaryButton()->setFocus();
    return dialog->isVisible();
}

void KosyncController::finishSetup(bool annotations)
{
    if (!client->finishSetup(annotations))
        return setStatus(strings::get("kosync.storage_error"));
    pendingOffer = false;
    refreshAccount();
    setStatus({});
    if (client->automatic())
        synchronize(true);
}

void KosyncController::offerAnnotations()
{
    if (!marks || !client->canSyncAnnotations() || client->syncAnnotations())
        return;
    if (!offerReady()) {
        pendingOffer = client->needsAnnotationOffer();
        return;
    }
    const auto accept = [guard = QPointer<KosyncController>(this),
                         account = client->deferredAccount()] {
        if (!guard || guard->client->deferredAccount() != account
            || !guard->client->canSyncAnnotations())
            return;
        if (guard->client->setupPending())
            return guard->finishSetup(true);
        const bool saved = guard->client->setSyncAnnotations(true);
        guard->configureAnnotations();
        guard->setStatus(saved ? QString() : strings::get("kosync.storage_error"));
    };
    if (confirmAnnotations(accept))
        client->annotationOfferShown();
}

void KosyncController::refreshAccount()
{
    configureAnnotations();
    if (settingsPage) {
        settingsPage->setFilenameMatching(client->filenameMatching());
        settingsPage->setSendMetadata(client->sendMetadata());
        settingsPage->setDeviceName(client->customDeviceName(), client->defaultDeviceName());
        settingsPage->setServerType(client->serverType(), client->basicAuth());
        settingsPage->setAccount(client->server(), client->username(), client->signedIn(),
                                 client->mode(), client->serverSystemLabel(),
                                 client->setupPending(), client->headers());
        settingsPage->setSchedule(client->schedule());
    } else if (general) {
        auto &schedule = general->kosyncSchedule;
        if (client->signedIn())
            schedule.setChoices(client->mode(), client->schedule());
        else
            schedule.dismiss();
    }
    callbacks.updateToolbar();
}

void KosyncController::dismissEditors()
{
    if (settingsPage)
        settingsPage->dismissEditor();
    else if (general)
        general->kosyncSchedule.dismiss();
}

void KosyncController::attachPage(KosyncPage &panel)
{
    settingsPage = &panel;
    settingsPage->tabOpened = [this] { detectServer(); };
    settingsPage->stateChanged = [this] { callbacks.showZenSettings(); };
    settingsPage->setNativeCloudSync(book.nativeSyncPolicy(), brand);
    refreshAccount();
    settingsPage->filenameMatchingChanged = [this](bool enabled) {
        if (enabled == client->filenameMatching())
            return;
        const bool saved = client->setFilenameMatching(enabled);
        if (saved) {
            setReviews({});
            cancel();
            coordinator->resetProgress();
            configureAnnotations();
            positionFailed = false;
            promptDeferred = false;
            restart();
        }
        settingsPage->setFilenameMatching(client->filenameMatching());
        setStatus(strings::get(!saved ? "kosync.storage_error"
                                       : enabled && session->syncFilenameDigest().isEmpty()
                                       ? "kosync.filename_unavailable"
                                       : "kosync.matching_changed"));
    };
    settingsPage->sendMetadataChanged = [this](bool enabled) {
        // Applies from the next upload. A failed save keeps the old choice.
        if (!client->setSendMetadata(enabled))
            setStatus(strings::get("kosync.storage_error"));
        settingsPage->setSendMetadata(client->sendMetadata());
    };
    settingsPage->deviceNameChanged = [this](const QString &name) {
        const bool saved = client->setDeviceName(name);
        settingsPage->setDeviceName(client->customDeviceName(), client->defaultDeviceName());
        setStatus(strings::get(saved ? "kosync.device_name_saved" : "kosync.storage_error"));
    };
    settingsPage->serverTypeChanged = [this](kosync::ServerType type) {
        if (type == client->serverType() || coordinator->busy())
            return;
        if (!client->setServerType(type))
            return setStatus(strings::get("kosync.storage_error"));
        pendingOffer = checkedAfterSync = false;
        configureAnnotations();
        settingsPage->setSendMetadata(client->sendMetadata());
        settingsPage->setServerType(type, false);
        settingsPage->setServerSystem(client->serverSystemLabel());
        setStatus({});
        detectServer();
    };
    settingsPage->annotationsChanged = [this](bool enabled) {
        if (client->setupPending()) {
            if (!client->setSetupAnnotations(enabled)) {
                configureAnnotations();
                setStatus(strings::get("kosync.storage_error"));
            }
            return;
        }
        if (enabled)
            return offerAnnotations();
        if (!client->setSyncAnnotations(false))
            return setStatus(strings::get("kosync.storage_error"));
        configureAnnotations();
        setStatus({});
    };
    settingsPage->loginRequested = [this] {
        if (coordinator->busy())
            return;
        const auto server = settingsPage->server(), username = settingsPage->username();
        const auto password = settingsPage->password();
        const auto error = kosync::loginError(server, username, password, settingsPage->headers());
        if (!error.isEmpty()) {
            setStatus(error);
            return;
        }
        coordinator->login(
                server, username, password,
                [this](const QString &error) {
                    if (error.isEmpty()) {
                        // A text size change can rebuild Settings meanwhile.
                        if (settingsPage)
                            settingsPage->clearPassword();
                        setReviews({});
                        pendingOffer = checkedAfterSync = false;
                        ++choiceEpoch;
                        positionFailed = false;
                        promptDeferred = false;
                        restart();
                        refreshAccount();
                    }
                    setStatus(error.isEmpty() ? strings::get("kosync.signed_in") : error);
                },
                [this](const QString &system) {
                    if (settingsPage)
                        settingsPage->setServerSystem(system);
                },
                settingsPage->serverType(), settingsPage->headers());
    };
    settingsPage->logoutRequested = [this] {
        cancel();
        if (client->logout()) {
            setReviews({});
            pendingOffer = checkedAfterSync = false;
            settingsPage->clearPassword();
            coordinator->resetProgress();
            positionFailed = false;
            promptDeferred = false;
            restart();
            refreshAccount();
            setStatus(strings::get("kosync.signed_out"));
        } else
            setStatus(strings::get("kosync.storage_error"));
    };
    settingsPage->reviewRequested = [this] { reviewAnnotations(); };
    settingsPage->setReviewCount(reviews.size());
    settingsPage->syncRequested = [this] { synchronize(true); };
    settingsPage->cancelRequested = [this] {
        if (!inlineSync && !coordinator->preparingWake())
            return;
        cancel();
        setStatus(strings::get("kosync.skipped"));
    };
    settingsPage->revertRequested = [this] {
        settingsPage->clearPassword();
        refreshAccount();
        setStatus({});
    };
    settingsPage->startRequested = [this](bool annotations) {
        if (!client->setupPending() || coordinator->busy())
            return;
        if (annotations)
            offerAnnotations();
        else
            finishSetup(false);
    };
    updateFeatures();
    // The status that arrived before Settings was built.
    settingsPage->setCancellable(inlineSync || coordinator->preparingWake());
    settingsPage->setLastSync(client->lastSync());
    settingsPage->setStatus(lastMessage, coordinator->busy());
}

// While you read, a changed position syncs once the chosen interval has passed
// since the last submission. Pending annotation edits can also schedule one
// check at that interval without waiting for another turn.
void KosyncController::syncWhileReading()
{
    if (!features::enabled(preferences, features::Kosync))
        return;
    if (!syncStarted)
        return;
    const auto position = session->state().value("position").toString();
    if (position.isEmpty() || (position == seenPosition && !annotationsDirty()))
        return;
    seenPosition = position;
    const auto schedule = client->schedule();
    if (!kosync::syncsWhileReading(schedule) || !automatic())
        return;
    const auto remaining =
            kosync::readingIntervalMilliseconds(schedule) - (intervalClock.elapsed() - submitted);
    if (remaining > 0) {
        if (annotationsDirty() && !annotationRetry.isActive() && callbacks.lifecycle().active())
            annotationRetry.start(int(remaining));
        return;
    }
    synchronize();
}

void KosyncController::updateFeatures()
{
    // A desktop e-reader preview shows what a Kobo offers.
    if (general) {
        const bool preview = callbacks.ereaderPreview();
        const bool sleepWake = sleepWakeSupported || preview;
        const bool wifi = wifiControlSupported || preview;
        if (settingsPage)
            settingsPage->setScheduleFeatures(sleepWake, wifi);
        else
            general->kosyncSchedule.setFeatures({ sleepWake, wifi });
    }
    callbacks.showZenSettings();
}

void KosyncController::showZenSync(SettingsPanel &settings)
{
    if (settingsPage) {
        settings.setZenSync(settingsPage->syncReady(), settingsPage->syncEnabled(),
                            settingsPage->lastSyncText(), settingsPage->modeCaption());
    } else {
        const bool ready =
                client->signedIn() && !client->setupPending() && !book.nativeSyncPolicy().enabled;
        settings.setZenSync(
                ready, ready && !coordinator->busy(), KosyncPage::lastSyncText(client->lastSync()),
                KosyncPage::modeCaption(client->mode(), client->schedule(),
                                        wifiControlSupported || callbacks.ereaderPreview()));
    }
}

void KosyncController::requestToolbarSync()
{
    if (!toolbarAvailable() || activeDialog)
        return;
    const auto start = [this] {
        // The menu defers both position prompts and smart jumps. Close it only
        // once the reader requests sync, before checking for an existing choice.
        if (callbacks.menuVisible())
            callbacks.hideMenu();
        synchronize(true);
    };
    if (client->automatic() || !client->manualExplanation())
        return start();
    auto *dialog = new ui::ChoiceModal(&surface,
                                       { strings::get("kosync.manual_prompt_description"),
                                         strings::get("kosync.manual_prompt"),
                                         {} },
                                       { strings::get("common.cancel"), "kosyncManualCancel" },
                                       { strings::get("kosync.sync_now"), "kosyncManualConfirm" });
    dialog->setObjectName("kosyncManualPrompt");
    activeDialog = dialog;
    const auto current = promptIsCurrent(*this);
    const auto dismiss = [this, dialog, current] {
        if (!current())
            return;
        dialog->hide();
        dialog->deleteLater();
        activeDialog = nullptr;
        callbacks.refresh();
    };
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, dismiss);
    dialog->dismissed = dismiss;
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dismiss, current, start] {
        if (!current())
            return;
        dismiss();
        const bool saved = client->setManualExplanation(false);
        if (!saved) {
            setStatus(strings::get("kosync.storage_error"));
            callbacks.refresh();
            page->notice = lastMessage;
            page->update();
            return;
        }
        start();
    });
    dialog->show();
    dialog->raise();
    callbacks.refresh();
}

void KosyncController::preparePresentation(std::function<void(bool)> finished)
{
    if (brand == ReaderBrand::PocketBook || syncStarted || book.usesNativeCloudSync()
        || !client->signedIn() || !automatic() || !client->schedule().onOpen
        || book.pendingProgress() || book.deviceTransition() || session->pages() <= 0
        || session->temporaryTypography()) {
        finished(true);
        return;
    }
    // Keep the host's loading screen for a fast exchange. The same request
    // continues behind a cancellable popover once the reader is presented.
    presentationReady = std::move(finished);
    syncStarted = true;
    submitted = intervalClock.elapsed();
    openingNotice = true;
    openingGrace.start(500);
    diagnostic("kosync-attempt", { { "trigger", "open" } }, false);
    coordinator->start(kosync::SyncCoordinator::Connection::Background, true);
}

void KosyncController::finishPresentation()
{
    openingGrace.stop();
    auto finished = std::exchange(presentationReady, {});
    if (finished)
        finished(callbacks.lifecycle().active());
}

void KosyncController::syncOnResume()
{
    // A forwarded launch can check the same book after activation started
    // the opening read. Release its waiting reply without a second request.
    if (openingSync) {
        resume();
        return;
    }
    if (!automaticAccount() || book.usesNativeCloudSync() || !client->schedule().onOpen)
        return;
    // Keep an unresolved choice and the last observed server position. A
    // busy reader retries the opening check on its next refresh.
    if (coordinator->pendingProgress())
        syncStarted = true;
    else
        restart();
    synchronize();
}

void KosyncController::synchronize(bool interactive, crosspoint::Review decision)
{
    startSync(interactive, std::move(decision), false);
}

void KosyncController::startSync(bool interactive, crosspoint::Review decision, bool recovery)
{
    if (interactive && coordinator && coordinator->preparingWake())
        cancel();
    if (client && client->setupPending())
        return;
    if (!features::enabled(preferences, features::Kosync)) {
        syncStarted = true;
        return;
    }
    if (book.usesNativeCloudSync()) {
        syncStarted = true;
        if (interactive)
            setStatus(strings::get("kosync.native_sync"));
        return;
    }
    if (coordinator->pendingProgress()) {
        if (!interactive && !automatic())
            return;
        if (!interactive) {
            // A deferred choice comes back once per interval, not on every page.
            submitted = intervalClock.elapsed();
        } else if (!smartJumpPending()) {
            coordinator->requireProgressChoice();
            positionFailed = false;
            setStatus(strings::get("kosync.pending"));
        }
        promptDeferred = false;
        showChoice();
        return;
    }
    if (!client->signedIn() || (!interactive && !automatic()) || coordinator->busy() || activeDialog
        || !callbacks.lifecycle().canRefresh() || callbacks.suspended() || book.deviceTransition()
        || book.pendingProgress() || (!interactive && session->busy())
        || session->temporaryTypography() || !surface.isVisible() || session->pages() <= 0
        || (!interactive && callbacks.menuVisible()))
        return;
    const bool opening = !syncStarted && !interactive;
    const bool wake = opening && waking;
    // Opening and waking each have their own switch. A skipped one still
    // counts as started, so periodic syncs and Sync now continue as usual.
    if (opening
        && !(std::exchange(waking, false) ? client->schedule().onSleepWake
                                          : client->schedule().onOpen)) {
        syncStarted = true;
        // The interval starts now, so the first page does not do the skipped sync.
        submitted = intervalClock.elapsed();
        return;
    }
    // A queued refresh after wake can race the first passive check. Don't
    // replace a pending server read with a periodic upload.
    if (!interactive && !opening && !recovery && wakeRecovery.isActive())
        return;
    if (!interactive && !opening && !recovery && !annotationsDirty()
        && !coordinator->needsSync(session->state().value("position").toString()))
        return;
    syncStarted = true;
    submitted = intervalClock.elapsed();
    if (opening && brand != ReaderBrand::PocketBook && !coordinator->annotations)
        showOpening();
    using Connection = kosync::SyncCoordinator::Connection;
    stopWakeRecovery();
    const auto trigger = interactive ? "manual"
            : recovery               ? "wake-recovery"
            : wake                   ? "wake"
            : opening                ? "open"
                                     : "periodic";
    diagnostic("kosync-attempt", { { "trigger", trigger } }, false);
    const auto connection = interactive                ? Connection::Interactive
            : recovery                                 ? Connection::Existing
            : wake && brand == ReaderBrand::PocketBook ? Connection::Wake
            : opening                                  ? Connection::Background
            : coordinator->connected()                 ? Connection::Existing
            : client->schedule().wakeWifi
                    && coordinator->backgroundFailures() < kosync::backgroundConnectionLimit
            ? Connection::Background
            : Connection::Unavailable;
    // PocketBook has no opening popover. Its host still needs to know when
    // the bounded network request is keeping the foreground reader awake.
    openingSync = opening || recovery;
    inlineSync = interactive && settingsPage && settingsPage->dashboard();
    if (interactive && coordinator->annotations)
        annotationDecision = std::move(decision);
    if (!coordinator->start(connection, opening || recovery || interactive)) {
        annotationDecision = {};
        openingSync = false;
        inlineSync = false;
    }
}

void KosyncController::hideOpening()
{
    if (!openingNotice)
        return;
    openingNotice = false;
    if (activeDialog) {
        const auto lifecycle = callbacks.lifecycle();
        const bool refreshPage = activeDialog->isVisible() && surface.isVisible()
                && lifecycle.canRefresh() && !lifecycle.exiting && !callbacks.suspended();
        activeDialog->hide();
        activeDialog->deleteLater();
        activeDialog = nullptr;
        if (refreshPage) {
            // The unchanged book image does not include the notice's damage.
            callbacks.flashAfterDismissal();
            page->update();
        }
    }
}

void KosyncController::showOpening()
{
    auto *dialog = new KosyncNotice(&surface);
    openingNotice = true;
    activeDialog = dialog;
    dialog->setObjectName("kosyncOpening");
    const auto current = promptIsCurrent(*this);
    const auto skip = [this, current] {
        if (!current())
            return;
        cancel();
        setStatus(strings::get("kosync.skipped"));
        callbacks.refresh();
    };
    connect(dialog->primaryButton(), &QPushButton::clicked, this, skip);
    dialog->dismissed = skip;
    dialog->completed = [this, current] {
        if (!current())
            return;
        hideOpening();
        callbacks.refresh();
    };
    dialog->show();
    dialog->raise();
    callbacks.refresh();
}

void KosyncController::cancel()
{
    if (coordinator)
        coordinator->cancel();
}

// The next automatic sync is an opening sync again. A wake whose sync could
// not run yet, for example while signed out, no longer decides which switch
// that sync follows.
void KosyncController::restart()
{
    syncStarted = false;
    waking = false;
}

void KosyncController::finish(const QString &message, bool finishing)
{
    if (settingsPage)
        settingsPage->setLastSync(client->lastSync());
    auto *notice = dynamic_cast<KosyncNotice *>(activeDialog.data());
    // CrossPoint opens silently, but a toolbar sync shows its own progress notice.
    const bool showResult = openingNotice && (notice || !coordinator->annotations);
    const bool showSuccess = !finishing && callbacks.lifecycle().canRefresh() && notice
            && notice->isVisible()
            && (message == strings::get("kosync.up_to_date")
                || message == strings::get("crosspoint.success"));
    if (showSuccess)
        notice->complete(message);
    else
        hideOpening();
    lastMessage = message == strings::get("kosync.pending") && smartJumpPending()
            ? strings::get("kosync.jump_pending")
            : message;
    if (settingsPage)
        settingsPage->setStatus(lastMessage, false);
    callbacks.showZenSettings();
    callbacks.updateToolbar();
    if (!finishing && callbacks.lifecycle().canRefresh()) {
        // A failure can need more lines than the preceding Syncing message.
        if (callbacks.settingsVisible())
            callbacks.fitSettings();
        callbacks.refresh();
        if (showResult && message != strings::get("crosspoint.success")
            && message != strings::get("kosync.up_to_date")
            && message != strings::get("kosync.pending")) {
            // Refresh restores the book's footer. Show this result afterwards.
            page->notice = reviews.isEmpty() ? message : strings::get("crosspoint.review_notice");
            page->update();
        }
        showChoice();
    }
    finishPresentation();
}

void KosyncController::flush(std::function<void()> finished, bool enabled, const char *trigger,
                             bool allowReconnect)
{
    stopWakeRecovery();
    // Only PocketBook sleep and Home may reconnect. Shutdown and export
    // must not start a new connection while leaving the application.
    const bool eligible = enabled && !book.usesNativeCloudSync() && client->signedIn()
            && automatic() && !book.pendingProgress() && !session->temporaryTypography()
            && session->pages() > 0 && !document().isEmpty()
            && !session->state().value("position").toString().isEmpty();
    if (eligible)
        diagnostic("kosync-attempt", { { "trigger", trigger } }, false);
    using FinalNetwork = kosync::SyncCoordinator::FinalNetwork;
    coordinator->flush(eligible, std::move(finished),
                       allowReconnect && brand == ReaderBrand::PocketBook ? FinalNetwork::Reconnect
                                                                          : FinalNetwork::Existing);
}

bool KosyncController::choiceReady() const
{
    return features::enabled(preferences, features::Kosync) && coordinator->pendingProgress()
            && !positionFailed && !promptDeferred && callbacks.lifecycle().active()
            && surface.isVisible() && !session->busy() && !session->hasPendingTurn()
            && !callbacks.suspended() && !book.deviceTransition() && !book.pendingProgress()
            && ((!callbacks.menuVisible() && !callbacks.settingsVisible())
                || (settingsPage && settingsPage->dashboard() && !settingsPage->editing()
                    && !coordinator->automaticCandidate() && !activeDialog))
            && !callbacks.choiceBlocked();
}

bool KosyncController::smartJumpPending() const
{
    return client->mode() == kosync::Mode::ManualSmartSync
            && coordinator->smartJumpFrom(session->state().value("position").toString());
}

bool KosyncController::canAutoApply() const
{
    return coordinator->automaticCandidate() && automatic() && client->schedule().autoApplyForward;
}

void KosyncController::showChoice()
{
    if (client->fallbackPending() && offerReady()) {
        auto *dialog = KosyncPage::fallbackDialog(&surface);
        activeDialog = dialog;
        const auto dismiss = [this, dialog, current = promptIsCurrent(*this)] {
            if (!current())
                return;
            client->acknowledgeFallback();
            activeDialog = nullptr;
            dialog->hide();
            dialog->deleteLater();
            callbacks.refresh();
        };
        dialog->dismissed = dismiss;
        connect(dialog->primaryButton(), &QPushButton::clicked, this, dismiss);
        dialog->setGeometry(surface.rect());
        dialog->show();
        dialog->raise();
        dialog->primaryButton()->setFocus();
        return;
    }
    if (pendingOffer && offerReady()) {
        pendingOffer = false;
        if (client->needsAnnotationOffer())
            return offerAnnotations();
    }
    if (comparing || !choiceReady())
        return;
    const auto remote = coordinator->candidate();
    const auto blocked = [this] {
        const auto lifecycle = callbacks.lifecycle();
        return callbacks.progressBlocked() || session->temporaryTypography() || lifecycle.savingExit
                || lifecycle.exiting;
    };
    // A settings page or a native dialog can delay the jump after comparison.
    if (smartJumpPending()) {
        if (blocked())
            return;
        coordinator->requireProgressChoice();
        if (applyPosition(remote.position))
            return;
    }
    if (!canAutoApply()) {
        openChoice(remote);
        return;
    }
    if (blocked())
        return;

    comparing = true;
    const auto epoch = choiceEpoch;
    session->describeSyncedPosition(
            remote.position,
            [guard = QPointer<KosyncController>(this), epoch, remote,
             blocked](SyncedPositionDescription info) {
                if (!guard)
                    return;
                guard->comparing = false;
                if (epoch != guard->choiceEpoch
                    || info.comparison.status == PositionComparison::Status::Stale) {
                    guard->showChoice();
                    return;
                }
                if (!guard->choiceReady())
                    return;
                if (guard->canAutoApply()) {
                    if (blocked())
                        return;
                    if (info.comparison.status == PositionComparison::Status::Compared
                        && info.comparison.direction > 0 && guard->applyPosition(remote.position))
                        return;
                }
                guard->openChoice(remote, &info);
            });
}

void KosyncController::openChoice(const kosync::Progress &remote,
                                  const SyncedPositionDescription *description)
{
    coordinator->requireProgressChoice();
    auto *dialog = new ui::ChoiceModal(
            &surface,
            { strings::get("kosync.comparing_positions"), strings::get("kosync.resume_title"), {} },
            { strings::get("kosync.stay_here"), "kosyncKeep" },
            { strings::get("kosync.use_remote"), "kosyncResume" });
    activeDialog = dialog;
    dialog->setObjectName("kosyncChoice");
    dialog->setDimmed(true);
    const auto current = promptIsCurrent(*this);
    const auto dismiss = [this, dialog] {
        dialog->hide();
        dialog->deleteLater();
        activeDialog = nullptr;
    };
    const auto keep = [this, dismiss, current] {
        if (!current())
            return;
        coordinator->keepLocal();
        positionFailed = false;
        dismiss();
        // Re-read before uploading. Stay here resolves only the update we showed.
        // An Android annotation retry can still be running behind this dialog.
        if (coordinator->busy())
            syncAfterAnnotations = true;
        else
            synchronize(true);
    };
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, keep);
    // Closing the choice does not authorize a write over the remote position.
    dialog->dismissed = [this, dismiss, current] {
        if (!current())
            return;
        promptDeferred = true;
        dismiss();
    };
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, remote, dismiss, current] {
        if (!current() || session->busy() || !callbacks.lifecycle().active()
            || callbacks.suspended())
            return;
        dismiss();
        if (!applyPosition(remote.position))
            setStatus(strings::get("kosync.retry_later"));
    });
    dialog->setGeometry(surface.rect());
    dialog->show();
    dialog->raise();
    const auto epoch = choiceEpoch;
    dialog->primaryButton()->setEnabled(false);
    QPointer<ui::ChoiceModal> guard(dialog);
    const auto present = [this, owner = QPointer<KosyncController>(this), guard, epoch,
                          remote](const SyncedPositionDescription &info) {
        if (!owner || !guard || !guard->isVisible() || epoch != choiceEpoch)
            return;
        const bool compared = info.comparison.status == PositionComparison::Status::Compared;
        const int direction = compared ? info.comparison.direction : 0;
        const auto links = session->chapters();
        SyncJump jump;
        jump.pages = session->bookPages();
        jump.here = session->bookPage();
        jump.synced = compared && info.page < jump.pages ? info.page : -1;
        jump.useScreens = callbacks.publisherPagesEnabled();
        const auto pageText = [&](int page, const QString &publisherLabel) {
            const auto printed = jump.useScreens ? publisherLabel : QString();
            return strings::get(jump.useScreens && printed.isEmpty() ? "reader.screen_number"
                                                                     : "kosync.page_number")
                    .arg(locationPageLabel(page, printed, callbacks.pageLabel));
        };
        jump.hereText = pageText(jump.here, session->currentPrintedPage());
        if (jump.synced >= 0)
            jump.syncedText = pageText(jump.synced, info.printedPage);
        jump.starts = syncChapterStarts(links);
        jump.nested = std::any_of(links.cbegin(), links.cend(),
                                  [](const ChapterLink &link) { return link.depth > 0; });
        jump.fromChapter = session->chapterTitle();
        jump.fromParent = syncChapterParent(links, jump.fromChapter, jump.here);
        if (compared) {
            jump.toChapter = info.chapter;
            jump.toParent = syncChapterParent(links, info.chapter, jump.synced);
        }
        const auto percent = [&jump](int page) {
            return jump.pages > 1 ? 100.0 * page / (jump.pages - 1) : 0.0;
        };
        jump.fromPercent = jump.here >= 0 ? percent(jump.here) : session->progressFraction() * 100;
        // The synced page in this layout keeps the graph and the row in
        // agreement. The reported percentage is the fallback.
        jump.toPercent = jump.synced >= 0 ? percent(jump.synced) : remote.percentage * 100;
        jump.device = remote.device.trimmed().isEmpty() ? strings::get("kosync.device_unknown")
                                                        : remote.device.simplified();
        jump.time = syncTimeText(
                remote.timestamp > 0
                        ? QDateTime::fromMSecsSinceEpoch(remote.timestamp * 1000).toLocalTime()
                        : QDateTime(),
                QDateTime::currentDateTime());
        guard->descriptionLabel()->hide();
        // The view sits between the heading and the actions, with the
        // heading's side inset and room above the actions.
        auto *details = new QWidget(guard->card());
        details->setObjectName("kosyncChoiceDetails");
        auto *layout = new QVBoxLayout(details);
        layout->setContentsMargins(ui::metrics::chrome::inset, 0, ui::metrics::chrome::inset,
                                   ui::metrics::syncChoice::bottomGap);
        auto *view = new SyncChoiceView(details);
        view->setJump(jump);
        layout->addWidget(view);
        // The page counts only the main text when it has a boundary, so its
        // percentage can differ from the ones here.
        ui::Panel *note = nullptr;
        if (session->mainPages() != session->bookPages()) {
            note = new ui::Panel(guard->card());
            note->setDividers(Qt::TopEdge);
            auto *text = new ui::InterfaceLabel(strings::get("kosync.whole_book_percent"), note);
            text->setObjectName("kosyncChoiceNote");
            text->setWordWrap(true);
            text->setBalancedWrapping(true);
            text->setAlignment(Qt::AlignCenter);
            ui::setTreeLook(
                    text,
                    ui::looks::font(ui::metrics::chrome::descriptionText).slanted().captionInk());
            auto *block = new QVBoxLayout(note);
            block->setContentsMargins(ui::metrics::chrome::inset, ui::metrics::syncChoice::ruleGap,
                                      ui::metrics::chrome::inset, ui::metrics::syncChoice::ruleGap);
            block->addWidget(text);
        }
        auto *rows = guard->card()->rows();
        rows->insertWidget(rows->count() - 1, details);
        if (note)
            rows->insertWidget(rows->count() - 1, note);
        // A layout shows a widget added to a visible card only on the
        // next event loop turn. fitCard() must measure it now.
        details->show();
        if (note)
            note->show();
        // Forward, the jump is the bold action. Backward, staying is
        // bold and focused, so the safer choice is the default.
        const auto title = direction > 0 ? strings::key("kosync.ahead_title")
                : direction < 0          ? strings::key("kosync.behind_title")
                                         : strings::key("kosync.resume_title");
        guard->titleLabel()->setText(strings::get(title));
        auto *go = guard->primaryButton(), *stay = guard->secondaryButton();
        go->setText(strings::get(direction > 0           ? strings::key("kosync.jump_ahead")
                                         : direction < 0 ? strings::key("kosync.go_back")
                                                         : strings::key("kosync.use_remote")));
        ui::setModalActionPrimary(go, direction >= 0);
        ui::setModalActionPrimary(stay, direction < 0);
        go->setEnabled(true);
        if (direction < 0)
            stay->setFocus(Qt::OtherFocusReason);
        guard->fitCard();
        // A phone in landscape has room for the choice only. The card would
        // move the note to a page of its own, so remove it.
        if (note && (note->isHidden() || guard->card()->height() > guard->height())) {
            delete note;
            guard->fitCard();
        }
        callbacks.refresh();
    };
    if (description)
        present(*description);
    else
        session->describeSyncedPosition(remote.position, present);
}

bool KosyncController::applyPosition(const QString &position)
{
    return session->goToSyncedPosition(
            position, [this, guard = QPointer<KosyncController>(this)](const QString &error) {
                if (!guard)
                    return;
                QString notice = error;
                if (error.isEmpty()) {
                    coordinator->acceptRemote(session->state().value("position").toString());
                    // Both writes are queued on the profile writer thread, which
                    // runs them in queue order, so the position lands before the
                    // sync time. Only an earlier sync time still waiting in the
                    // queue could land first. The position is a routine write
                    // that the next sync puts on storage, so a power loss can keep
                    // the new sync time and lose the position; the next sync then
                    // asks again.
                    callbacks.savePosition();
                    if (!client->recordSyncSuccess()) {
                        setStatus(strings::get("kosync.storage_error"));
                        callbacks.refresh();
                        return;
                    }
                    notice = strings::get("kosync.resumed");
                } else {
                    // Do not offer the same invalid position indefinitely. Keep
                    // writes blocked until the user explicitly keeps local progress.
                    positionFailed = true;
                    if (client->automatic() && !client->setMode(kosync::Mode::Manual))
                        notice = strings::get("kosync.storage_error");
                    callbacks.updateToolbar();
                    if (settingsPage) {
                        settingsPage->setServerType(client->serverType(), client->basicAuth());
                        settingsPage->setAccount(client->server(), client->username(), true,
                                                 client->mode(), client->serverSystemLabel(),
                                                 client->setupPending(), client->headers());
                    }
                }
                page->notice = notice;
                setStatus(page->notice);
                callbacks.refresh();
            });
}
} // namespace kobalt::reader
