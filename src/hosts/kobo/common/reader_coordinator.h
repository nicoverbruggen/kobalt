#pragma once
#include "app/reader_interface.h"
#include "platform/api/reader_update.h"
#include "home_navigation.h"
#include "book_menu.h"
#include "opening_screen.h"
#include "reading_cpus.h"
#include "battery_tracker.h"
#include "native_dialog_overlay.h"
#include "nickel_page.h"
#include "native_font_scale.h"
#include "engine/blaze/adapter/engine_document.h"
#include "reading/reading_progress.h"
#include "storage/reading_history.h"
#include "storage/record_writer.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QSize>
#include <functional>
#include <memory>

class QKeyEvent;

namespace kobalt {
namespace library {
class TransferDialog;
}

namespace native {
class PublicationEndpoint;
}
struct InspectedSource;
class NativeOpening;
class NativePublication;
class NativeLifecycle;
struct PackagePermit;
class NativeAuthorization;
class NativeProgress;
class ReaderSession;
class ReaderOrientation;
class SourceLease;

namespace nickel {
class UpdateWindow;

// park() hides the reader before moving it. Keep Nickel's scale out until
// Qt finishes restyling the controls under the new page.
inline std::shared_ptr<reader::PreparedControls> parkReader(ReaderWindow *window, QWidget *page)
{
    NativeFontScaleScope parking;
    return window->park(page);
}

// Nickel can request standby before a reader exists or after its window closes.
inline std::function<const char *()> readerStandbyCheck(ReaderWindow *reader)
{
    return [window = QPointer<ReaderWindow>(reader)] {
        return window ? window->prepareForStandby() : nullptr;
    };
}

struct ReaderEnvironment;
class BatteryHistory;
class HomeSleepScreen;
class LibrarySession;
class BookTransferSession;
// Every accepted native opening invalidates a closed reader snapshot.
void forgetHomeSleepScreen();

struct CoordinatorBindings
{
    bool (*enabled)();
    // Includes time spent waiting for Nickel before the coordinator existed.
    QElapsedTimer sinceStartup;
    void (*installInput)(QObject *) = nullptr;
    void (*goHome)() = nullptr;
    const void *(*publicationKeys)(const NativeOpening &) = nullptr;
    void (*publicationMismatch)(const NativePublication &, const QString &,
                                const QString &) = nullptr;
    bool (*automaticBookOpening)() = nullptr;
    void (*setAutomaticBookOpening)(bool, std::function<void(bool)>) = nullptr;
    // Library visibility and automatic book opening are independent.
    bool (*showKobaltLibrary)() = nullptr;
    void (*setShowKobaltLibrary)(bool, std::function<void(bool)>) = nullptr;
    // -1 clears the in-memory benchmark choice; 0 and 1 select a reader.
    bool (*setBenchmarkReader)(int) = nullptr;
    void (*configureWifiPower)(ReaderHostServices &, QObject *) = nullptr;
    void (*holdLibraryWifi)(QObject *, std::function<bool(quintptr)>) = nullptr;
    void (*beginOpeningFeedback)(QDialog *, const QElapsedTimer &) = nullptr;
    void (*readerPageAppearing)() = nullptr;
    void (*endOpeningFeedback)(bool presented) = nullptr;
    // Keep the closed reader in its page for the next book. Set it where a
    // move to another page makes Qt style every widget of the reader again.
    bool keepReaderPage = false;
};

// Called by Nickel's Home key filter before it clears native navigation.
bool interceptHomeKey(QKeyEvent *event);

// The retain callback runs synchronously after the coordinator's opening
// checks. Neither the callback nor borrowed firmware arguments are retained.
using RetainOpening = std::function<std::unique_ptr<NativeOpening>()>;

class ReaderCoordinator : public QObject
{
public:
    ReaderCoordinator(ReaderEnvironment &environment, CoordinatorBindings bindings,
                      QObject *parent);
    ~ReaderCoordinator() override;
    bool available() const;
    void finishStartup();
    bool idle() const;
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
    QJsonObject benchmarkState(const QString &identity) const;
    bool selectBenchmarkReader(bool enabled);
    bool clearBenchmarkReader();
    bool benchmarkCommand(const QString &identity, int command, int argument,
                          const QString &anchor = {});
#endif
    bool begin(const RetainOpening &retainOpening, LibraryOpening opening = {});
    bool handleHomeKey(QKeyEvent *event);
    void forgetSleepScreen();
    static void openingInNickel();
    void prepareStartupReader();
    // Shared books leave the Library through Nickel's normal opening path.
    void openLibrary();

    bool bookTransferAvailable() const { return !bookTransferAddress().isEmpty(); }

    library::TransferDialog *showBookTransfer(QWidget *parent, const QString &privateShelf = {});
    // Kobalt's interface fonts, loaded once. The home sleep screen and the
    // Kobalt tab's logo use them outside a book.
    bool loadInterfaceFonts();

private:
    QPointer<nickel::LibrarySession> library;
    QPointer<BookTransferSession> transfer;
    QString bookTransferAddress() const;
    // The Library's page in Nickel's view stack.
    std::unique_ptr<nickel::NickelPage> libraryPage;
    void showLibraryPage();
    void enableLibraryOpening();
    // Removes the Library page and deletes its session.
    void closeLibrary();
    // A Nickel book's reader shows as a page of Nickel's view stack, as
    // Nickel's own reader does, where the firmware has the functions for it.
    // Nickel then lays its own views and dialogs over the book.
    std::unique_ptr<nickel::NickelPage> readerPage;
    std::unique_ptr<nickel::NickelPage> preparedPage;
    NickelPage::Events pageEvents();
    QWidget *openPage(std::unique_ptr<NickelPage> &slot);
    void presentReader(QWidget *reader);
    // Takes the reader out of its page, so that only Kobalt deletes it, and
    // pops the page. Nickel shows its view under the page again.
    void releaseReaderPage();
    // Sends Nickel's lifecycle to the Library session while it exists.
    void routeLifecycleToLibrary();
#ifdef KOBALT_SCENARIO_PLAYER
    // Evaluation packages run the scenarios in the profile's scenarios folder
    // once per process, after the first reader has opened.
    // `again` starts a new run after one that stopped.
    void startScenarios(bool again = false);
    void runScenarios(const QString &path, bool again);
    void showScenarioNotice(const kobalt::ReaderNotice &notice);
    bool scenariosStarted = false, scenariosPlaying = false;
    storage::RecordWriter scenarioWriter{ storage::RecordWriter::Delivery::All };
    // A copy of the last opening before the run, so scenarios can open the
    // same book again.
    std::unique_ptr<NativeOpening> scenarioOpening;
    std::shared_ptr<ReaderDevelopment::SleepOverride> scenarioSleep =
            std::make_shared<ReaderDevelopment::SleepOverride>();
#endif
    bool startupReady = false;
    ReaderEnvironment &environment_;
    CoordinatorBindings bindings_;
    kobalt::NativeLifecycle *lifecycle;
    std::unique_ptr<BatteryTracker> battery;
    std::shared_ptr<BatteryHistory> batteryHistory;
    bool readerVisible = false, pageVisible = false;
    void observeBattery(NativeBatteryStatus status, bool fresh);
    void sampleBattery(NativeBatteryStatus status, bool fresh = false);
    void provideBatteryReport(ReaderHostServices &services);
    ReaderHostServices servicesForReader();
    kobalt::NativeAuthorization *authorization;
    QVector<std::function<void()>> cleanupCallbacks;
    QTimer timer;

    // These owners describe the current or last opening. After ordinary close,
    // session is the sole retained facade and identity/timings remain for reuse
    // and diagnostics. ReadingBook owns the session while its window is open.
    // Keep cleanup explicit: destroying this value never starts a drain.
    struct ReadingRun
    {
        ReadingRun();
        ~ReadingRun();
        ReadingCpus cpus;
        QPointer<kobalt::ReaderWindow> reader;
        QPointer<QDialog> fallbackAlert;
        std::unique_ptr<kobalt::ReaderOpeningView> loading;
        QPointer<QObject> openingInput;
        const kobalt::ReaderInterface *interface = nullptr;
        std::unique_ptr<kobalt::NativeOpening> opening;
        std::unique_ptr<kobalt::NativePublication> nativePublication;
        std::unique_ptr<kobalt::NativeProgress> nativeProgress;
        kobalt::ReadingProgress baseline;
        kobalt::ReadingProgress diskBaseline;
        std::unique_ptr<kobalt::ReaderSession> session;
        std::unique_ptr<kobalt::ReaderOrientation> orientation;
        std::shared_ptr<kobalt::SourceLease> sourceLease;
        QByteArray expectedHash;
        QString identity, filePath, statePath;
        LibraryOpening libraryOpening;
        bool retainedOpening = false;
        std::unique_ptr<OpeningDiagnostics> openingDiagnostics;
        QElapsedTimer openingTimer;
        QJsonObject openingTimings;
        qint64 layoutStarted = 0;

        QJsonObject prepareLoading(const ReaderEnvironment &environment);
        void openingStep(const char *name) const;
        void startProgress();
        int loadingDelay() const;
        qint64 sinceOpeningRelease() const;
        void showLateControls(const QJsonObject &preferences, bool slow);
        void updateOpening(kobalt::OpeningStage stage, int percent);

    private:
        OpeningScreen screen = OpeningScreen::Splash;
        kobalt::OpeningStage openingStage = kobalt::OpeningStage::Content;
        int openingPercent = -1;
        qint64 progressPainted = -1000;
    } run;

    bool disposingForUsb = false;
    // A shown book saves for a bounded time before USB. An opening book or a
    // drain that was already closing the book releases at once.
    bool saveBeforeUsb = false;
    // A cancelled opening or a revoked book can retain a failed local save until unlock.
    QPointer<kobalt::ReaderWindow> heldSave;

    unsigned generation = 0;
    bool busy = false;
    bool updating = false;
#ifdef KOBALT_PACKAGE_READER
    bool updateSaveFailed = false;
    CheckForUpdate updateCheck();
    void installUpdate(const QString &receipt, UpdateChannel channel);
    void validateInstallation();
    // Whether nothing of Kobalt or Nickel's sleep and USB screens is in the way.
    bool canShowValidation() const;
    void showValidationWindow();
    void closeValidationWindow();
    // Keeps a window that only just appeared readable before it closes.
    void finishValidationWindow();
    void validationTimedOut();
    QPointer<UpdateWindow> validationWindow;
    bool validationQueued = false;
    void verifyUpdateRestart(UpdateWindow *window, PackagePermit permit, const QString &ticket);
    bool eventFilter(QObject *, QEvent *event) override;
    bool awaitingReturn = false;
    QString returnTicket;
    QByteArray returnHash;
    void cancelUpdateReturn();
    void tryUpdateReturn();
    std::function<void(std::function<void()>)> finishMigrationOnFirstPage();
#endif
    bool profilePrepared = false;
    // The interface fonts are registered; the Home sleep screen reuses them.
    bool interfaceFontsLoaded = false;
    std::shared_ptr<kobalt::reader::PreparedControls> preparedControls;
    // A new preparation or storage handoff invalidates the queued part's preferences.
    unsigned controlRequest = 0;
    void prepareInterface(QJsonObject &preferences);
    void measureEventDelay(const char *phase);
    void prepareReaderControls(bool preloadBook = false);
    void prepareControlPart(const QJsonObject *snapshot, bool preloadBook = false);
    bool preloadOpportunity() const;
    void preloadLastBook();
    std::unique_ptr<ReaderSession> preparedSession;
    std::unique_ptr<ReaderSession> takePreparedSession();
    // Shown by the next reader: a saved-data reset, or a benchmark result that
    // no reader was open to show.
    kobalt::ReaderNotice pendingNotice;
    std::shared_ptr<kobalt::ReadingHistory::Profile> historyProfile;
    bool profileForSwitch = false;
    void enableRecentBooks(const QString &directory, QPointer<NativeProgress> progress);
    void finishRecentOpening();
    storage::RecordWriter recentWriter{ storage::RecordWriter::Delivery::All };
    QString recentTarget;
    RecentReader recentReader = RecentReader::Kobalt;
    OpeningTap recentTap;
    QPointer<QObject> recentAction;
    HomeNavigation homeNavigation;
    void finishHomeNavigation();
    bool readerOwnsPowerScreen() const;

    void status(const QString &value, const QString &reason = {});
    void hideLoading();
    void drainReadingJobs(std::function<void()> finished);
    void disposeForTransition(std::function<void()> finished, bool nativeAllowed = true,
                              bool usb = false);
    void finishDisposal(const QString &finalStatus, bool nativeAllowed);
    void release(bool endAuthorization = true);
    void cancelOpening();
    void fail(const QString &reason,
              kobalt::OpeningFallback state = kobalt::OpeningFallback::Failure,
              bool publicationRejected = false);
    bool sameBook() const;
    void poll();
    void checkProgressSoon();
    void watch();
    static QString usbPath(QString path);
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
    static bool useBenchmarkTypography(const QString &identity);
#endif
    void returnToNickel();
    void prepareOpening(kobalt::ReaderBookRoute candidate, QJsonObject preferences,
                        bool retry = true);
    void retryOpeningWorker(const char *worker, std::function<void()> retry);
    bool configureLoading(QJsonObject &preferences);
    void showLoading(QJsonObject preferences);
    void startLoading(QJsonObject preferences);
    void missingAssets(bool assetsReady);
    void load(const QJsonObject &globalPreferences, const BookProvider &provider,
              std::shared_ptr<InspectedSource> inspected);
    // A file without saved state can be a moved or copied book. Looks for the record
    // of the other copy on the profile writer, then loads the resources.
    void findMovedBook(const QJsonObject &globalPreferences, bool mayRetry,
                       std::shared_ptr<const InspectedSource> inspected);
    void loadResources(const QJsonObject &globalPreferences, bool mayRetry,
                       std::shared_ptr<const InspectedSource> inspected);

    void showReader();
    kobalt::ReaderWindow *createReader(bool koboCloud);
    std::unique_ptr<HomeSleepScreen> homeSleep;

    // The book being preloaded; see preloadLastBook(). When it is ready it
    // moves into run.session.
    struct Preload
    {
        std::unique_ptr<kobalt::ReaderSession> session;
        std::shared_ptr<kobalt::SourceLease> lease;
        QElapsedTimer started;
    } preload;

    // Writes the last-book record and reads it back for a preload, off the
    // GUI thread.
    std::unique_ptr<kobalt::storage::RecordWriter> lastBook;
    QString lastBookPath() const;
    void rememberLastBook();
    void startPreload(const QString &identity, const QString &path, QJsonObject saved,
                      const QJsonObject &preferences, const native::PublicationEndpoint &source);
    bool canPreload() const;
    void cancelPreload();
    void releaseIdleBook();
    quint64 preloadRequest = 0;
};

} // namespace nickel
} // namespace kobalt
