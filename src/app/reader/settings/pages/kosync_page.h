#pragma once
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "platform/api/keyboard_controller.h"
#include "platform/api/reader_brand.h"
#include "sync/kosync_schedule.h"
#include "sync/http_headers.h"
#include "reading/native_sync_policy.h"
#include "reading/crosspoint.h"
#include <QPointer>
#include <QDateTime>

namespace kobalt::ui {
class Panel;
}

namespace kobalt::reader {
class KosyncScheduleEditor;
class SyncIcon;
class ScheduleRow;
class SettingsSearch;

class KosyncPage final : public QWidget
{
public:
    KosyncPage(QWidget *parent, QWidget *overlayParent, KeyboardFactory keyboard,
               KosyncScheduleEditor &scheduleEditor);
    ~KosyncPage() override;
    void detach();
    void setAccount(const QString &server, const QString &username, bool signedIn,
                    kosync::Mode mode, const QString &system = {}, bool setupPending = false,
                    const kosync::HttpHeaders &headers = {});

    const kosync::HttpHeaders &headers() const { return headers_; }

    void setServerSystem(const QString &system);
    void setServerType(kosync::ServerType type, bool basic);

    kosync::ServerType serverType() const { return serverType_; }

    std::function<void(kosync::ServerType)> serverTypeChanged;
    void setSchedule(const kosync::Schedule &schedule);
    // Which platform moments the Sync mode sheet offers.
    void setScheduleFeatures(bool sleepWake, bool wifi);
    void setNativeCloudSync(const NativeSyncPolicy &policy, ReaderBrand brand);
    void setLastSync(const QDateTime &time);
    void setDeviceName(const QString &name, const QString &defaultName);
    void setFilenameMatching(bool enabled);
    void setSendMetadata(bool enabled);
    std::function<void(bool)> annotationsChanged;
    void setAnnotations(bool available, bool enabled);
    std::function<void()> reviewRequested;
    void setReviewCount(int count);
    static ui::ModalOverlay *reviewMenu(QWidget *parent, const QVector<crosspoint::Review> &reviews,
                                        std::function<void(crosspoint::Review)> selected);

    struct ReviewDialog
    {
        ui::ModalOverlay *overlay;
        QPushButton *local, *server;
    };

    static ReviewDialog reviewDialog(QWidget *parent, const crosspoint::Review &review);
    static ui::ChoiceModal *annotationDialog(QWidget *parent);
    static ui::NoticeModal *fallbackDialog(QWidget *parent);
    bool confirmAnnotations(std::function<void()> accept);
    void setStatus(const QString &status, bool busy);
    void fitWidth(int width);
    void addSearchEntries(SettingsSearch &search, const QString &path);
    void reveal(const QString &name);

    QString server() const { return server_; }

    QString username() const { return username_; }

    QString password() const { return password_; }

    void clearPassword();
    void dismissEditor();
    QPointer<ui::ModalOverlay> editorDialog;
    // Preparing the page or restoring a selection must not start a network request.
    std::function<void()> tabOpened;
    std::function<void()> loginRequested, logoutRequested, syncRequested, cancelRequested,
            revertRequested;
    std::function<void(QWidget *)> pageChanged;
    std::function<void(bool)> startRequested;

    bool dashboard() const { return syncReady() && view_ == View::Main && isVisible(); }

    bool reviewingSetup() const { return setupPending_ && !accountEdited_ && view_ == View::Setup; }

    void setBookAvailable(bool available) { bookAvailable_ = available; }

    void setCancellable(bool enabled) { cancellable_ = enabled; }

    // Zen mode's settings page offers Sync now and Sync mode on their
    // own, only while this page could offer them.
    bool syncReady() const
    {
        return signedIn_ && !nativeCloudSync_ && !accountEdited_ && !setupPending_;
    }

    bool editing() const { return editorDialog || choicesDialog_ || logoutDialog_; }

    bool syncEnabled() const;
    static QString lastSyncText(const QDateTime &time);
    QString lastSyncText() const;
    static QString modeCaption(kosync::Mode mode, const kosync::Schedule &schedule, bool wifi);
    QString modeCaption() const;
    void syncNow();

    // Called after the account, schedule, last sync or status changes.
    std::function<void()> stateChanged;
    std::function<void(const QString &)> deviceNameChanged;
    std::function<void(bool)> filenameMatchingChanged;
    std::function<void(bool)> sendMetadataChanged;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    enum class View { Main, Account, Advanced, Device, Setup, Later };
    void navigate(View view);
    void present();
    View view_ = View::Main;
    bool setupPending_ = false, busy_ = false, cancellable_ = false;
    QString system_;
    QDateTime lastTime_;
    ui::CaptionButton *account_, *device_, *back_, *progress_;
    QPushButton *identity_;
    QLabel *identityCaption_;
    ScheduleRow *scheduleRow_;
    QWidget *configuration_, *accountSection_, *advanced_;
    QLabel *headline_, *tip_;
    SyncIcon *symbol_;
    QPushButton *start_, *later_, *undo_;

    enum Field { Server, Username, Password, DeviceName, HeaderName, HeaderValue };

    void edit(Field field, int index = -1);
    void updateHeaderRows();
    QStringList missingCloudflareHeaders() const;
    kosync::HttpHeaders headers_;
    QWidget *headersSection_;
    ui::CaptionButton *headersButton_, *addHeaderButton_, *cloudflareButton_;
    void accountChanged(QWidget *row);
    QVector<ui::CaptionButton *> headerFields_;
    void placeEditor();
    void maskPassword();
    void updateCaptions();
    void updateIdentityCaption();
    void updateServerRows();
    void showChoices(bool serverType);
    void dismissChoices();
    void confirmLogout();
    void dismissLogoutConfirmation();
    void showSchedule();
    QPointer<ui::ChoiceModal> logoutDialog_;
    void updateModeCaption();
    QPointer<ui::NoticeModal> choicesDialog_;
    QPointer<KosyncScheduleEditor> scheduleEditor_;
    QWidget *overlayParent_;
    KeyboardFactory makeKeyboard_;
    std::unique_ptr<KeyboardController> keyboard_;
    QString server_, username_, password_, deviceName_, defaultDeviceName_;
    bool signedIn_ = false;
    bool submitting_ = false;
    bool accountEdited_ = false;
    bool nativeCloudSync_ = false;
    kosync::ServerType serverType_ = kosync::ServerType::Automatic;
    bool basicAuth_ = false;
    bool filenameMatching_ = false;
    kosync::Mode mode_ = kosync::Mode::Automatic;
    kosync::Schedule schedule_;
    bool sleepWake_ = false, wifi_ = false;
    ui::CaptionButton *serverButton_, *typeButton_, *usernameButton_, *passwordButton_,
            *deviceNameButton_, *matchingButton_;
    ui::DescribedOption *metadataOption_, *annotationsOption_;
    bool crosspoint_ = false;
    bool bookAvailable_ = true;
    QPushButton *login_, *logout_, *sync_;
    ui::CaptionButton *modeButton_, *review_;
    int reviewCount_ = 0;
    QLabel *description_, *status_, *lastSync_;
    ui::Panel *syncInformation_;
    QWidget *nativeSyncNotice_;
    QLabel *nativeSyncTitle_, *nativeSyncStatus_, *nativeSyncDetail_;
};
} // namespace kobalt::reader
