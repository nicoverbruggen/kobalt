#pragma once
#include "appearance_preview.h"
#include "reading/reader_session.h"
#include <QObject>
#include <QPointer>
#include <functional>
#include <utility>

namespace kobalt {
class ReadingBook;
class ReaderOrientation;

namespace reader {
// One per open book. The window owns the panels and supplies their current
// geometry and visibility, which can change when controls are rebuilt.
class AppearanceController final : public QObject
{
public:
    enum class PreviewState { Absent, Opening, Ready, Failed };
    enum class ApplyState { Idle, Deferred, SavingSettings, Running };
    enum class Destination {
        None,
        Controls,
        ReopenSettings,
        Reading,
        Text,
        Layout,
        Light,
        Stats,
        Chapters,
        Search,
        Bookmarks,
        Seek
    };
    enum class Dismissal { Applied, FailedPreview };
    using Written = std::function<void(const QJsonObject &, bool)>;

    struct Callbacks
    {
        std::function<QSize()> viewport;
        std::function<bool()> canWarm, exiting;
        std::function<void()> refresh, syncPreview, resumeApply, updateHeader;
        std::function<void(Dismissal, bool)> dismiss;
        // Completes before returning. A failed write keeps the draft open for retry.
        std::function<void(const QJsonObject &, Written)> writePreferences;
    };

    AppearanceController(ReadingBook &book, ReaderOrientation *orientation,
                         QJsonObject &preferences, Callbacks callbacks);
    ~AppearanceController() override;
    AppearanceController(const AppearanceController &) = delete;
    AppearanceController &operator=(const AppearanceController &) = delete;

    ReaderSession *preview() const { return preview_.get(); }

    bool ready() const { return previewState_ == PreviewState::Ready; }

    bool panelOpen() const { return panelOpen_; }

    void panelOpened(bool wasVisible);
    void scheduleWarm();
    void mutate(std::function<void(ReaderSession &)> operation);
    void resize(QSize viewport);
    void finishPreview();
    appearance::Requested settingsAppearance() const;
    void applySettings(const appearance::Patch &patch, QSize viewport);
    void setDarkMode(bool enabled);
    void applyBoldReading(const QString &mode);
    void finishApply();

    bool applyingText() const { return applyingText_; }

    void syncLayout();

    ReaderSession *current() const { return edited() && ready() ? preview() : session; }

    void clearPage();

    bool pagePending() const
    {
        return previewPageRequested != 0 && previewPageKey != previewPageRequested;
    }

    // Keep the last complete page visible while a drag or a new render is in progress.
    void showPage(AppearancePreview &view, QWidget &panel, const QRect &bounds,
                  AppearancePreview::Content content, bool dragging);

    bool edited() const { return edited_; }

    // The preview holds these edits while its document opens.
    bool queued() const { return edited_ && !ready(); }

    PreviewState previewState() const { return previewState_; }

    // Returns false if the preview must open before the draft can be saved.
    bool beginSettingsSave();

    bool savingSettings() const { return applyState_ == ApplyState::SavingSettings; }

    void cancelSettingsSave()
    {
        applyState_ = ApplyState::Idle;
        cancelNavigation();
    }

    bool applying() const { return savingSettings() || applyState_ == ApplyState::Running; }

    bool finishPending() const { return applyState_ == ApplyState::Deferred; }

    const QString &error() const { return error_; }

    void setError(QString error) { error_ = std::move(error); }

    void clearError() { error_.clear(); }

    void discard();

    Destination destination() const { return destination_; }

    void request(Destination destination)
    {
        if (!savingSettings())
            destination_ = destination;
    }

    void clearDestination() { destination_ = Destination::None; }

    void cancelNavigation();
    bool externalDestination() const;

    bool panelDestination() const { return appearanceDestination() || externalDestination(); }

    int panelIndex() const { return destination_ == Destination::Text ? 0 : 1; }

    Destination takeDestination();
    // Cancelling panel navigation retains an unanswered request to return
    // to reading. Sleep/hide also cancels a deferred apply, but an already
    // running main apply still completes.
    void clearContinuation();

    void deferApply() { applyState_ = ApplyState::Deferred; }

    void cancelDeferredApply();

private:
    enum class Retention { Release, Reuse };
    ReadingBook &book;
    ReaderSession *const session;
    QPointer<ReaderOrientation> orientation;
    QJsonObject &preferences;
    const Callbacks callbacks;

    QSize appearanceViewport;
    quint64 warmScheduledGeneration = 0;
    quint64 warmAttemptGeneration = 0;
    bool applyingText_ = false;
    bool canWarm() const;
    bool appearanceDestination() const;
    void open(std::function<void(ReaderSession &)> firstEdit = {});
    void opened(bool warming);
    void requestPage(ReaderSession &settings, ReaderSession::PreviewPage kind, int cropTop,
                     int inset);
    void resetPreview();
    void finishPreviewWrite(const QJsonObject &next, bool saved);
    void beginApply(Retention retention = Retention::Release);
    void completeApply(bool successful, bool exiting);

    void setPanelOpen(bool open)
    {
        if (panelOpen_ != open)
            ++panelGeneration_;
        panelOpen_ = open;
    }

    // The drawn preview, with its text crop, for the frame with this image key.
    ReaderSession::AppearanceImage previewPage;
    qint64 previewPageKey = 0, previewPageRequested = 0;
    // Counts preview page requests, so a reply to an older one is ignored.
    quint64 previewPageRequest = 0;
    ReaderSession::PreviewPage previewPageKind = ReaderSession::PreviewPage::Layout;

    std::unique_ptr<ReaderSession> preview_;
    PreviewState previewState_ = PreviewState::Absent;
    ApplyState applyState_ = ApplyState::Idle;
    Destination destination_ = Destination::None;
    Retention retention_ = Retention::Release;
    QString error_;
    quint64 generation_ = 0;
    bool panelOpen_ = false;
    quint64 panelGeneration_ = 0;
    bool edited_ = false;
};
} // namespace reader
} // namespace kobalt
