#pragma once
#include <QWidget>
#include "render/sleep_frame.h"
#include "reader_automation.h"
#include "reader_timing.h"
#include "support/diagnostics.h"
#include <functional>
#include <memory>

namespace kobalt {
class ReaderRefreshPreview;
class ReaderSession;
class ReaderRefreshPage;
class ReaderOrientation;
class ReadingBook;
struct ReadingProgress;
struct ReaderDisplay;
struct ReaderHardware;
struct ReaderHostServices;
struct ReaderIntegrations;
struct ReaderNotice;

namespace reader {
struct PreparedControls;
// Builds hidden reader widgets on the GUI thread. Unclaimed panels can serve
// the next book. Hosts supply their theme. A window that needs to build its
// own controls themes them on first show. With onePart, one call creates one
// part, and the result is false while parts are missing.
bool prepareControls(std::shared_ptr<PreparedControls> &controls, const ReaderDisplay &display,
                     const ReaderHardware &hardware, const ReaderIntegrations &integrations,
                     bool automaticRotation, const QJsonObject *themePreferences = nullptr,
                     QWidget *preparedPage = nullptr, bool onePart = false);
} // namespace reader
enum class OpeningSaveState { Inactive, Sleeping, Awake, Required, LowBatteryShutdown };

// The firmware controller owns opening, authorization and publication lifetime.
// The window returns a retained engine session only after a normal close.
class ReaderWindow : public QWidget, private ReaderAutomation
{
public:
    using QWidget::QWidget;
    // The host transfers the pending open here when it creates the reader.
    std::unique_ptr<OpeningDiagnostics> openingDiagnostics;
    std::function<void(std::unique_ptr<ReaderSession>)> finished;
    // A close from closeForReload() needs the screen again, for one of its
    // choices or because it was abandoned. A host that covers the reader
    // during a reload removes the cover.
    std::function<void()> reloadInterrupted;
    // A replacement book's loader must yield to the old book's save prompt.
    std::function<void(bool)> switchSavePrompt;

    // Only hosts that can switch books provide both callbacks. The key is
    // opaque to the reader. A switch may still stop at a save prompt.
    struct RecentBook
    {
        QString key, title;
        QImage cover;
        bool opensInNickel = false;
    };

    // A provider can be slow. The reply runs on the GUI thread.
    using RecentBooksReady = std::function<void(const QVector<RecentBook> &)>;
    std::function<void(int capacity, RecentBooksReady)> recentBooks;
    std::function<void()> cancelRecentBooks;
    std::function<void(const QString &key)> removeRecentBook;
    // True means validation started. A missing target leaves this reader open.
    std::function<bool(const QString &key)> openRecentBook;
    std::function<void()> recentBookUnavailable;

    // A page host can keep the hidden controls on normal close. Release the
    // book after the close handler returns, before opening another book.
    virtual std::shared_ptr<reader::PreparedControls> park(QWidget *) { return {}; }

    virtual void releaseBook() { }

    virtual bool recentBooksEnabled() const { return false; }

    virtual bool readyForPresentation() const = 0;

    // Owned by this window for its lifetime. A canvas may outlive the reader.
    virtual ReaderRefreshPage *refreshPage() const { return nullptr; }

    // A host that knows the next screen size can wait for the page before rotating.
    virtual void prepareRotation(QSize, std::function<void()> rotate) { rotate(); }

    // Prepare optional page-bound content before the host replaces its opening view.
    // Empty preparation completes synchronously. Cancellation destroys the window.
    virtual void preparePresentation(std::function<void(bool)> finished) { finished(true); }

    virtual void checkpoint() = 0;
    // Back waits for the final sync after saving. Physical Home has already
    // hidden the reader, so its callback reports the local save immediately.
    std::function<void()> returnHome;
    virtual void checkpointForBackground(std::function<void(bool)> done) = 0;
    // The host can foreground the reader before the firmware check completes.
    bool homePositionPending = false;
    // The host has checked the live book and applied any external position.
    virtual void syncOnResume() = 0;

    // A host can resume an external edit in the live session. Discard a
    // superseded request without acknowledging its database snapshot.
    virtual void resumeHostProgress(const ReadingProgress &, std::function<bool()> current,
                                    std::function<void(bool)> done) = 0;

    // Prepare for standby. A static reason means the host should try again.
    virtual const char *prepareForStandby() { return nullptr; }

    bool flushBeforeStandby() { return !prepareForStandby(); }

    virtual bool pendingStorageSave() const { return false; }

    // Shows a notice over the page. False when the window cannot show one now,
    // for example while it is hidden or another notice is open.
    virtual bool showNotice(const ReaderNotice &) { return false; }

    // Cancel revoked native work before hiding can stop the reading interval.
    virtual void revokeNativeReading() { }

    // Turns to a saved position, keeping a way back to the reading position.
    virtual void showPosition(const QString &) { }

    // Revocation drains local data without writing through a revoked native account.
    virtual void finishStorageSave(std::function<void(bool)> finished, bool nativeAllowed = true)
    {
        (void)nativeAllowed;
        finished(true);
    }

    // Sleep cancelled an opening whose reader still owns its final save.
    virtual void setOpeningSaveState(OpeningSaveState) { }

    virtual bool openingSaveParked() const { return false; }

    // An interactive exit may still be saving before the host gets the book back.
    virtual bool exitPending() const { return false; }

    // Back can withdraw a replacement while the current reader still owns its save.
    virtual void cancelSwitchExit() = 0;

    // Whether a close now would hand the book back at once, so a host can
    // build a new window for it. False while a save or an exit is under way.
    virtual bool canReload() const { return false; }

    // Closes as when leaving the book, so that the host can build a new window
    // for it. The last frame stays on screen until the close needs the reader:
    // it can still stop for a synced position, a finish choice or a failed
    // save. Sleep, or Cancel in one of those, abandons the close and the
    // reload with it. Returns whether the close is under way.
    virtual bool closeForReload() { return false; }

    // Whether the close under way came from closeForReload(). The host asks
    // when the close finishes, then builds a new window for the book.
    virtual bool reloadRequested() const { return false; }

    // With save, try the final save for at most usbSaveMilliseconds. Then
    // abandon queued saves and release after active storage users have finished.
    static constexpr int usbSaveMilliseconds = 3000;
    virtual void prepareUsb(std::function<void()> finished, bool save = false) = 0;

    // Covers the page while a power-off or reboot saves the book.
    virtual void showShutdownNotice(bool restarting) { (void)restarting; }

    virtual void prepareShutdown(std::function<void()> finished, bool allowFailedSave = false) = 0;

    virtual sleep::Snapshot powerScreenSnapshot() { return {}; }

    virtual void sleepReader(bool externalScreenVisible = false) = 0;
    // From sleepReader() to wakeReader(), and once a storage transition or
    // close has taken the reader. A reader that is a page of another window
    // does not hide itself for sleep: that window covers it.
    virtual bool asleep() const = 0;

    // A bounded final upload can briefly keep the CPU awake after the sleep view appears.
    virtual bool pendingNetworkSync() const { return false; }

    virtual bool pendingOpeningSync() const { return false; }

    virtual void prepareWake() = 0;
    virtual void cancelWake() = 0;
    virtual void sleepViewReady() = 0;
    virtual void wakeReader() = 0;
    virtual void resumeReadingClock() = 0;
    virtual void progressTick() = 0;
    // Called on the reader's minute tick, while it is visible and awake, so a
    // host's periodic checks share the clock's wakeup instead of their own timer.
    std::function<void()> minuteTicked;
    virtual void refreshHostPresentation() = 0;

    // +1 swipes left, -1 swipes right. Apply the book direction and swipe
    // preferences only when no visible controls need the shortcut.
    virtual void swipeReadingSurface(int direction) = 0;
    virtual void cancelPageGesture() = 0;

    // Logical forward/backward input, independent of touch swipe direction.
    virtual void pageButton(int direction) = 0;

    virtual void physicalPageButton(int key, int direction)
    {
        pageButton(direction);
        Q_UNUSED(key);
    }

    // When the opening began and the host's stages before and around the
    // window's construction. The window adds its own build, theme and show
    // stages and writes "reader-shown" once its page has painted.
    virtual void setOpeningTiming(const QElapsedTimer &, const QJsonObject &) { }

    // When the close began and the stages the window has timed, so the host
    // can add its own and write "book-close".
    virtual ActionTiming closingTiming() const { return {}; }

    virtual ReaderRefreshPreview *refreshPreview() { return nullptr; }

    ReaderAutomation &automation() { return *this; }

private:
    void scriptedPageButton(int direction) override { pageButton(direction); }
};

ReaderWindow *createReaderWindow(std::unique_ptr<ReadingBook> book, ReaderOrientation *orientation,
                                 ReaderHostServices services);
} // namespace kobalt
