#pragma once
#include <QWidget>
#include "reading/sleep_screen.h"
#include "reader_timing.h"
#include <functional>
#include <memory>

namespace kobalt {
class ReaderSession;
class ReaderOrientation;
class ReadingBook;
struct ReaderHostServices;
struct ReaderNotice;

namespace reader {
struct PreparedControls;
// Builds hidden reader widgets on the GUI thread. Unclaimed panels can serve
// the next book. Hosts supply their theme. A window that needs to build its
// own controls themes them on first show.
void prepareControls(std::shared_ptr<PreparedControls> &controls, const ReaderHostServices &host,
                     bool automaticRotation, const QJsonObject *themePreferences = nullptr);
} // namespace reader
enum class OpeningSaveState { Inactive, Sleeping, Awake, Required, LowBatteryShutdown };

// The firmware controller owns opening, authorization and publication lifetime.
// The window returns a retained engine session only after a normal close.
class ReaderWindow : public QWidget
{
public:
    using QWidget::QWidget;
    std::function<void(std::unique_ptr<ReaderSession>)> finished;
    // A close from closeForReload() needs the screen again, for one of its
    // choices or because it was abandoned. A host that covers the reader
    // during a reload removes the cover.
    std::function<void()> reloadInterrupted;
    virtual bool readyForPresentation() const = 0;

    // A host that knows the next screen size can wait for the page before rotating.
    virtual void prepareRotation(QSize, std::function<void()> rotate) { rotate(); }

    // Prepare optional page-bound content before the host replaces its opening view.
    // Empty preparation completes synchronously. Cancellation destroys the window.
    virtual void preparePresentation(std::function<void(bool)> finished) { finished(true); }

    virtual void checkpoint() = 0;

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
    // Logical forward/backward input, independent of touch swipe direction.
    virtual void pageButton(int direction) = 0;

    virtual void physicalPageButton(int key, int direction)
    {
        pageButton(direction);
        Q_UNUSED(key);
    }

    // For the scenario player: a page key that skips the filter for rapid
    // duplicate input, so a sample measures the turn and not the filter.
    virtual void scriptedPageButton(int direction) { pageButton(direction); }

    // For the scenario player: a panel or pop-up closed so recently that the
    // reader ignores a tap where its close cell was. A person cannot tap again
    // that fast, so the player waits until this ends before its next press.
    virtual bool closeGuardActive() const { return false; }

    // Whether the reading engine has work in flight, such as a layout, a render
    // or drawing the pages beside the current one.
    virtual bool busy() const { return false; }

    // Optional in-memory driver for a temporary benchmark session. Commands
    // use normal reader operations: 1 forward, 2 backward, 3 local page, 4 book start, 5 page anchor.
    virtual QJsonObject benchmarkState() const { return {}; }

    virtual bool benchmarkCommand(int, int, const QString & = {}) { return false; }

    // For the scenario player: what the state report would hold now, built in
    // memory, so a check can read it without waiting for a file.
    virtual QJsonObject inspect() { return {}; }

    // When the opening began and the host's stages before and around the
    // window's construction. The window adds its own build, theme and show
    // stages and writes "reader-shown" once its page has painted.
    virtual void setOpeningTiming(const QElapsedTimer &, const QJsonObject &) { }

    // When the close began and the stages the window has timed, so the host
    // can add its own and write "book-close".
    virtual ActionTiming closingTiming() const { return {}; }

    // For the scenario player: finds `text` as a whole word, turns to the page
    // of its first occurrence and reports its centre in the page widget.
    virtual void locateText(const QString &, std::function<void(QPoint)> found)
    {
        found({ -1, -1 });
    }

    // For the scenario player: the centre of the link with this label on the
    // current page, in the page widget.
    virtual void locateLink(const QString &, std::function<void(QPoint)> found)
    {
        found({ -1, -1 });
    }
};

ReaderWindow *createReaderWindow(std::unique_ptr<ReadingBook> book, ReaderOrientation *orientation,
                                 ReaderHostServices services);
} // namespace kobalt
