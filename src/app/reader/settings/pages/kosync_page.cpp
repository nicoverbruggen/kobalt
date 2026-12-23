#include "ui/controls/options/described_option.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/controls/options/radio_list.h"
#include "ui/style/fonts.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "kosync_page.h"
#include "app/reader/settings/dialogs/kosync_schedule_editor.h"
#include "app/reader/settings/dialogs/kosync_schedule_sheet.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QHideEvent>
#include <QHBoxLayout>
#include <QVariant>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QApplication>

namespace kobalt::reader {
namespace metrics = ui::metrics;

namespace {
class NativeSyncIcon final : public QWidget
{
public:
    explicit NativeSyncIcon(QWidget *parent) : QWidget(parent)
    {
        setObjectName("kosyncNativeIcon");
        setFixedSize(ui::px(64), ui::px(64));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::paintOpeningIcon(painter, ui::ControlIcon::Sync, rect(),
                             palette().color(QPalette::WindowText));
    }
};
} // namespace

KosyncPage::KosyncPage(QWidget *parent, QWidget *overlayParent, KeyboardFactory keyboard,
                       KosyncScheduleEditor &scheduleEditor)
    : QWidget(parent),
      scheduleEditor_(&scheduleEditor),
      overlayParent_(overlayParent),
      makeKeyboard_(std::move(keyboard))
{
    setObjectName("kosyncPage");
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    description_ = new ui::InterfaceLabel(strings::get("kosync.description"), this);
    description_->setObjectName("kosyncDescription");
    description_->setTextFormat(Qt::PlainText);
    description_->setWordWrap(true);
    ui::setLook(description_,
                ui::looks::font(metrics::chrome::descriptionText)
                        .filled(ui::Tone::Pressed)
                        .edged(QMargins(0, 0, 0, 1), ui::Tone::Divider)
                        .padded(metrics::spacing::row, metrics::chrome::inset));
    rows->addWidget(description_);

    nativeSyncNotice_ = new QWidget(this);
    auto *noticeRows = new QVBoxLayout(nativeSyncNotice_);
    noticeRows->setContentsMargins(metrics::chrome::inset, metrics::chrome::inset,
                                   metrics::chrome::inset, metrics::chrome::inset);
    noticeRows->addStretch(1);
    auto *noticeLine = new QHBoxLayout;
    noticeLine->setSpacing(0);
    noticeRows->addLayout(noticeLine);
    noticeRows->addStretch(1);
    auto *noticeText = new QWidget(nativeSyncNotice_);
    noticeText->setMaximumWidth(ui::px(680));
    auto *noticeTextRows = new QVBoxLayout(noticeText);
    noticeTextRows->setContentsMargins(0, 0, 0, 0);
    noticeTextRows->setSpacing(metrics::chrome::blockTop);
    noticeLine->addStretch(1);
    noticeLine->addWidget(noticeText, 100);
    noticeLine->addStretch(1);
    noticeTextRows->addWidget(new NativeSyncIcon(noticeText), 0, Qt::AlignHCenter);
    nativeSyncTitle_ = new ui::InterfaceLabel(noticeText);
    nativeSyncTitle_->setObjectName("kosyncNativeTitle");
    nativeSyncStatus_ =
            new ui::InterfaceLabel(strings::get("kosync.native_sync_disabled"), noticeText);
    nativeSyncStatus_->setObjectName("kosyncNativeStatus");
    nativeSyncDetail_ = new ui::InterfaceLabel(noticeText);
    nativeSyncDetail_->setObjectName("kosyncNativeDetail");
    for (auto *label : { nativeSyncTitle_, nativeSyncStatus_, nativeSyncDetail_ }) {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setAlignment(Qt::AlignCenter);
        auto policy = label->sizePolicy();
        policy.setHorizontalPolicy(QSizePolicy::Ignored);
        label->setSizePolicy(policy);
        noticeTextRows->addWidget(label);
    }
    ui::setTreeLook(nativeSyncTitle_, ui::looks::font(metrics::chrome::labelText, true));
    ui::setTreeLook(nativeSyncStatus_, ui::looks::font(metrics::chrome::descriptionText));
    ui::setTreeLook(nativeSyncDetail_, ui::looks::font(metrics::chrome::descriptionText).slanted());
    rows->addWidget(nativeSyncNotice_, 1);

    serverButton_ = ui::makeCaptionButton(this, rows, "kosyncServer", strings::get("kosync.server"),
                                          [this] { edit(0); });
    typeButton_ = ui::makeCaptionButton(this, rows, "kosyncServerType",
                                        strings::get("kosync.server_type"),
                                        [this] { showChoices(true); });
    setServerType(kosync::ServerType::Automatic, false);
    usernameButton_ = ui::makeCaptionButton(this, rows, "kosyncUsername",
                                            strings::get("kosync.username"), [this] { edit(1); });
    passwordButton_ = ui::makeCaptionButton(this, rows, "kosyncPassword",
                                            strings::get("kosync.password"), [this] { edit(2); });
    deviceNameButton_ =
            ui::makeCaptionButton(this, rows, "kosyncDeviceName",
                                  strings::get("kosync.device_name"), [this] { edit(3); });
    matchingButton_ =
            ui::makeCaptionButton(this, rows, "kosyncMatching", strings::get("kosync.matching"),
                                  [this] { showChoices(false); });
    // KOReader's opt-in "Send document metadata", as a checkbox like the
    // General settings options. It is off until the user turns it on.
    metadataOption_ =
            new ui::DescribedOption(strings::get("kosync.send_metadata"),
                                    strings::get("kosync.send_metadata_description"), this);
    metadataOption_->setObjectName("kosyncMetadata");
    auto presentation = metadataOption_->presentation();
    presentation.indicator = ui::DescribedOption::Indicator::Square;
    presentation.pressedFill = true;
    presentation.dividers = Qt::BottomEdge;
    presentation.horizontalInset = metrics::chrome::inset;
    presentation.labelPixels = metrics::chrome::labelText;
    presentation.descriptionPixels = metrics::chrome::descriptionText;
    presentation.indicatorSize = { metrics::chrome::checkSize, metrics::chrome::checkSize };
    presentation.minimumRowHeight = metrics::chrome::optionHeight;
    metadataOption_->setPresentation(presentation);
    rows->addWidget(metadataOption_);
    annotationsOption_ = new ui::DescribedOption(strings::get("crosspoint.include"),
                                                 strings::get("crosspoint.description"), this);
    annotationsOption_->setPresentation(presentation);
    annotationsOption_->setObjectName("kosyncAnnotations");
    rows->addWidget(annotationsOption_);
    connect(annotationsOption_, &QCheckBox::clicked, this, [this](bool checked) {
        annotationsOption_->setChecked(!checked);
        if (annotationsChanged)
            annotationsChanged(checked);
    });
    connect(metadataOption_, &QCheckBox::clicked, this, [this](bool checked) {
        if (sendMetadataChanged)
            sendMetadataChanged(checked);
    });
    login_ = ui::makeButton(this, rows, "kosyncLogin", strings::get("kosync.login"), [this] {
        if (loginRequested)
            loginRequested();
    });
    modeButton_ = ui::makeCaptionButton(this, rows, "kosyncAutomatic", strings::get("kosync.mode"),
                                        [this] { showSchedule(); });
    sync_ = ui::makeButton(this, rows, "kosyncNow", strings::get("kosync.sync_now"),
                           [this] { syncNow(); });
    logout_ = ui::makeButton(this, rows, "kosyncLogout", strings::get("kosync.logout"),
                             [this] { confirmLogout(); });
    ui::buttonIcon(sync_, ui::ControlIcon::Sync);
    ui::buttonIcon(logout_, ui::ControlIcon::Door);
    const int iconInsetAdjustment = ui::px(7);
    for (auto *action : { sync_, logout_ }) {
        action->setIconSize({ metrics::chrome::cellIcon, metrics::chrome::cellIcon });
        static_cast<ui::Button *>(action)->setIconLabelGap(ui::px(12) + iconInsetAdjustment);
    }
    auto rowLook = ui::looks::font(metrics::chrome::labelText)
                           .unedged()
                           .leftAligned()
                           .padded(0, metrics::chrome::inset)
                           .filled(ui::Tone::Paper)
                           .inked(ui::Tone::Ink);
    rowLook.pressed.fill = ui::Tone::Pressed;
    for (auto *field : { serverButton_, typeButton_, usernameButton_, passwordButton_,
                         deviceNameButton_, matchingButton_, modeButton_ }) {
        // Override Nickel's button limits and let the server row fit its description.
        const int height = metrics::chrome::actionHeight;
        const int maximumHeight = field == serverButton_ ? QWIDGETSIZE_MAX : height;
        ui::setLook(field, ui::Look(rowLook).minimumHeight(height).maximumHeight(maximumHeight));
        field->setRule(Qt::BottomEdge);
        field->setIconVisible(false);
        field->setChevron(true);
        field->setValueCaption(true);
        field->setFixedHeight(metrics::chrome::actionHeight);
    }
    for (auto *action : { login_, sync_, logout_ }) {
        static_cast<ui::Button *>(action)->setContentAlignment(Qt::AlignLeft);
        // Match the visible leading edge of the icon to the other settings rows.
        const int inset =
                metrics::chrome::inset - (action->icon().isNull() ? 0 : iconInsetAdjustment);
        auto look = ui::Look(rowLook)
                            .fixedHeight(int(metrics::chrome::actionHeight) - 1)
                            .edged(QMargins(0, 0, 0, 1), ui::Tone::Divider);
        look.padding.setLeft(inset);
        ui::setLook(action, look);
        action->setFixedHeight(metrics::chrome::actionHeight);
    }
    syncInformation_ = new QWidget(this);
    auto *informationRows = new QVBoxLayout(syncInformation_);
    informationRows->setContentsMargins(metrics::chrome::inset, metrics::spacing::row,
                                        metrics::chrome::inset, metrics::spacing::row);
    informationRows->setSpacing(ui::px(12));
    status_ = new ui::InterfaceLabel(syncInformation_);
    status_->setObjectName("kosyncStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    ui::setTreeLook(status_, ui::looks::font(metrics::chrome::descriptionText).captionInk());
    informationRows->addWidget(status_);
    lastSync_ = new ui::InterfaceLabel(syncInformation_);
    lastSync_->setObjectName("kosyncLastSync");
    lastSync_->setTextFormat(Qt::PlainText);
    lastSync_->setWordWrap(true);
    ui::setTreeLook(lastSync_, ui::looks::font(metrics::chrome::descriptionText).captionInk());
    informationRows->addWidget(lastSync_);
    rows->addWidget(syncInformation_);
    setLastSync({});
    setFilenameMatching(false);
    rows->addStretch();
    platform::readerRoot(overlayParent_)->installEventFilter(this);
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive)
                    maskPassword();
            });
    setAccount({}, {}, false, kosync::Mode::Automatic);
}

KosyncPage::~KosyncPage()
{
    dismissEditor();
}

void KosyncPage::detach()
{
    tabOpened = {};
    stateChanged = {};
    serverTypeChanged = {};
    filenameMatchingChanged = {};
    sendMetadataChanged = {};
    deviceNameChanged = {};
    loginRequested = {};
    annotationsChanged = {};
    logoutRequested = {};
    syncRequested = {};
}

void KosyncPage::setNativeCloudSync(const NativeSyncPolicy &policy, ReaderBrand brand)
{
    dismissEditor();
    nativeCloudSync_ = policy.enabled;
    if (nativeCloudSync_) {
        const auto key = policy.descriptionKey;
        const bool builtIn = key.isEmpty() || key == QLatin1String("kosync.native_sync");
        const bool kobo = brand == ReaderBrand::Kobo || key == QLatin1String("kosync.kobo_cloud");
        nativeSyncTitle_->setText(builtIn ? strings::get("kosync.native_sync_title")
                                          : strings::get(key.toUtf8().constData()));
        const auto localData = kobo ? strings::get("kosync.kobo_local_data")
                                    : strings::get("kosync.native_local_data");
        nativeSyncDetail_->setText(localData);
    }
    setStatus({}, false);
}

void KosyncPage::setAccount(const QString &server, const QString &username, bool signedIn,
                            kosync::Mode mode, const QString &system)
{
    server_ = server;
    setServerSystem(system);
    username_ = username;
    signedIn_ = signedIn;
    accountEdited_ = false;
    mode_ = mode;
    modeButton_->setEnabled(signedIn);
    if (!signedIn)
        scheduleEditor_->dismiss();
    else
        scheduleEditor_->setChoices(mode_, schedule_);
    updateModeCaption();
    sync_->setEnabled(signedIn);
    logout_->setEnabled(signedIn);
    setStatus({}, false);
    updateCaptions();
}

void KosyncPage::setSchedule(const kosync::Schedule &schedule)
{
    schedule_ = schedule;
    scheduleEditor_->setChoices(mode_, schedule_);
    updateModeCaption();
}

void KosyncPage::setScheduleFeatures(bool sleepWake, bool wifi)
{
    if (sleepWake_ == sleepWake && wifi_ == wifi)
        return;
    sleepWake_ = sleepWake;
    wifi_ = wifi;
    scheduleEditor_->setFeatures({ sleepWake_, wifi_ });
    updateModeCaption();
}

QString KosyncPage::modeCaption(kosync::Mode mode, const kosync::Schedule &schedule, bool wifi)
{
    QString caption;
    if (mode == kosync::Mode::Manual)
        caption = strings::get("kosync.manual");
    else if (mode == kosync::Mode::ManualSmartSync)
        caption = strings::get("kosync.manual_smart_sync");
    else if (!kosync::syncsWhileReading(schedule))
        caption = strings::get("kosync.automatic_caption_never");
    else if (!wifi)
        caption = KosyncScheduleSheet::intervalLabel(schedule.minutes);
    else
        caption = strings::get(schedule.wakeWifi ? "kosync.automatic_caption_wake"
                                                 : "kosync.automatic_caption_wait")
                          .arg(KosyncScheduleSheet::intervalLabel(schedule.minutes));
    return caption;
}

void KosyncPage::updateModeCaption()
{
    modeButton_->setCaption(modeCaption(mode_, schedule_, wifi_));
    if (stateChanged)
        stateChanged();
}

void KosyncPage::setServerType(kosync::ServerType type, bool basic)
{
    basicAuth_ = basic;
    serverType_ = type;
    typeButton_->setCaption(
            strings::get(type == kosync::ServerType::Automatic          ? "kosync.auto_detect"
                                 : type == kosync::ServerType::Standard ? "kosync.standard"
                                                                        : "crosspoint.system"));
}

void KosyncPage::setServerSystem(const QString &system)
{
    const auto detail = serverType_ == kosync::ServerType::Automatic ? system : QString();
    serverButton_->setMaximumHeight(detail.isEmpty() ? int(metrics::chrome::actionHeight)
                                                     : QWIDGETSIZE_MAX);
    serverButton_->setDescription(detail, ui::CaptionButton::DescriptionStyle::Information);
}

void KosyncPage::showSchedule()
{
    if (signedIn_)
        scheduleEditor_->open(overlayParent_, mode_, schedule_, { sleepWake_, wifi_ });
}

void KosyncPage::updateCaptions()
{
    serverButton_->setCaption(server_.isEmpty() ? strings::get("kosync.not_set") : server_);
    usernameButton_->setCaption(username_.isEmpty() ? strings::get("kosync.not_set") : username_);
    passwordButton_->setCaption(password_.isEmpty() ? strings::get("kosync.not_set")
                                                    : QStringLiteral("••••••••"));
    deviceNameButton_->setCaption(deviceName_.isEmpty() ? defaultDeviceName_ : deviceName_);
}

void KosyncPage::setDeviceName(const QString &name, const QString &defaultName)
{
    deviceName_ = name;
    defaultDeviceName_ = defaultName;
    updateCaptions();
}

void KosyncPage::setFilenameMatching(bool enabled)
{
    filenameMatching_ = enabled;
    matchingButton_->setCaption(
            strings::get(enabled ? "kosync.match_filename" : "kosync.match_binary"));
}

void KosyncPage::setSendMetadata(bool enabled)
{
    metadataOption_->setChecked(enabled);
}

void KosyncPage::clearPassword()
{
    if (password_.isEmpty())
        return;
    password_.clear();
    updateCaptions();
}

QString KosyncPage::lastSyncText(const QDateTime &time)
{
    return strings::get("kosync.last_synced")
            .arg(time.isValid() ? QLocale().toString(time.toLocalTime(), QLocale::ShortFormat)
                                : strings::get("kosync.never"));
}

void KosyncPage::setLastSync(const QDateTime &time)
{
    lastSync_->setText(lastSyncText(time));
    if (stateChanged)
        stateChanged();
}

bool KosyncPage::syncEnabled() const
{
    return sync_->isEnabled();
}

QString KosyncPage::lastSyncText() const
{
    return lastSync_->text();
}

QString KosyncPage::modeCaption() const
{
    return modeButton_->caption();
}

void KosyncPage::syncNow()
{
    if (syncRequested)
        syncRequested();
}

void KosyncPage::setStatus(const QString &status, bool busy)
{
    description_->setVisible(!nativeCloudSync_);
    nativeSyncNotice_->setVisible(nativeCloudSync_);
    status_->setText(status);
    status_->setVisible(!status.isEmpty());
    serverButton_->setVisible(!nativeCloudSync_);
    typeButton_->setVisible(!nativeCloudSync_ && (!basicAuth_ || accountEdited_));
    typeButton_->setEnabled(!busy);
    usernameButton_->setVisible(!nativeCloudSync_);
    deviceNameButton_->setVisible(!nativeCloudSync_);
    matchingButton_->setVisible(!nativeCloudSync_);
    metadataOption_->setVisible(!nativeCloudSync_);
    metadataOption_->setEnabled(!busy);
    annotationsOption_->setVisible(crosspoint_ && !nativeCloudSync_ && signedIn_
                                   && !accountEdited_);
    annotationsOption_->setEnabled(!busy);
    syncInformation_->setVisible(!nativeCloudSync_);
    const bool authenticating = !nativeCloudSync_ && (!signedIn_ || accountEdited_);
    passwordButton_->setVisible(authenticating);
    login_->setVisible(authenticating);
    modeButton_->setVisible(!nativeCloudSync_ && signedIn_ && !accountEdited_);
    sync_->setVisible(!nativeCloudSync_ && signedIn_ && !accountEdited_);
    logout_->setVisible(!nativeCloudSync_ && signedIn_);
    lastSync_->setVisible(signedIn_ && !accountEdited_);
    for (auto *button :
         { static_cast<QPushButton *>(serverButton_), static_cast<QPushButton *>(usernameButton_),
           static_cast<QPushButton *>(passwordButton_),
           static_cast<QPushButton *>(deviceNameButton_),
           static_cast<QPushButton *>(matchingButton_), login_ })
        button->setEnabled(!busy);
    modeButton_->setEnabled(!busy && signedIn_ && !accountEdited_);
    sync_->setEnabled(!busy && signedIn_ && !accountEdited_);
    logout_->setEnabled(!busy && signedIn_);
    if (!logout_->isEnabled() || nativeCloudSync_)
        dismissLogoutConfirmation();
    if (stateChanged)
        stateChanged();
}

void KosyncPage::fitWidth(int width)
{
    // Measure the wrapped message before the pager uses the row's size hint.
    auto *rows = syncInformation_->layout();
    rows->invalidate();
    syncInformation_->setFixedHeight(qMax(rows->minimumSize().height(),
                                          rows->hasHeightForWidth()
                                                  ? rows->totalHeightForWidth(width)
                                                  : rows->sizeHint().height()));
    layout()->invalidate();
}

void KosyncPage::edit(int field)
{
    if (editorDialog || !makeKeyboard_)
        return;
    submitting_ = false;
    const auto titleText = strings::get(field == 0           ? "kosync.server"
                                                : field == 1 ? "kosync.username"
                                                : field == 2 ? "kosync.password"
                                                             : "kosync.device_name_title");
    auto *dialog = new ui::ChoiceModal(overlayParent_, { {}, titleText, {} },
                                       { strings::get("common.cancel"), "kosyncEditCancel" },
                                       { strings::get("common.ok"), "kosyncEditSave" });
    editorDialog = dialog;
    editorDialog->setObjectName("kosyncEditor");
    editorDialog->setDimmed(true);
    editorDialog->setGeometry(overlayParent_->rect());
    auto *card = editorDialog->card();
    auto *editor = new QLineEdit(card);
    kobalt::ui::prepareNativeEditor(editor);
    editor->setObjectName("kosyncInput");
    // Native keys have no click focus. Keep their focus fallback on the input
    // instead of repainting the modal backdrop on every press and release.
    editorDialog->setFocusProxy(editor);
    editor->setMaxLength(field == 0 ? 2048 : field == 3 ? 128 : 256);
    editor->setText(field == 0           ? server_
                            : field == 1 ? username_
                            : field == 2 ? password_
                                         : deviceName_);
    // Use HTTPS as the default when the server has not been set.
    if (field == 0 && server_.isEmpty())
        editor->setText(QStringLiteral("https://"));
    editor->setAccessibleName(titleText);
    editor->setInputMethodHints(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase
                                | (field == 2 ? Qt::ImhSensitiveData : Qt::ImhNone));
    if (field == 2) {
        // Qt can select U+25CF, absent from the bundled interface font on PocketBook.
        // Use the same U+2022 bullet as the password row.
        editor->setStyleSheet(QStringLiteral("QLineEdit { lineedit-password-character: 8226; }"));
        editor->setEchoMode(QLineEdit::Password);
    }
    ui::setLook(editor,
                ui::looks::font(metrics::chrome::labelText)
                        .edged(metrics::control::border, ui::Tone::Disabled)
                        .padded(0)
                        .filled(ui::Tone::Paper)
                        .inked(ui::Tone::Ink));
    editor->setTextMargins(metrics::notice::cardMargins.left(), 0,
                           metrics::notice::cardMargins.right(), 0);
    if (field == 3)
        editor->setPlaceholderText(defaultDeviceName_);
    editor->setMinimumHeight(metrics::chrome::actionHeight);
    // Every field uses the same bordered input in the same inset row. Only the
    // password row adds its reveal button.
    auto *row = new QWidget(card);
    row->setObjectName("kosyncInputRow");
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(metrics::notice::cardMargins.left(),
                               metrics::notice::cardMargins.top(),
                               metrics::notice::cardMargins.right(), metrics::notice::cardGap);
    layout->setSpacing(metrics::notice::cardGap);
    layout->addWidget(editor, 1);
    if (field == 2) {
        auto *reveal = ui::makeButton(row, layout, "kosyncPasswordReveal",
                                      strings::get("kosync.show_password"), [] { });
        reveal->setCheckable(true);
        ui::setLook(reveal, ui::looks::outlined().size(metrics::chrome::labelText));
        reveal->ensurePolished();
        const int showWidth = reveal->sizeHint().width();
        reveal->setText(strings::get("kosync.hide_password"));
        reveal->setFixedWidth(qMax(showWidth, reveal->sizeHint().width()));
        reveal->setText(strings::get("kosync.show_password"));
        reveal->setAccessibleName(strings::get("kosync.show_password_accessible"));
        connect(reveal, &QPushButton::toggled, editor, [editor, reveal](bool visible) {
            editor->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
            editor->setInputMethodHints(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase
                                        | Qt::ImhSensitiveData);
            reveal->setText(
                    strings::get(visible ? "kosync.hide_password" : "kosync.show_password"));
            reveal->setAccessibleName(strings::get(visible ? "kosync.hide_password_accessible"
                                                           : "kosync.show_password_accessible"));
        });
    }
    card->rows()->insertWidget(1, row);
    auto *cancel = dialog->secondaryButton();
    auto *save = dialog->primaryButton();
    const QPointer<KosyncPage> owner(this);
    const QPointer<ui::ModalOverlay> editing(dialog);
    const auto dismiss = [owner, editing] {
        if (owner && editing && owner->editorDialog == editing)
            owner->dismissEditor();
    };
    const auto submit = [this, owner, editing, dismiss, field, editor] {
        if (!owner || !editing || editorDialog != editing || submitting_)
            return;
        submitting_ = true;
        auto text = editor->text();
        // The prefilled scheme alone is not a server.
        if (field == 0
            && (text.trimmed() == QLatin1String("https://")
                || text.trimmed() == QLatin1String("http://")))
            text.clear();
        auto &value = field == 0 ? server_
                : field == 1     ? username_
                : field == 2     ? password_
                                 : deviceName_;
        const bool changed = value != text;
        value = text;
        updateCaptions();
        if (field == 3) {
            if (deviceNameChanged)
                deviceNameChanged(deviceName_);
        } else if (field != 2 && changed) {
            if (field == 0)
                setServerSystem({});
            accountEdited_ = true;
            setStatus(strings::get("kosync.account_changed"), false);
        }
        // Native submission runs inside the controller. Destroy it only after
        // its callback and any duplicate Return signal have returned.
        if (!owner || !editing || editorDialog != editing)
            return;
        editing->hide();
        if (owner)
            QTimer::singleShot(0, owner.data(), dismiss);
    };
    connect(cancel, &QPushButton::clicked, this, dismiss);
    connect(save, &QPushButton::clicked, this, submit);
    connect(editor, &QLineEdit::returnPressed, this, submit);
    editorDialog->dismissed = dismiss;
    keyboard_ = makeKeyboard_(editorDialog, editor);
    keyboard_->setSubmitText(strings::get("common.ok"));
    keyboard_->submitted = submit;
    editorDialog->installEventFilter(this);
    editorDialog->show();
    editorDialog->raise();
    editor->setFocus();
    keyboard_->show();
    placeEditor();
}

void KosyncPage::setAnnotations(bool available, bool enabled)
{
    crosspoint_ = available;
    annotationsOption_->setVisible(available && !nativeCloudSync_ && signedIn_ && !accountEdited_);
    annotationsOption_->setChecked(enabled);
}

ui::NoticeModal *KosyncPage::fallbackDialog(QWidget *parent)
{
    auto *dialog = new ui::NoticeModal(
            parent,
            { strings::get("crosspoint.fallback"), strings::get("crosspoint.fallback_title"), {} },
            { strings::get("common.ok"), "kosyncFallbackOk" });
    dialog->setObjectName("kosyncFallback");
    return dialog;
}

ui::ChoiceModal *KosyncPage::annotationDialog(QWidget *parent, int count)
{
    const auto message = count == 0 ? strings::get("crosspoint.no_conversion")
                                    : strings::get("crosspoint.confirm").arg(count);
    auto *dialog =
            new ui::ChoiceModal(parent, { message, strings::get("crosspoint.title"), {} },
                                { strings::get("common.cancel"), "kosyncAnnotationsCancel" },
                                { strings::get("crosspoint.enable"), "kosyncAnnotationsConfirm" });
    dialog->setObjectName("kosyncAnnotationsDialog");
    return dialog;
}

bool KosyncPage::confirmAnnotations(int count, std::function<void()> accept)
{
    if (logoutDialog_ || editorDialog)
        return false;
    auto *dialog = annotationDialog(overlayParent_, count);
    logoutDialog_ = dialog;
    const auto dismiss = [this] { dismissLogoutConfirmation(); };
    dialog->dismissed = dismiss;
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dialog, accept] {
        if (logoutDialog_ != dialog)
            return;
        dismissLogoutConfirmation();
        accept();
    });
    dialog->show();
    dialog->raise();
    dialog->secondaryButton()->setFocus();
    return dialog->isVisible();
}

void KosyncPage::confirmLogout()
{
    if (logoutDialog_)
        return;
    auto *dialog = new ui::ChoiceModal(
            overlayParent_,
            { strings::get("kosync.logout_description"), strings::get("kosync.logout_title"), {} },
            { strings::get("common.cancel"), "kosyncLogoutCancel" },
            { strings::get("kosync.logout"), "kosyncLogoutConfirm" });
    logoutDialog_ = dialog;
    dialog->setObjectName("kosyncLogoutDialog");
    const auto dismiss = [this] { dismissLogoutConfirmation(); };
    dialog->dismissed = dismiss;
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dialog] {
        if (logoutDialog_ != dialog)
            return;
        dismissLogoutConfirmation();
        if (logoutRequested)
            logoutRequested();
    });
    dialog->show();
    dialog->raise();
    dialog->secondaryButton()->setFocus();
}

void KosyncPage::dismissLogoutConfirmation()
{
    if (logoutDialog_) {
        logoutDialog_->hide();
        logoutDialog_->deleteLater();
        logoutDialog_.clear();
    }
}

void KosyncPage::dismissEditor()
{
    dismissLogoutConfirmation();
    dismissChoices();
    if (scheduleEditor_)
        scheduleEditor_->dismiss();
    if (!editorDialog)
        return;
    keyboard_->hide();
    keyboard_->submitted = {};
    editorDialog->hide();
    keyboard_.reset();
    editorDialog->deleteLater();
    editorDialog = nullptr;
}

void KosyncPage::maskPassword()
{
    if (editorDialog)
        if (auto *reveal = editorDialog->findChild<QPushButton *>("kosyncPasswordReveal"))
            reveal->setChecked(false);
}

void KosyncPage::showChoices(bool serverType)
{
    if (choicesDialog_)
        return;
    auto *dialog = new ui::NoticeModal(
            overlayParent_,
            { {}, strings::get(serverType ? "kosync.server_type" : "kosync.matching_title"), {} },
            { strings::get("common.cancel"),
              serverType ? "kosyncServerTypeCancel" : "kosyncMatchingCancel" });
    choicesDialog_ = dialog;
    dialog->setObjectName(serverType ? "kosyncServerTypeDialog" : "kosyncMatchingDialog");
    dialog->setDimmed(true);
    dialog->setGeometry(overlayParent_->rect());
    auto *choices = new ui::RadioList(dialog->card());
    choices->setUniformRows(false);
    choices->setMinimumRowHeight(metrics::chrome::listActionHeight);
    if (serverType) {
        choices->add("kosyncTypeAuto", strings::get("kosync.auto_detect"),
                     strings::get("kosync.auto_description"));
        choices->add("kosyncTypeCrosspoint", strings::get("crosspoint.system"),
                     strings::get("kosync.crosspoint_description"));
        choices->add("kosyncTypeStandard", strings::get("kosync.standard"),
                     strings::get("kosync.standard_description"));
        choices->setCurrent(int(serverType_));
        choices->chosen = [this](int index) {
            dismissChoices();
            const auto type = static_cast<kosync::ServerType>(index);
            if (syncReady() && serverTypeChanged)
                serverTypeChanged(type);
            else {
                setServerType(type, false);
                setServerSystem({});
            }
        };
    } else {
        choices->add("kosyncBinary", strings::get("kosync.match_binary"),
                     strings::get("kosync.match_binary_description"));
        choices->add("kosyncFilename", strings::get("kosync.match_filename"),
                     strings::get("kosync.match_filename_description"));
        choices->setCurrent(filenameMatching_ ? 1 : 0);
        choices->chosen = [this](int index) {
            dismissChoices();
            if (filenameMatchingChanged)
                filenameMatchingChanged(index == 1);
        };
    }
    dialog->card()->rows()->insertWidget(1, choices);
    const int width = qMin<int>(metrics::notice::cardWidth,
                                overlayParent_->width() - 2 * metrics::notice::sideClearance);
    choices->setFixedHeight(choices->heightForWidth(width - 2 * metrics::control::border));
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this] { dismissChoices(); });
    dialog->dismissed = [this] { dismissChoices(); };
    dialog->show();
    dialog->raise();
}

void KosyncPage::dismissChoices()
{
    if (!choicesDialog_)
        return;
    choicesDialog_->hide();
    choicesDialog_->deleteLater();
    choicesDialog_ = nullptr;
}

void KosyncPage::hideEvent(QHideEvent *event)
{
    dismissEditor();
    clearPassword();
    QWidget::hideEvent(event);
}

void KosyncPage::placeEditor()
{
    if (!editorDialog)
        return;
    const auto bounds = platform::keyboardBounds(platform::readerRoot(overlayParent_));
    int bottom = editorDialog->height() / 2;
    if (!bounds.isEmpty())
        bottom = editorDialog->mapFrom(overlayParent_->window(), bounds.topLeft()).y();
    auto *card = editorDialog->card();
    if (card->height() > bottom && editorDialog->width() > editorDialog->height()) {
        if (auto *row = editorDialog->findChild<QWidget *>("kosyncInputRow"))
            row->layout()->setContentsMargins(metrics::notice::cardMargins.left(), 0,
                                              metrics::notice::cardMargins.right(), 0);
        card->fitToWidth(editorDialog->width() - 2 * int(metrics::notice::sideClearance));
    }
    editorDialog->setCardArea(QRect(0, 0, editorDialog->width(), qMax(1, bottom)));
}

bool KosyncPage::eventFilter(QObject *object, QEvent *event)
{
    if (object == editorDialog && event->type() == QEvent::Hide)
        maskPassword();
    if (object == editorDialog && event->type() == QEvent::Resize && keyboard_) {
        keyboard_->place();
        editorDialog->fitCard();
        placeEditor();
    }
    if (platform::RefreshHintChange::is(event, platform::RefreshHint::KeyboardBounds))
        placeEditor();
    return QWidget::eventFilter(object, event);
}
} // namespace kobalt::reader
