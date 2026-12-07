#include "ui/style/fonts.h"
#include "platform/api/reader_root.h"
#include "kosync_page.h"
#include "kosync_schedule_sheet.h"
#include "ui/controls/text.h"
#include "ui/style/styles.h"
#include "ui/style/theme.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QHideEvent>
#include <QHBoxLayout>
#include <QDynamicPropertyChangeEvent>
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
    ui::readerStyle(
            description_,
            QString("QLabel{background:palette(midlight);border-bottom:1px solid palette(light);padding:%1px %2px;")
                            .arg(int(metrics::spacing::row))
                            .arg(int(metrics::chrome::inset))
                    + ui::styles::font(metrics::chrome::descriptionText) + "}");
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
    ui::readerStyle(nativeSyncTitle_, ui::styles::font(metrics::chrome::labelText, true));
    ui::readerStyle(nativeSyncStatus_, ui::styles::font(metrics::chrome::descriptionText));
    ui::readerStyle(nativeSyncDetail_,
                    ui::styles::font(metrics::chrome::descriptionText) + "font-style:italic;");
    rows->addWidget(nativeSyncNotice_, 1);

    serverButton_ = ui::makeCaptionButton(this, rows, "kosyncServer", strings::get("kosync.server"),
                                          [this] { edit(0); });
    usernameButton_ = ui::makeCaptionButton(this, rows, "kosyncUsername",
                                            strings::get("kosync.username"), [this] { edit(1); });
    passwordButton_ = ui::makeCaptionButton(this, rows, "kosyncPassword",
                                            strings::get("kosync.password"), [this] { edit(2); });
    deviceNameButton_ =
            ui::makeCaptionButton(this, rows, "kosyncDeviceName",
                                  strings::get("kosync.device_name"), [this] { edit(3); });
    matchingButton_ =
            ui::makeCaptionButton(this, rows, "kosyncMatching", strings::get("kosync.matching"),
                                  [this] { showMatchingChoices(); });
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
    connect(metadataOption_, &QCheckBox::clicked, this, [this](bool checked) {
        if (sendMetadataChanged)
            sendMetadataChanged(checked);
    });
    login_ = ui::makeButton(this, rows, "kosyncLogin", strings::get("kosync.login"), [this] {
        if (loginRequested)
            loginRequested();
    });
    automaticButton_ =
            ui::makeCaptionButton(this, rows, "kosyncAutomatic", strings::get("kosync.automatic"),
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
    const auto rowStyle =
            QString("QPushButton{font-size:%1px;border:0;border-radius:0;text-align:left;padding:0 %2px;"
                    "background:palette(window);color:palette(window-text);} QPushButton:pressed{background:palette(midlight);}")
                    .arg(int(metrics::chrome::labelText))
                    .arg(int(metrics::chrome::inset));
    for (auto *field : { serverButton_, usernameButton_, passwordButton_, deviceNameButton_,
                         matchingButton_, automaticButton_ }) {
        // Override Nickel's button limits and let the server row fit its description.
        const int height = metrics::chrome::actionHeight;
        const int maximumHeight = field == serverButton_ ? QWIDGETSIZE_MAX : height;
        ui::readerStyle(field,
                        rowStyle
                                + QString("QPushButton{min-height:%1px;max-height:%2px;}")
                                          .arg(height)
                                          .arg(maximumHeight));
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
        ui::readerStyle(
                action,
                rowStyle
                        + QString("QPushButton{min-height:%1px;max-height:%1px;border-bottom:1px solid palette(light);padding-left:%2px;}")
                                  .arg(int(metrics::chrome::actionHeight) - 1)
                                  .arg(inset));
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
    ui::readerStyle(status_,
                    "color:palette(placeholder-text);"
                            + ui::styles::font(metrics::chrome::descriptionText));
    informationRows->addWidget(status_);
    lastSync_ = new ui::InterfaceLabel(syncInformation_);
    lastSync_->setObjectName("kosyncLastSync");
    lastSync_->setTextFormat(Qt::PlainText);
    lastSync_->setWordWrap(true);
    ui::readerStyle(lastSync_,
                    "color:palette(placeholder-text);"
                            + ui::styles::font(metrics::chrome::descriptionText));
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
    setAccount({}, {}, false, true);
}

KosyncPage::~KosyncPage()
{
    dismissEditor();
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
                            bool automatic, const QString &system)
{
    server_ = server;
    setServerSystem(system);
    username_ = username;
    signedIn_ = signedIn;
    accountEdited_ = false;
    automatic_ = automatic;
    automaticButton_->setEnabled(signedIn);
    if (!signedIn)
        scheduleEditor_->dismiss();
    else
        scheduleEditor_->setChoices(automatic_, schedule_);
    updateAutomaticCaption();
    sync_->setEnabled(signedIn);
    logout_->setEnabled(signedIn);
    setStatus({}, false);
    updateCaptions();
}

void KosyncPage::setSchedule(const kosync::Schedule &schedule)
{
    schedule_ = schedule;
    scheduleEditor_->setChoices(automatic_, schedule_);
    updateAutomaticCaption();
}

void KosyncPage::setScheduleFeatures(bool sleepWake, bool wifi)
{
    if (sleepWake_ == sleepWake && wifi_ == wifi)
        return;
    sleepWake_ = sleepWake;
    wifi_ = wifi;
    scheduleEditor_->setFeatures({ sleepWake_, wifi_ });
    updateAutomaticCaption();
}

QString KosyncPage::automaticCaption(bool automatic, const kosync::Schedule &schedule, bool wifi)
{
    QString caption;
    if (!automatic)
        caption = strings::get("kosync.automatic_off_caption");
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

void KosyncPage::updateAutomaticCaption()
{
    automaticButton_->setCaption(automaticCaption(automatic_, schedule_, wifi_));
    if (stateChanged)
        stateChanged();
}

void KosyncPage::setServerSystem(const QString &system)
{
    serverButton_->setMaximumHeight(system.isEmpty() ? int(metrics::chrome::actionHeight)
                                                     : QWIDGETSIZE_MAX);
    serverButton_->setDescription(system, ui::CaptionButton::DescriptionStyle::Information);
}

void KosyncPage::showSchedule()
{
    if (signedIn_)
        scheduleEditor_->open(overlayParent_, automatic_, schedule_, { sleepWake_, wifi_ });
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

QString KosyncPage::automaticCaption() const
{
    return automaticButton_->caption();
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
    usernameButton_->setVisible(!nativeCloudSync_);
    deviceNameButton_->setVisible(!nativeCloudSync_);
    matchingButton_->setVisible(!nativeCloudSync_);
    metadataOption_->setVisible(!nativeCloudSync_);
    metadataOption_->setEnabled(!busy);
    syncInformation_->setVisible(!nativeCloudSync_);
    const bool authenticating = !nativeCloudSync_ && (!signedIn_ || accountEdited_);
    passwordButton_->setVisible(authenticating);
    login_->setVisible(authenticating);
    automaticButton_->setVisible(!nativeCloudSync_ && signedIn_ && !accountEdited_);
    sync_->setVisible(!nativeCloudSync_ && signedIn_ && !accountEdited_);
    logout_->setVisible(!nativeCloudSync_ && signedIn_);
    lastSync_->setVisible(signedIn_ && !accountEdited_);
    for (auto *button :
         { static_cast<QPushButton *>(serverButton_), static_cast<QPushButton *>(usernameButton_),
           static_cast<QPushButton *>(passwordButton_),
           static_cast<QPushButton *>(deviceNameButton_),
           static_cast<QPushButton *>(matchingButton_), login_ })
        button->setEnabled(!busy);
    automaticButton_->setEnabled(!busy && signedIn_ && !accountEdited_);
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
    if (field == 2)
        editor->setEchoMode(QLineEdit::Password);
    ui::readerStyle(
            editor,
            QString("QLineEdit{border:%1px solid palette(mid);border-radius:0;padding:0;background:palette(window);color:palette(window-text);")
                            .arg(int(metrics::control::border))
                    + ui::styles::font(metrics::chrome::labelText) + "}");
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
        ui::readerStyle(reveal,
                        ui::styles::outlined() + "QPushButton{"
                                + ui::styles::font(metrics::chrome::labelText) + "}");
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
    dismissMatchingChoices();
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

void KosyncPage::showMatchingChoices()
{
    if (matchingDialog_)
        return;
    auto *dialog =
            new ui::NoticeModal(overlayParent_, { {}, strings::get("kosync.matching_title"), {} },
                                { strings::get("common.cancel"), "kosyncMatchingCancel" });
    matchingDialog_ = dialog;
    dialog->setObjectName("kosyncMatchingDialog");
    dialog->setDimmed(true);
    dialog->setGeometry(overlayParent_->rect());
    auto *choices = new ui::RadioList(dialog->card());
    choices->setUniformRows(false);
    choices->setMinimumRowHeight(metrics::chrome::listActionHeight);
    choices->add("kosyncBinary", strings::get("kosync.match_binary"),
                 strings::get("kosync.match_binary_description"));
    choices->add("kosyncFilename", strings::get("kosync.match_filename"),
                 strings::get("kosync.match_filename_description"));
    choices->setCurrent(filenameMatching_ ? 1 : 0);
    choices->chosen = [this](int index) {
        dismissMatchingChoices();
        if (filenameMatchingChanged)
            filenameMatchingChanged(index == 1);
    };
    dialog->card()->rows()->insertWidget(1, choices);
    const int width = qMin<int>(metrics::notice::cardWidth,
                                overlayParent_->width() - 2 * metrics::notice::sideClearance);
    choices->setFixedHeight(choices->heightForWidth(width - 2 * metrics::control::border));
    connect(dialog->primaryButton(), &QPushButton::clicked, this,
            [this] { dismissMatchingChoices(); });
    dialog->dismissed = [this] { dismissMatchingChoices(); };
    dialog->show();
    dialog->raise();
}

void KosyncPage::dismissMatchingChoices()
{
    if (!matchingDialog_)
        return;
    matchingDialog_->hide();
    matchingDialog_->deleteLater();
    matchingDialog_ = nullptr;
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
    const auto bounds =
            platform::readerRoot(overlayParent_)->property("reader_keyboard_bounds").toRect();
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
    if (event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()
                == "reader_keyboard_bounds")
        placeEditor();
    return QWidget::eventFilter(object, event);
}
} // namespace kobalt::reader
