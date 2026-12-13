#pragma once
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "platform/api/keyboard_controller.h"
#include "platform/api/reader_brand.h"
#include "sync/kosync_schedule.h"
#include "reading/native_sync_policy.h"
#include <QPointer>
#include <QDateTime>

namespace kobalt::reader {
class KosyncScheduleEditor;

class KosyncPage final : public QWidget
{
public:
    KosyncPage(QWidget *parent, QWidget *overlayParent, KeyboardFactory keyboard,
               KosyncScheduleEditor &scheduleEditor);
    ~KosyncPage() override;
    void detach();
    void setAccount(const QString &server, const QString &username, bool signedIn, bool automatic,
                    const QString &system = {});
    void setServerSystem(const QString &system);
    void setSchedule(const kosync::Schedule &schedule);
    // Which platform moments the Automatic sync sheet offers.
    void setScheduleFeatures(bool sleepWake, bool wifi);
    void setNativeCloudSync(const NativeSyncPolicy &policy, ReaderBrand brand);
    void setLastSync(const QDateTime &time);
    void setDeviceName(const QString &name, const QString &defaultName);
    void setFilenameMatching(bool enabled);
    void setSendMetadata(bool enabled);
    void setStatus(const QString &status, bool busy);
    void fitWidth(int width);

    QString server() const { return server_; }

    QString username() const { return username_; }

    QString password() const { return password_; }

    void clearPassword();
    void dismissEditor();
    QPointer<ui::ModalOverlay> editorDialog;
    // Only an explicit tab visit starts server detection. Preparing the page
    // and restoring a selection must not start a network request.
    std::function<void()> tabOpened;
    std::function<void()> loginRequested, logoutRequested, syncRequested;

    // Zen mode's settings page offers Sync now and Automatic sync on their
    // own, only while this page could offer them.
    bool syncReady() const { return signedIn_ && !nativeCloudSync_ && !accountEdited_; }

    bool syncEnabled() const;
    static QString lastSyncText(const QDateTime &time);
    QString lastSyncText() const;
    static QString automaticCaption(bool automatic, const kosync::Schedule &schedule, bool wifi);
    QString automaticCaption() const;
    void syncNow();

    // Called after the account, schedule, last sync or status changes.
    std::function<void()> stateChanged;
    std::function<void(const QString &)> deviceNameChanged;
    std::function<void(bool)> filenameMatchingChanged;
    std::function<void(bool)> sendMetadataChanged;

protected:
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void edit(int field);
    void placeEditor();
    void maskPassword();
    void updateCaptions();
    void showMatchingChoices();
    void dismissMatchingChoices();
    void confirmLogout();
    void dismissLogoutConfirmation();
    void showSchedule();
    QPointer<ui::ChoiceModal> logoutDialog_;
    void updateAutomaticCaption();
    QPointer<ui::NoticeModal> matchingDialog_;
    QPointer<KosyncScheduleEditor> scheduleEditor_;
    QWidget *overlayParent_;
    KeyboardFactory makeKeyboard_;
    std::unique_ptr<KeyboardController> keyboard_;
    QString server_, username_, password_, deviceName_, defaultDeviceName_;
    bool signedIn_ = false;
    bool submitting_ = false;
    bool accountEdited_ = false;
    bool nativeCloudSync_ = false;
    bool filenameMatching_ = false;
    bool automatic_ = true;
    kosync::Schedule schedule_;
    bool sleepWake_ = false, wifi_ = false;
    ui::CaptionButton *serverButton_, *usernameButton_, *passwordButton_, *deviceNameButton_,
            *matchingButton_;
    ui::DescribedOption *metadataOption_;
    QPushButton *login_, *logout_, *sync_;
    ui::CaptionButton *automaticButton_;
    QLabel *description_, *status_, *lastSync_;
    QWidget *syncInformation_, *nativeSyncNotice_;
    QLabel *nativeSyncTitle_, *nativeSyncStatus_, *nativeSyncDetail_;
};
} // namespace kobalt::reader
