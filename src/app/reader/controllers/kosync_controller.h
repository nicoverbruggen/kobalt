#pragma once
#include "overlay_manager.h"
#include "platform/api/reader_brand.h"
#include "reading/reading_timer.h"
#include "reading/crosspoint.h"
#include "sync/sync_coordinator.h"
#include <QPointer>
#include <QTimer>
#include "support/page_labels.h"
#include <functional>
#include <memory>

class QWidget;

namespace kobalt {
struct ReaderIntegrations;

class HighlightSession;
class BookmarkSession;
class ReadingBook;
class ReadingPage;
class ReaderSession;
struct SyncedPositionDescription;

namespace ui {
class ModalOverlay;
}

namespace reader {
class KosyncPage;
class SettingsPanel;

// One controller per open book. Settings panels can be replaced during a request.
class KosyncController final : public QObject
{
public:
    struct Lifecycle
    {
        bool hidden, closing, savingExit, exiting;

        bool active() const { return !hidden && !closing; }

        bool canRefresh() const { return active() && !savingExit; }
    };

    struct Callbacks
    {
        std::function<Lifecycle()> lifecycle;
        std::function<bool()> suspended;
        std::function<bool()> ereaderPreview;
        std::function<bool()> menuVisible;
        std::function<void()> hideMenu;
        std::function<bool()> settingsVisible;
        std::function<bool()> choiceBlocked;
        std::function<bool()> progressBlocked;
        std::function<bool()> publisherPagesEnabled;
        PageLabel pageLabel;
        std::function<void()> fitSettings;
        std::function<void()> updateToolbar;
        std::function<void()> showZenSettings;
        std::function<void()> refresh;
        std::function<void()> flashAfterDismissal;
        std::function<void()> savePosition;
    };

    KosyncController(QWidget &surface, ReadingBook &book, const QJsonObject &preferences);
    ~KosyncController() override;
    void initialize(ReadingPage &page, const ReaderIntegrations &integrations, ReaderBrand brand,
                    const QString &deviceName, ReadingTimer::Clock clock, Callbacks callbacks);
    void attachSettings(SettingsPanel &settings);
    void attachPage(KosyncPage &settingsPage);
    void detachSettings();
    void showSettings();
    void showZenSync(SettingsPanel &panel);
    void updateFeatures();
    void dismissEditors();
    void addEditorOverlay(OverlayManager::Inventory &inventory) const;
    void addBookPrompt(OverlayManager::Inventory &inventory) const;
    ui::ModalOverlay *dialog() const;
    bool completingNotice() const;
    bool toolbarAvailable() const;

    bool manualSyncEnabled() const { return !busy() || coordinator->preparingWake(); }

    bool automaticAccount() const;

    kosync::Client *syncClient() const { return client.get(); }

    void bindAnnotations(HighlightSession &, BookmarkSession &);
    bool busy() const;
    bool finalPending() const;

    bool openingPending() const { return openingSync; }

    bool started() const { return syncStarted; }

    void requestToolbarSync();
    void synchronize(bool interactive = false, crosspoint::Review decision = {});

    void syncOnResume();
    void syncWhileReading();
    void showChoice();
    void preparePresentation(std::function<void(bool)> finished);
    void resume();
    void cancel();
    void applyFeaturePreference();
    void returnFromPause();
    void deferOnPause(const std::function<bool(const QJsonObject &)> &defer);
    void persistSyncTime();
    void queueSyncTime();
    void dismissForSleep();
    void beginWake();
    void flushForSleep(std::function<void()> finished);
    void flushForClose(std::function<void()> finished);
    void flushForHome(std::function<void()> finished);

private:
    HighlightSession *marks = nullptr;
    BookmarkSession *pins = nullptr;
    quint64 syncedMarks = 0, syncedPins = 0;
    QTimer annotationRetry;
    enum class Pause { Ready, RetryProgress, Handled };
    Pause pause = Pause::Ready;
    bool retryOnReturn = false;
    bool syncAfterAnnotations = false;
    crosspoint::Review annotationDecision;
    QVector<crosspoint::Review> reviews;
    void reviewAnnotations();
    void compareAnnotation(crosspoint::Review review);
    void setReviews(QVector<crosspoint::Review> items);
    void configureAnnotations();
    void offerAnnotations();
    void finishSetup(bool annotations);
    bool annotationsDirty() const;
    QWidget &surface;
    ReadingBook &book;
    ReaderSession *const session;
    const QJsonObject &preferences;
    Callbacks callbacks;
    ReadingPage *page = nullptr;
    ReaderBrand brand = ReaderBrand::Other;
    bool sleepWakeSupported = false, wifiControlSupported = false;
    QPointer<SettingsPanel> general;
    QPointer<KosyncPage> settingsPage;

    // Destroy the attempt owner before its client, then the injected transport.
    std::unique_ptr<QNetworkAccessManager> http;
    std::unique_ptr<kosync::Client> client;
    std::unique_ptr<kosync::SyncCoordinator> coordinator;
    QTimer openingGrace;
    QTimer wakeRecovery;
    QMetaObject::Connection recoveryAwake;
    int recoveryChecks = 0;
    void armWakeRecovery(int delay);
    void stopWakeRecovery();
    ReadingTimer intervalClock;
    std::function<void(bool)> presentationReady;
    bool openingNotice = false;
    bool openingSync = false;
    bool inlineSync = false;
    // The next opening-style sync follows a wake, not a book opening.
    bool waking = false;
    QPointer<ui::ModalOverlay> activeDialog;
    QString lastMessage;
    // The last message about running work. It goes away when that work is cancelled.
    QString progressMessage;
    quint64 choiceEpoch = 0;
    bool syncStarted = false;
    QString seenPosition;
    // Also counts skipped openings and deferred choices for the reading interval.
    qint64 submitted = 0;
    bool positionFailed = false;
    bool promptDeferred = false;
    bool comparing = false;

    bool automatic() const;
    QByteArray document() const;
    double percentage() const;
    void setStatus(const QString &message);
    void refreshAccount();
    bool checkedAfterSync = false;
    bool pendingOffer = false;
    bool detectServer(bool afterSync = false, std::function<void()> finished = {});
    bool offerReady() const;
    bool confirmAnnotations(std::function<void()> accept);
    void finishPresentation();
    bool choiceReady() const;
    bool smartJumpPending() const;
    bool canAutoApply() const;
    void openChoice(const kosync::Progress &remote,
                    const SyncedPositionDescription *description = nullptr);
    bool applyPosition(const QString &position);
    void startSync(bool interactive, crosspoint::Review decision, bool recovery);
    void flush(std::function<void()> finished, bool enabled, const char *trigger,
               bool allowReconnect);
    void finish(const QString &message, bool finishing);
    void restart();
    void showOpening();
    void hideOpening();
};
} // namespace reader
} // namespace kobalt
