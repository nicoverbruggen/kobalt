#include "ui/controls/options/described_option.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/action_menu.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/labels/private_text_label.h"
#include <QKeyEvent>
#include "ui/controls/paging.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/controls/options/radio_list.h"
#include "ui/style/fonts.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "kosync_page.h"
#include "app/reader/settings/settings_rows.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/settings_search.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/panel.h"
#include "app/reader/views/sync_choice.h"
#include "ui/style/private_text.h"
#include "app/reader/settings/dialogs/kosync_schedule_editor.h"
#include "app/reader/settings/dialogs/kosync_schedule_sheet.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "ui/controls/text_field.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QHideEvent>
#include <QHBoxLayout>
#include <QVariant>
#include <QLocale>
#include <QPainter>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QApplication>

namespace kobalt::reader {
namespace metrics = ui::metrics;

class SyncIcon final : public QWidget
{
public:
    explicit SyncIcon(QWidget *parent, const char *name, int size) : QWidget(parent)
    {
        setObjectName(name);
        setFixedSize(size, size);
    }

    void setIcon(ui::ControlIcon icon)
    {
        if (icon_ == icon)
            return;
        icon_ = icon;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::paintOpeningIcon(painter, icon_, rect(), palette().color(QPalette::WindowText));
    }

private:
    ui::ControlIcon icon_ = ui::ControlIcon::Sync;
};

// The preview and its caption share one focus target and one pressed state.
class ScheduleRow final : public ui::Button
{
public:
    explicit ScheduleRow(QWidget *parent) : ui::Button(parent)
    {
        setObjectName("kosyncScheduleRow");
        setText(strings::get("kosync.when_heading"));
        setFocusPolicy(Qt::NoFocus);
        const int height = metrics::chrome::actionHeight + ui::px(144);
        ui::setLook(this,
                    ui::looks::font(metrics::chrome::labelText)
                            .padded(0)
                            .unedged()
                            .fixedHeight(height));
        setFixedHeight(height);
    }

    void present(const kosync::Schedule &schedule, bool sleepWake, const QString &caption)
    {
        if (schedule == schedule_ && sleepWake == sleepWake_ && caption == caption_)
            return;
        schedule_ = schedule;
        sleepWake_ = sleepWake;
        caption_ = caption;
        setAccessibleDescription(caption);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        namespace chrome = metrics::chrome;
        using ui::ControlIcon;
        using ui::px;
        QPainter p(this);
        const auto colors = ui::themeColors(this);
        const auto ink = colors.ink;
        const int inset = chrome::inset, row = chrome::actionHeight;
        p.fillRect(rect(), isDown() ? colors.pressedPaper : colors.paper);
        const int size = chrome::cellIcon;
        ui::controlIcon(ControlIcon::Clock, ink)
                .paint(&p, QRect(inset - px(7), (row - size) / 2, size, size));
        ui::controlIcon(ControlIcon::Next, ink)
                .paint(&p,
                       QRect(width() - chrome::chevronRight - px(14), row / 2 - px(14), px(28),
                             px(28)));
        const int left = inset + size + px(20);
        const int available = qMax(1, width() - left - chrome::actionRight);
        const auto line = [&](const QString &text, int y, int pixels, QColor color) {
            p.setFont(ui::interfaceFont(pixels));
            p.setPen(color);
            ui::drawInterfaceText(p, QRect(left, y - px(24), available, px(48)),
                                  ui::elideInterfaceText(text, p.font(), available),
                                  Qt::AlignVCenter | Qt::AlignLeft);
        };
        line(text(), row / 2 - chrome::noteLinePitch / 2, chrome::labelText, ink);
        line(caption_, row / 2 + chrome::noteLinePitch / 2, chrome::descriptionText,
             colors.secondaryInk);
        const int count = sleepWake_ ? 4 : 3;
        int index = 0;
        const auto moment = [&](ControlIcon icon, QString label, bool active) {
            const int span = width() - 2 * inset;
            const int start = inset + span * index / count;
            const int end = inset + span * (++index) / count;
            const QRect cell(start, row, end - start, px(116));
            if (!active) {
                label = strings::get("kosync.off_short").arg(label);
                if (!isDown()) {
                    p.save();
                    p.setClipRect(cell);
                    p.setPen(QPen(colors.lightHintPaper, metrics::control::border));
                    const int pitch = qMax(1, int(metrics::notice::backdropPitch));
                    for (int x = cell.left() - cell.height(); x < cell.right(); x += pitch)
                        p.drawLine(x, cell.top(), x + cell.height(), cell.bottom());
                    p.restore();
                }
            }
            auto edges = ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge;
            if (index == count)
                edges |= Qt::RightEdge;
            ui::paintEdges(p, cell, edges, ui::dividerColor(this));
            const auto color = active ? ink : colors.secondaryInk;
            ui::controlIcon(icon, color)
                    .paint(&p, QRect(cell.center().x() - px(22), row + px(15), px(44), px(44)));
            p.setFont(ui::interfaceFont(chrome::captionText));
            p.setPen(color);
            ui::drawInterfaceText(
                    p, QRect(start, row + px(62), cell.width(), px(46)),
                    ui::elideInterfaceText(label, p.font(), qMax(1, cell.width() - px(4))),
                    Qt::AlignCenter);
        };
        moment(ControlIcon::Dictionary, strings::get("kosync.open_short"), schedule_.onOpen);
        moment(ControlIcon::Clock,
               schedule_.minutes < 0 ? strings::get("kosync.read_short")
                       : schedule_.minutes == 0
                       ? strings::get("kosync.page_short")
                       : strings::get("kosync.minutes_short").arg(schedule_.minutes),
               kosync::syncsWhileReading(schedule_));
        if (sleepWake_)
            moment(ControlIcon::Moon, strings::get("kosync.sleep_short"), schedule_.onSleepWake);
        moment(ControlIcon::Door, strings::get("kosync.close_short"), schedule_.onClose);
        p.fillRect(0, height() - 1, width(), 1, colors.divider);
    }

private:
    kosync::Schedule schedule_;
    QString caption_;
    bool sleepWake_ = false;
};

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
    noticeTextRows->addWidget(new SyncIcon(noticeText, "kosyncNativeIcon", ui::px(64)), 0,
                              Qt::AlignHCenter);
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

    namespace chrome = metrics::chrome;
    using ui::ControlIcon;
    const auto field = [&](const char *name, const char *label, ControlIcon icon,
                           std::function<void()> action) {
        auto *button = ui::listAction(this, rows, name, strings::get(label), std::move(action),
                                      false, chrome::actionHeight);
        ui::buttonIcon(button, icon);
        button->setIconVisible(true);
        button->setChevron(true);
        button->setValueCaption(true);
        return button;
    };
    const auto primary = [&](const char *name, const char *label, std::function<void()> action,
                             bool dashboard = false) {
        auto *box = new QWidget(this);
        auto *line = new QVBoxLayout(box);
        line->setSpacing(ui::px(16));
        line->setContentsMargins(chrome::inset, ui::px(dashboard ? 18 : 34), chrome::inset,
                                 ui::px(dashboard ? 44 : 16));
        const int height = ui::px(dashboard ? 118 : 104);
        auto *actionButton = new ui::ActionButton(strings::get(label), box);
        actionButton->setObjectName(name);
        actionButton->setFocusPolicy(Qt::NoFocus);
        actionButton->setPrimaryAction(true);
        line->addWidget(actionButton);
        connect(actionButton, &QPushButton::clicked, this, std::move(action));
        auto look = ui::looks::font(ui::px(dashboard ? 35 : 32))
                            .filled(ui::Tone::Ink)
                            .inked(ui::Tone::Paper)
                            .unedged()
                            .padded(0)
                            .fixedHeight(height);
        look.pressed.fill = ui::Tone::Pressed;
        look.pressed.ink = ui::Tone::Ink;
        ui::setLook(actionButton, look);
        actionButton->setFixedHeight(height);
        actionButton->setIconLabelGap(ui::px(18));
        rows->addWidget(box);
        return actionButton;
    };
    back_ = field("kosyncBack", "kosync.back", ControlIcon::Back, [this] {
        navigate(view_ == View::Advanced && syncReady() ? View::Account : View::Main);
    });
    back_->setChevron(false);
    ui::setLook(back_, ui::ownLook(back_).fixedHeight(ui::px(90)));
    back_->setFixedHeight(ui::px(90));
    syncInformation_ = new ui::Panel(this);
    auto *info = new QHBoxLayout(syncInformation_);
    info->setSpacing(ui::px(24));
    symbol_ = new SyncIcon(syncInformation_, "kosyncStatusIcon", ui::px(72));
    info->addWidget(symbol_);
    auto *words = new QVBoxLayout;
    words->setSpacing(ui::px(10));
    info->addLayout(words, 1);
    headline_ = new ui::InterfaceLabel(syncInformation_);
    headline_->setObjectName("kosyncHeadline");
    ui::setTreeLook(headline_, ui::looks::brand(ui::px(58)));
    words->addWidget(headline_);
    description_ = new ui::InterfaceLabel(syncInformation_);
    description_->setObjectName("kosyncDescription");
    status_ = new ui::InterfaceLabel(syncInformation_);
    status_->setObjectName("kosyncStatus");
    lastSync_ = new ui::InterfaceLabel(syncInformation_);
    lastSync_->setObjectName("kosyncLastSync");
    for (auto *label : { description_, status_, lastSync_ }) {
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        ui::setTreeLook(label, ui::looks::font(chrome::descriptionText).inked(ui::Tone::Note));
        words->addWidget(label);
    }
    ui::setTreeLook(description_, ui::looks::font(ui::px(28)).inked(ui::Tone::Note));
    rows->addWidget(syncInformation_);
    sync_ = primary(
            "kosyncNow", "kosync.sync_now",
            [this] {
                if (busy_ && cancellable_ && cancelRequested)
                    cancelRequested();
                else
                    syncNow();
            },
            true);
    sync_->setIconSize({ ui::px(46), ui::px(46) });
    review_ = field("crosspointReviewChanges", "crosspoint.review", ControlIcon::Annotate, [this] {
        if (reviewRequested)
            reviewRequested();
    });
    review_->setRule(ui::Edges(Qt::TopEdge) | Qt::BottomEdge);
    configuration_ = settingsRows::section(this, rows, "kosyncConfiguration",
                                           strings::get("kosync.configuration"));
    auto *accountHeader = new ui::Panel(this);
    accountHeader->setDividers(Qt::BottomEdge);
    accountHeader->setFixedHeight(ui::px(193));
    rows->addWidget(accountHeader);
    auto *signedIn = new QHBoxLayout(accountHeader);
    signedIn->setContentsMargins(chrome::inset, 0, chrome::inset, 1);
    signedIn->setSpacing(ui::px(20));
    auto *check = new SyncIcon(accountHeader, "kosyncSignedInIcon", ui::px(64));
    check->setIcon(ControlIcon::CheckCircle);
    signedIn->addWidget(check);
    auto *identityText = new QVBoxLayout;
    signedIn->addLayout(identityText, 1);
    identityText->setSpacing(ui::px(10));
    identityText->addStretch();
    auto *title = new ui::InterfaceLabel(strings::get("kosync.connected"), accountHeader);
    ui::setTreeLook(title, ui::looks::brand(ui::px(56)));
    identityText->addWidget(title);
    identityCaption_ = new ui::InterfaceLabel(accountHeader);
    identityCaption_->setTextFormat(Qt::PlainText);
    identityCaption_->installEventFilter(this);
    identityCaption_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui::setTreeLook(identityCaption_, ui::looks::font(ui::px(27)).inked(ui::Tone::Note));
    identityText->addWidget(identityCaption_);
    identityText->addStretch();
    identity_ = ui::makeButton(accountHeader, signedIn, "kosyncIdentity",
                               strings::get("kosync.change"), [this] {
                                   accountEdited_ = true;
                                   navigate(View::Main);
                               });
    ui::setLook(identity_, ui::looks::outlined().size(chrome::labelText));
    signedIn->setAlignment(identity_, Qt::AlignVCenter);
    progress_ = field("kosyncProgress", "kosync.progress", ControlIcon::Dictionary, [] { });
    progress_->setCaption(strings::get("kosync.included"));
    progress_->setChevron(false);
    progress_->setAttribute(Qt::WA_TransparentForMouseEvents);
    serverButton_ =
            field("kosyncServer", "kosync.server", ControlIcon::Globe, [this] { edit(Server); });
    usernameButton_ = field("kosyncUsername", "kosync.username", ControlIcon::Person,
                            [this] { edit(Username); });
    passwordButton_ = field("kosyncPassword", "kosync.password", ControlIcon::Lock,
                            [this] { edit(Password); });
    login_ = primary("kosyncLogin", "kosync.login", [this] {
        if (loginRequested)
            loginRequested();
    });
    typeButton_ = field("kosyncServerType", "kosync.server_type", ControlIcon::Settings,
                        [this] { showChoices(true); });
    headersButton_ = field("kosyncHeaders", "kosync.advanced", ControlIcon::Advanced,
                           [this] { navigate(View::Advanced); });
    headersButton_->setDescription(strings::get("kosync.advanced_description"),
                                   ui::CaptionButton::DescriptionStyle::Compact);
    headersSection_ = settingsRows::section(this, rows, "kosyncHeadersSection",
                                            strings::get("kosync.headers"));
    addHeaderButton_ = field("kosyncAddHeader", "kosync.add_header", ControlIcon::Plus,
                             [this] { edit(HeaderName); });
    cloudflareButton_ =
            field("kosyncCloudflare", "kosync.cloudflare", ControlIcon::MagicWand, [this] {
                const auto missing = missingCloudflareHeaders();
                if (missing.isEmpty())
                    return;
                const int first = headers_.size();
                for (const auto &name : missing)
                    headers_.append(kosync::HttpHeader{ name, {} });
                updateHeaderRows();
                accountChanged(headerFields_[2 * first]);
            });
    cloudflareButton_->setDescription(strings::get("kosync.cloudflare_description"),
                                      ui::CaptionButton::DescriptionStyle::Compact);
    cloudflareButton_->setChevron(false);
    undo_ = ui::makeButton(this, rows, "kosyncUndo", strings::get("kosync.undo_edit"), [this] {
        if (revertRequested)
            revertRequested();
    });
    deviceNameButton_ = field("kosyncDeviceName", "kosync.device_name", ControlIcon::Bookmark,
                              [this] { edit(DeviceName); });
    advanced_ =
            settingsRows::section(this, rows, "kosyncAdvanced", strings::get("kosync.advanced"));
    matchingButton_ = field("kosyncMatching", "kosync.matching", ControlIcon::Books,
                            [this] { showChoices(false); });
    const auto option = [&](const char *name, const char *label, const char *detail,
                            ControlIcon icon) {
        auto *check =
                settingsRows::settingsOption(this, name, strings::get(label), strings::get(detail));
        auto look = check->presentation();
        look.wrapLabel = true;
        look.minimumRowHeight = chrome::actionHeight;
        look.descriptionPadding = 0;
        check->setPresentation(look);
        check->setLeadingIcon(icon);
        rows->addWidget(check);
        return check;
    };
    metadataOption_ = option("kosyncMetadata", "kosync.send_metadata",
                             "kosync.send_metadata_description", ControlIcon::Note);
    annotationsOption_ = option("kosyncAnnotations", "crosspoint.include", "crosspoint.description",
                                ControlIcon::Annotate);
    connect(annotationsOption_, &QCheckBox::clicked, this, [this](bool checked) {
        if (!reviewingSetup())
            annotationsOption_->setChecked(!checked);
        if (annotationsChanged)
            annotationsChanged(checked);
    });
    connect(metadataOption_, &QCheckBox::clicked, this, [this](bool checked) {
        if (sendMetadataChanged)
            sendMetadataChanged(checked);
    });
    modeButton_ =
            field("kosyncAutomatic", "kosync.mode", ControlIcon::Sync, [this] { showSchedule(); });
    scheduleRow_ = new ScheduleRow(this);
    rows->addWidget(scheduleRow_);
    connect(scheduleRow_, &QPushButton::clicked, this, [this] {
        if (!busy_)
            scheduleEditor_->open(overlayParent_, mode_, schedule_, { sleepWake_, wifi_ },
                                  KosyncScheduleSheet::Entry::Schedule);
    });
    tip_ = new ui::InterfaceLabel(this);
    tip_->setWordWrap(true);
    ui::setTreeLook(tip_,
                    ui::looks::font(chrome::descriptionText)
                            .inked(ui::Tone::Note)
                            .padded(ui::px(24), chrome::inset));
    rows->addWidget(tip_);
    start_ = primary("kosyncStart", "kosync.start", [this] {
        if (view_ == View::Later)
            navigate(View::Setup);
        else if (startRequested)
            startRequested(crosspoint_ && annotationsOption_->isChecked());
    });
    // The Settings pager keeps both setup actions together.
    auto *actions = start_->parentWidget();
    later_ = ui::makeButton(actions, static_cast<QVBoxLayout *>(actions->layout()), "kosyncLater",
                            strings::get("kosync.later"), [this] { navigate(View::Later); });
    auto *signOut =
            field("kosyncLogout", "kosync.logout", ControlIcon::Door, [this] { confirmLogout(); });
    signOut->setChevron(false);
    logout_ = signOut;
    for (auto *button : { later_, undo_ }) {
        auto look = ui::looks::font(chrome::labelText)
                            .filled(ui::Tone::Paper)
                            .inked(ui::Tone::Ink)
                            .unedged()
                            .padded(0)
                            .fixedHeight(ui::px(94));
        look.pressed.fill = ui::Tone::Pressed;
        ui::setLook(button, look);
    }
    accountSection_ = settingsRows::section(this, rows, "kosyncAccountSection",
                                            strings::get("kosync.account_device"));
    account_ = field("kosyncAccount", "kosync.account", ControlIcon::Person,
                     [this] { navigate(View::Account); });
    device_ = field("kosyncDeviceOptions", "kosync.options", ControlIcon::Settings,
                    [this] { navigate(View::Device); });
    setServerType(kosync::ServerType::Automatic, false);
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
    cancelRequested = {};
    revertRequested = {};
    startRequested = {};
    annotationsChanged = {};
    logoutRequested = {};
    syncRequested = {};
    reviewRequested = {};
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
                            kosync::Mode mode, const QString &system, bool setupPending,
                            const kosync::HttpHeaders &headers)
{
    const bool changed = accountEdited_ || signedIn_ != signedIn || setupPending_ != setupPending;
    if (!signedIn || changed) {
        view_ = setupPending ? (isVisible() ? View::Setup : View::Later) : View::Main;
    }
    setupPending_ = setupPending;
    server_ = server;
    headers_ = headers;
    username_ = username;
    signedIn_ = signedIn;
    accountEdited_ = false;
    setServerSystem(system);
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
    if (changed && isVisible() && pageChanged)
        pageChanged(nullptr);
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
    using ui::ControlIcon;
    const bool setup = reviewingSetup();
    ui::buttonIcon(modeButton_,
                   mode_ == kosync::Mode::Manual                    ? ControlIcon::HandTap
                           : mode_ == kosync::Mode::ManualSmartSync ? ControlIcon::MagicWand
                           : setup                                  ? ControlIcon::Clock
                                                                    : ControlIcon::Sync);
    const bool nothing = !kosync::syncsWhileReading(schedule_) && !schedule_.onOpen
            && !schedule_.onClose && (!sleepWake_ || !schedule_.onSleepWake);
    auto caption = strings::get(mode_ == kosync::Mode::Manual ? "kosync.manual_summary"
                                        : mode_ == kosync::Mode::ManualSmartSync
                                        ? "kosync.smart_summary"
                                        : "kosync.automatic_short");
    if (setup && mode_ == kosync::Mode::Automatic) {
        const auto interval =
                nothing ? strings::get("kosync.no_times") : modeCaption(mode_, schedule_, false);
        caption += QStringLiteral(" · ") + interval.toLower();
    }
    modeButton_->setCaption(caption);
    scheduleRow_->present(schedule_, sleepWake_,
                          nothing ? strings::get("kosync.no_times")
                                  : modeCaption(kosync::Mode::Automatic, schedule_, wifi_));
    if (stateChanged)
        stateChanged();
}

void KosyncPage::setServerType(kosync::ServerType type, bool basic)
{
    basicAuth_ = basic;
    serverType_ = type;
    updateServerRows();
}

void KosyncPage::setServerSystem(const QString &system)
{
    system_ = system;
    updateServerRows();
    updateCaptions();
}

void KosyncPage::updateServerRows()
{
    const bool automatic = serverType_ == kosync::ServerType::Automatic;
    auto caption = strings::get(automatic ? "kosync.auto_detect"
                                        : serverType_ == kosync::ServerType::Standard
                                        ? "kosync.standard"
                                        : "crosspoint.system");
    // Long product names need the URL row's wrapping information line.
    const bool compact = automatic && syncReady() && !basicAuth_
            && (system_ == strings::get("crosspoint.system")
                || system_ == strings::get("kosync.system_compatible"));
    if (compact)
        caption += QStringLiteral(" · ") + system_;
    typeButton_->setCaption(caption);
    const auto detail = automatic && !compact ? system_ : QString();
    const auto maximum = detail.isEmpty() ? int(metrics::chrome::actionHeight) : QWIDGETSIZE_MAX;
    auto look = ui::ownLook(serverButton_);
    if (look.maxHeight != maximum)
        ui::setLook(serverButton_, look.maximumHeight(maximum));
    serverButton_->setDescription(detail, ui::CaptionButton::DescriptionStyle::Information);
    serverButton_->setAccessibleDescription(automatic ? system_ : QString());
}

void KosyncPage::showSchedule()
{
    if (signedIn_ && !busy_)
        scheduleEditor_->open(overlayParent_, mode_, schedule_, { sleepWake_, wifi_ },
                              KosyncScheduleSheet::Entry::Mode);
}

void KosyncPage::updateCaptions()
{
    const auto identity =
            username_ + (system_.isEmpty() ? QString() : QStringLiteral(" · ") + system_);
    identity_->setAccessibleDescription(identity);
    updateIdentityCaption();
    account_->setCaption(identity);
    device_->setCaption(deviceName_.isEmpty() ? defaultDeviceName_ : deviceName_);
    serverButton_->setCaption(server_.isEmpty() ? strings::get("kosync.not_set") : server_);
    usernameButton_->setCaption(username_.isEmpty() ? strings::get("kosync.not_set") : username_);
    passwordButton_->setCaption(password_.isEmpty() ? strings::get("kosync.not_set")
                                                    : QStringLiteral("••••••••"));
    updateHeaderRows();
    deviceNameButton_->setCaption(deviceName_.isEmpty() ? defaultDeviceName_ : deviceName_);
}

QStringList KosyncPage::missingCloudflareHeaders() const
{
    QStringList missing;
    missing << QStringLiteral("CF-Access-Client-Id") << QStringLiteral("CF-Access-Client-Secret");
    for (const auto &header : headers_) {
        for (int i = missing.size() - 1; i >= 0; --i) {
            if (header.name.compare(missing.at(i), Qt::CaseInsensitive) == 0)
                missing.removeAt(i);
        }
    }
    return missing;
}

void KosyncPage::updateHeaderRows()
{
    auto *rows = static_cast<QVBoxLayout *>(layout());
    while (headerFields_.size() > 2 * headers_.size()) {
        auto *button = headerFields_.takeLast();
        rows->removeWidget(button);
        delete button;
    }
    while (headerFields_.size() < 2 * headers_.size()) {
        const int index = headerFields_.size() / 2;
        const bool secret = headerFields_.size() % 2;
        const auto id = (secret ? QByteArray("kosyncHeaderValue") : QByteArray("kosyncHeaderName"))
                + QByteArray::number(index + 1);
        auto *button = ui::listAction(
                this, nullptr, id.constData(),
                strings::get(secret ? "kosync.header_value" : "kosync.header_name").arg(index + 1),
                [this, index, secret] { edit(secret ? HeaderValue : HeaderName, index); }, false,
                metrics::chrome::actionHeight);
        ui::buttonIcon(button, secret ? ui::ControlIcon::Lock : ui::ControlIcon::Globe);
        button->setIconVisible(true);
        button->setChevron(true);
        button->setValueCaption(true);
        rows->insertWidget(rows->indexOf(addHeaderButton_), button);
        headerFields_.append(button);
    }
    for (int i = 0; i < headers_.size(); ++i) {
        const auto &header = headers_.at(i);
        headerFields_[2 * i]->setCaption(header.name);
        headerFields_[2 * i + 1]->setCaption(header.value.isEmpty() ? strings::get("kosync.not_set")
                                                                    : QStringLiteral("••••••••"));
    }
}

void KosyncPage::updateIdentityCaption()
{
    identityCaption_->setText(ui::elideInterfaceText(identity_->accessibleDescription(),
                                                     identityCaption_->font(),
                                                     identityCaption_->width()));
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
            .arg(time.isValid() ? syncTimeText(time.toLocalTime(), QDateTime::currentDateTime())
                                : strings::get("kosync.never"));
}

void KosyncPage::setLastSync(const QDateTime &time)
{
    const auto text = lastSyncText(time);
    if (lastTime_ == time && lastSync_->text() == text)
        return;
    lastTime_ = time;
    lastSync_->setText(text);
    present();
    if (stateChanged)
        stateChanged();
}

bool KosyncPage::syncEnabled() const
{
    return bookAvailable_ && syncReady() && !busy_;
}

QString KosyncPage::lastSyncText() const
{
    return lastSyncText(lastTime_);
}

QString KosyncPage::modeCaption() const
{
    return modeCaption(mode_, schedule_, wifi_);
}

void KosyncPage::syncNow()
{
    if (syncRequested)
        syncRequested();
}

void KosyncPage::addSearchEntries(SettingsSearch &search, const QString &path)
{
    // Hidden subpages still participate in Settings search. Never index account values.
    const auto add = [&](QAbstractButton *row, const QString &section = QString()) {
        search.addEntry(SettingsPage::Kosync,
                        section.isEmpty() ? path : path + QStringLiteral(" › ") + section,
                        row->objectName(), row->text(),
                        row == headersButton_ ? row->accessibleDescription() : QString());
    };
    if (!syncReady()) {
        search.addPage(SettingsPage::Kosync, path, this);
        if (!login_->isHidden() && !nativeCloudSync_)
            add(login_);
        if (!start_->isHidden() && !nativeCloudSync_)
            add(start_);
        return;
    }
    add(sync_);
    add(modeButton_);
    if (mode_ == kosync::Mode::Automatic)
        add(scheduleRow_);
    add(account_);
    add(device_);
    add(serverButton_, account_->text());
    if (!basicAuth_)
        add(typeButton_, account_->text());
    add(usernameButton_, account_->text());
    add(headersButton_, account_->text());
    add(logout_, account_->text());
    add(deviceNameButton_, device_->text());
    add(matchingButton_, device_->text());
    add(metadataOption_, device_->text());
    add(annotationsOption_, device_->text());
}

void KosyncPage::reveal(const QString &name)
{
    if (!syncReady())
        return;
    const auto *widget = findChild<QWidget *>(name);
    if (widget == serverButton_ || widget == typeButton_ || widget == usernameButton_
        || widget == headersButton_ || widget == logout_)
        navigate(View::Account);
    else if (widget == deviceNameButton_ || widget == matchingButton_ || widget == metadataOption_
             || widget == annotationsOption_)
        navigate(View::Device);
    else
        navigate(View::Main);
}

void KosyncPage::navigate(View view)
{
    view_ = view;
    if (view == View::Setup)
        updateModeCaption();
    present();
    if (pageChanged)
        pageChanged(nullptr);
}

void KosyncPage::setStatus(const QString &status, bool busy)
{
    busy_ = busy;
    status_->setText(status);
    present();
    if (stateChanged)
        stateChanged();
}

void KosyncPage::present()
{
    using ui::ControlIcon;
    const bool active = !nativeCloudSync_;
    const bool advanced = active && view_ == View::Advanced;
    const bool login = active && !advanced && (!signedIn_ || accountEdited_);
    const bool setup = active && reviewingSetup();
    const bool paused = active && setupPending_ && !accountEdited_ && view_ == View::Later;
    const bool main = syncReady() && view_ == View::Main;
    const bool account = syncReady() && view_ == View::Account;
    const bool device = syncReady() && view_ == View::Device;
    const bool cancel = main && busy_ && cancellable_;
    const auto status = status_->text();
    const bool saved = status == strings::get("kosync.device_name_saved")
            || status == strings::get("kosync.matching_changed");
    const bool success = (saved && main) || status == strings::get("kosync.up_to_date")
            || status == strings::get("crosspoint.success")
            || status == strings::get("kosync.resumed");
    const bool pending = status == strings::get("kosync.pending");
    const bool neutral = status == strings::get("kosync.skipped")
            || status == strings::get("kosync.kept_local")
            || status == strings::get("kosync.jump_pending")
            || status == strings::get("kosync.retry_later");
    const bool detail = !status.isEmpty() && !success && status != strings::get("kosync.signed_in")
            && status != strings::get("kosync.signed_out");
    nativeSyncNotice_->setVisible(!active);
    back_->setText(strings::get(advanced && syncReady() ? "kosync.account" : "kosync.back"));
    back_->setVisible(account || device || advanced);
    syncInformation_->setVisible(main || login || paused
                                 || ((setup || account || device) && detail));
    const auto title = login      ? "kosync.welcome"
            : paused              ? "kosync.unfinished"
            : busy_               ? "kosync.running"
            : neutral             ? "kosync.title"
            : pending             ? "kosync.choose"
            : detail              ? "kosync.attention"
            : lastTime_.isValid() ? "kosync.success"
            : !bookAvailable_     ? "kosync.connected"
                                  : "kosync.ready";
    headline_->setText(strings::get(title));
    headline_->setVisible(main || login || paused);
    symbol_->setVisible(main);
    const bool intro = login || paused;
    const auto top = ui::px(intro ? 36 : main ? 34 : 16);
    auto *info = syncInformation_->layout();
    const QMargins margins(metrics::chrome::inset, top, metrics::chrome::inset,
                           ui::px(intro ? 36 : 18));
    if (info->contentsMargins() != margins) {
        info->setContentsMargins(margins);
        syncInformation_->setDividers(intro ? ui::Edges(Qt::BottomEdge) : ui::Edges{});
    }
    const auto icon = busy_ || login || paused || neutral ? ControlIcon::Sync
            : pending                                     ? ControlIcon::Dictionary
            : detail                                      ? ControlIcon::Warning
            : lastTime_.isValid()                         ? ControlIcon::CheckCircle
                                                          : ControlIcon::Sync;
    symbol_->setIcon(icon);
    const bool first = main && !detail && !lastTime_.isValid();
    description_->setVisible((login && !detail) || paused || pending || first
                             || (main && !bookAvailable_ && !detail));
    if (paused)
        description_->setText(strings::get("kosync.paused")
                                      .arg(username_,
                                           system_.isEmpty()
                                                   ? strings::get("kosync.system_compatible")
                                                   : system_));
    else if (first || (main && !bookAvailable_ && !detail))
        description_->setText(strings::get(!bookAvailable_ ? "library.sync_hint"
                                                   : mode_ == kosync::Mode::Automatic
                                                   ? "kosync.no_sync_yet"
                                                   : "kosync.first_sync"));
    else if (pending)
        description_->setText(strings::get("kosync.compare_again"));
    else if (login)
        description_->setText(
                strings::get(accountEdited_ ? "kosync.account_changed" : "kosync.description"));
    status_->setVisible(detail && !pending);
    lastSync_->setVisible(main && !detail && !first);
    const auto primary = [&](QPushButton *button, bool visible) {
        button->setVisible(visible);
        button->parentWidget()->setVisible(visible);
        button->setEnabled(visible && !busy_);
    };
    review_->setVisible(main && reviewCount_ > 0 && !pending);
    review_->setEnabled(!busy_);
    sync_->parentWidget()->setVisible(main);
    sync_->setEnabled(bookAvailable_ && main && (!busy_ || cancel));
    const auto action = strings::get(cancel ? "kosync.cancel_sync" : "kosync.sync_now");
    if (sync_->text() != action || sync_->icon().isNull()) {
        sync_->setText(action);
        ui::buttonIcon(sync_, cancel ? ControlIcon::Close : ControlIcon::Sync);
    }
    configuration_->setVisible(main);
    accountSection_->setVisible(main);
    account_->setVisible(main);
    device_->setVisible(main);
    identity_->parentWidget()->setVisible(setup);
    identity_->setEnabled(!busy_);
    progress_->setVisible(setup);
    serverButton_->setVisible(account || login);
    usernameButton_->setVisible(account || login);
    passwordButton_->setVisible(login);
    primary(login_, login);
    // Keep the override below the form during sign-in, beside the URL in Account.
    if (account || login || setup) {
        auto *rows = static_cast<QVBoxLayout *>(layout());
        QWidget *after = account ? static_cast<QWidget *>(serverButton_)
                                 : static_cast<QWidget *>(annotationsOption_);
        if (rows->indexOf(typeButton_) != rows->indexOf(after) + 1) {
            rows->removeWidget(typeButton_);
            rows->insertWidget(rows->indexOf(after) + 1, typeButton_);
        }
    }
    typeButton_->setVisible(
            (account && !basicAuth_) || (setup && !basicAuth_ && !crosspoint_)
            || (login && (serverType_ != kosync::ServerType::Automatic || !server_.isEmpty())));
    headersButton_->setVisible(account || login);
    headersButton_->setEnabled(!busy_);
    headersSection_->setVisible(advanced);
    addHeaderButton_->setVisible(advanced);
    addHeaderButton_->setEnabled(!busy_);
    cloudflareButton_->setVisible(advanced && !missingCloudflareHeaders().isEmpty());
    cloudflareButton_->setEnabled(!busy_);
    for (auto *button : headerFields_) {
        button->setVisible(advanced);
        button->setEnabled(!busy_);
    }
    undo_->setVisible(login && signedIn_);
    deviceNameButton_->setVisible(device);
    advanced_->setVisible(device);
    matchingButton_->setVisible(device);
    metadataOption_->setVisible(device || setup);
    annotationsOption_->setVisible(device || setup);
    annotationsOption_->setEnabled(crosspoint_ && !busy_);
    annotationsOption_->setDescription(
            strings::get(crosspoint_ ? "crosspoint.description" : "crosspoint.unsupported"));
    modeButton_->setVisible(main || setup);
    scheduleRow_->setVisible(main && mode_ == kosync::Mode::Automatic);
    tip_->setVisible(setup);
    tip_->setText(strings::get(!bookAvailable_                            ? "library.sync_hint"
                                       : mode_ == kosync::Mode::Automatic ? "kosync.first_auto"
                                                                          : "kosync.first_manual"));
    primary(start_, setup || paused);
    start_->setText(strings::get(bookAvailable_ && setup && mode_ == kosync::Mode::Automatic
                                         ? "kosync.start"
                                         : "kosync.finish"));
    later_->setVisible(setup);
    logout_->setVisible(account || paused);
    for (auto *button : { serverButton_, usernameButton_, typeButton_, passwordButton_,
                          deviceNameButton_, matchingButton_ })
        button->setEnabled(!busy_);
    for (auto *button : { undo_, later_ })
        button->setEnabled(!busy_);
    metadataOption_->setEnabled(!busy_);
    modeButton_->setEnabled(signedIn_ && !accountEdited_ && (!busy_ || cancel));
    logout_->setEnabled(signedIn_ && !busy_);
    if (!logout_->isEnabled() || nativeCloudSync_)
        dismissLogoutConfirmation();
}

void KosyncPage::fitWidth(int width)
{
    // Measure the wrapped message before the pager uses the row's size hint.
    auto *rows = syncInformation_->layout();
    const auto inset = rows->contentsMargins();
    const int icon = symbol_->isHidden() ? 0 : symbol_->width();
    const int available =
            qMax(1, width - inset.left() - inset.right() - (icon ? icon + rows->spacing() : 0));
    int height = headline_->isHidden() ? 0 : headline_->sizeHint().height();
    for (auto *label : { description_, status_, lastSync_ }) {
        if (!label->isHidden()) {
            if (height)
                height += rows->itemAt(1)->layout()->spacing();
            height += label->heightForWidth(available);
        }
    }
    syncInformation_->setFixedHeight(qMax(icon, height) + inset.top() + inset.bottom());
    layout()->invalidate();
}

void KosyncPage::accountChanged(QWidget *row)
{
    accountEdited_ = signedIn_;
    setStatus(signedIn_ ? strings::get("kosync.account_changed") : QString(), false);
    if (pageChanged)
        pageChanged(row);
}

void KosyncPage::edit(Field field, int index)
{
    if (editorDialog || !makeKeyboard_)
        return;
    submitting_ = false;
    const bool header = field == HeaderName || field == HeaderValue;
    const bool secret = field == Password || field == HeaderValue;
    const bool adding = field == HeaderName && index < 0;
    const auto titleText = adding ? strings::get("kosync.add_header")
            : header              ? headerFields_[2 * index + (field == HeaderValue)]->text()
                                  : strings::get(field == Server             ? "kosync.server"
                                                         : field == Username ? "kosync.username"
                                                         : field == Password ? "kosync.password"
                                                                             : "kosync.device_name_title");
    const auto fieldText = [this, field, index]() -> QString & {
        switch (field) {
        case Server:
            return server_;
        case Username:
            return username_;
        case Password:
            return password_;
        case DeviceName:
            return deviceName_;
        case HeaderName:
            return headers_[index].name;
        case HeaderValue:
            return headers_[index].value;
        }
        Q_UNREACHABLE();
    };
    const auto hint =
            field == HeaderName && !adding ? strings::get("kosync.remove_header_hint") : QString();
    auto *dialog = new ui::ChoiceModal(overlayParent_, { hint, titleText, {} },
                                       { strings::get("common.cancel"), "kosyncEditCancel" },
                                       { strings::get("common.ok"), "kosyncEditSave" });
    editorDialog = dialog;
    editorDialog->setObjectName("kosyncEditor");
    editorDialog->setDimmed(true);
    editorDialog->setGeometry(overlayParent_->rect());
    auto *card = editorDialog->card();
    auto *editor = new ui::TextField(card);
    editor->setObjectName("kosyncInput");
    // Native keys have no click focus. Keep their focus fallback on the input
    // instead of repainting the modal backdrop on every press and release.
    editorDialog->setFocusProxy(editor);
    editor->setMaxLength(header                        ? (secret ? 4096 : 128)
                                 : field == Server     ? 2048
                                 : field == DeviceName ? 128
                                                       : 256);
    if (secret)
        editor->setEchoMode(QLineEdit::Password);
    if (!adding)
        editor->setText(fieldText());
    else
        editor->setPlaceholderText(strings::get("kosync.new_header_name"));
    // Use HTTPS as the default when the server has not been set.
    if (field == Server && server_.isEmpty())
        editor->setText(QStringLiteral("https://"));
    editor->setAccessibleName(titleText);
    editor->setInputMethodHints(editor->inputMethodHints() | Qt::ImhNoPredictiveText
                                | Qt::ImhNoAutoUppercase
                                | (secret ? Qt::ImhSensitiveData : Qt::ImhNone));
    ui::setLook(editor,
                ui::looks::font(metrics::chrome::labelText)
                        .edged(metrics::control::border, ui::Tone::Disabled)
                        .padded(0)
                        .filled(ui::Tone::Paper)
                        .inked(ui::Tone::Ink));
    editor->setTextMargins(metrics::notice::cardMargins.left(), 0,
                           metrics::notice::cardMargins.right(), 0);
    if (field == DeviceName)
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
    if (field == Password) {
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
            editor->setInputMethodHints(editor->inputMethodHints() | Qt::ImhNoPredictiveText
                                        | Qt::ImhNoAutoUppercase | Qt::ImhSensitiveData);
            reveal->setText(
                    strings::get(visible ? "kosync.hide_password" : "kosync.show_password"));
            reveal->setAccessibleName(strings::get(visible ? "kosync.hide_password_accessible"
                                                           : "kosync.show_password_accessible"));
        });
    }
    card->rows()->insertWidget(1, row);
    auto *cancel = dialog->secondaryButton();
    auto *save = dialog->primaryButton();
    save->setFocusPolicy(Qt::TabFocus);
    const QPointer<KosyncPage> owner(this);
    const QPointer<ui::ModalOverlay> editing(dialog);
    const auto dismiss = [owner, editing] {
        if (owner && editing && owner->editorDialog == editing)
            owner->dismissEditor();
    };
    const auto submit = [this, owner, editing, dismiss, field, editor, fieldText, header, index,
                         adding] {
        if (!owner || !editing || editorDialog != editing || submitting_)
            return;
        submitting_ = true;
        editor->finishComposition();
        auto text = editor->text();
        // The prefilled scheme alone is not a server.
        if (field == Server
            && (text.trimmed() == QLatin1String("https://")
                || text.trimmed() == QLatin1String("http://")))
            text.clear();
        if (field == HeaderName)
            text = text.trimmed();
        if (header && !adding && index >= headers_.size())
            return dismiss();
        const bool changed = adding ? !text.isEmpty() : fieldText() != text;
        if (changed) {
            if (adding)
                headers_.append(kosync::HttpHeader{ text, {} });
            else if (field == HeaderName && text.isEmpty())
                headers_.removeAt(index);
            else {
                if (field == Server && !server_.isEmpty())
                    headers_.clear();
                fieldText() = text;
            }
            updateCaptions();
        }
        if (field == DeviceName) {
            if (deviceNameChanged)
                deviceNameChanged(deviceName_);
        } else if (field != Password && changed) {
            if (field == Server)
                setServerSystem({});
            QWidget *focus = nullptr;
            if (adding)
                focus = headerFields_.last();
            else if (header)
                focus = headerFields_.value(2 * index + (field == HeaderValue), addHeaderButton_);
            accountChanged(focus);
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
    annotationsOption_->setChecked(available && enabled);
    present();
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

void KosyncPage::setReviewCount(int count)
{
    if (count == reviewCount_)
        return;
    reviewCount_ = count;
    review_->setCaption(count == 1 ? strings::get("annotations.summary_one")
                                   : strings::get("annotations.summary").arg(count));
    present();
}

ui::ModalOverlay *KosyncPage::reviewMenu(QWidget *parent,
                                         const QVector<crosspoint::Review> &reviews,
                                         std::function<void(crosspoint::Review)> selected)
{
    QVector<ui::ActionMenuItem> rows;
    for (const auto &review : reviews) {
        const bool bookmark = review.key.startsWith("b");
        auto item = ui::actionItem(
                strings::get(bookmark ? "bookmarks.icon_bookmark" : "annotations.note"),
                "crosspointChange" + QString::number(rows.size()),
                bookmark ? ui::ControlIcon::Bookmark : ui::ControlIcon::Note,
                [selected, review] { selected(review); }, true);
        item.description = review.excerpt.simplified();
        rows.append(item);
    }
    auto *menu =
            new ui::ActionMenu(parent, { {}, strings::get("crosspoint.review"), {}, {} }, rows);
    menu->setObjectName("crosspointChanges");
    menu->setDimmed(true);
    menu->setGeometry(parent->rect());
    menu->fitCard();
    return menu;
}

// Reading a copy never resolves it. Both tabs remember their own page.
class ReviewReader final : public ui::Panel
{
public:
    ReviewReader(ui::ModalOverlay *dialog, const crosspoint::Review &review, bool startOnServer)
        : ui::Panel(dialog), dialog(dialog), current(startOnServer ? 1 : 0)
    {
        namespace chrome = metrics::chrome;
        setObjectName("crosspointReader");
        setAttribute(Qt::WA_NoMousePropagation);
        auto *header = new ui::Panel(this, Qt::BottomEdge);
        header->setFixedHeight(chrome::actionHeight + metrics::control::border);
        auto *bar = new QHBoxLayout(header);
        bar->setContentsMargins(0, 0, 0, metrics::control::border);
        bar->setSpacing(0);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        layout->addWidget(header);
        layout->addStretch();
        for (int i = 0; i < 2; ++i) {
            auto *tab = new ui::ActionButton(
                    strings::get(i ? "crosspoint.server" : "crosspoint.local"), header);
            tabs[i] = tab;
            tab->setObjectName(i ? "crosspointServerTab" : "crosspointLocalTab");
            tab->setCheckable(true);
            tab->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
            ui::setLook(
                    tab,
                    ui::looks::font(chrome::labelText).bare().fixedHeight(chrome::actionHeight));
            bar->addWidget(tab, 1);
            connect(tab, &QPushButton::clicked, this, [this, i] { select(i); });
            auto *text = new ui::PagedText(this);
            copies[i] = text;
            text->setTextFont(ui::interfaceFont(chrome::labelText));
            text->setMargins({ chrome::inset, chrome::blockTop, chrome::inset, chrome::blockTop });
            const auto &value = i ? review.remote : review.local;
            text->setPlainText(value.isEmpty() ? strings::get("crosspoint.empty") : value);
        }
        auto *close = new ui::CellButton(ui::ControlIcon::Close, header);
        close->setObjectName("crosspointReaderClose");
        close->setAccessibleName(strings::get("kosync.close_short"));
        close->setRule(Qt::LeftEdge);
        close->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        bar->addWidget(close);
        connect(close, &QPushButton::clicked, this, [this] { leave(); });
        pager = new ui::PagerBar(this, "crosspointReader");
        pager->onTurn(this, [this](int direction) {
            auto *text = copies[current];
            text->setPage(pager->turnTarget(direction));
            pager->setPage(text->page(), text->pages());
        });
        hide();
    }

    void open()
    {
        dialog->card()->hide();
        show();
        raise();
        select(current);
        tabs[current]->setFocus();
    }

    void leave()
    {
        hide();
        dialog->card()->show();
        dialog->fitCard();
        dialog->setFocus();
    }

private:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape)
            leave();
        else
            ui::Panel::keyPressEvent(event);
    }

    void resizeEvent(QResizeEvent *) override { select(current); }

    void select(int index)
    {
        const int row = metrics::chrome::actionHeight;
        current = index;
        for (int i = 0; i < 2; ++i) {
            tabs[i]->setChecked(i == index);
            copies[i]->setVisible(i == index);
        }
        auto *text = copies[index];
        const int top = row + metrics::control::border;
        text->fitWithPager({ 0, top, width(), qMax(1, height() - top) }, row);
        pager->setGeometry(0, height() - row, width(), row);
        pager->setPage(text->page(), text->pages());
    }

    ui::ModalOverlay *dialog;
    ui::ActionButton *tabs[2];
    ui::PagedText *copies[2];
    ui::PagerBar *pager;
    int current;
};

KosyncPage::ReviewDialog KosyncPage::reviewDialog(QWidget *parent, const crosspoint::Review &review)
{
    const bool bookmark = review.key.startsWith("b");
    const auto context = ui::elideInterfaceText(review.excerpt.simplified(),
                                                ui::interfaceFont(metrics::notice::descriptionText),
                                                qMin(parent->width() - ui::px(100), ui::px(630)));
    auto *dialog = new ui::ModalOverlay(parent);
    dialog->setObjectName("crosspointReview");
    dialog->setDimmed(true);
    dialog->setStandardModal(true);
    auto *card = dialog->card();
    const auto heading = ui::modalContent(
            card,
            { context,
              strings::get(bookmark ? "crosspoint.choose_name" : "crosspoint.choose_note"),
              {} });
    heading.title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    if (heading.description)
        heading.description->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    namespace chrome = metrics::chrome;

    struct Version
    {
        ui::Panel *panel;
        ui::PagedText *text;
        QPushButton *keep;
        QVBoxLayout *rows;
        int overhead;
    };

    const auto section = [card](const QString &source, const QString &value, bool mine) {
        auto *panel = new ui::Panel(card);
        panel->setDividers(Qt::TopEdge);
        auto *line = new QHBoxLayout(panel);
        line->setContentsMargins(chrome::inset, ui::px(20), chrome::inset, ui::px(20));
        line->setSpacing(chrome::selectorGap);
        auto *rows = new QVBoxLayout;
        rows->setSpacing(ui::px(6));
        line->addLayout(rows, 1);
        auto *label = new QLabel(source, panel);
        ui::setTreeLook(label, ui::looks::font(chrome::descriptionText, true));
        rows->addWidget(label);
        auto *text = new ui::PagedText(panel);
        text->setMargins({});
        text->setTextFont(ui::interfaceFont(chrome::labelText));
        text->setPlainText(value.isEmpty() ? strings::get("crosspoint.empty")
                                           : strings::get("crosspoint.quoted").arg(value));
        rows->addWidget(text, 1);
        auto *keep = new ui::ActionButton(strings::get("crosspoint.keep"), panel);
        keep->setObjectName(mine ? "crosspointKeepLocal" : "crosspointKeepServer");
        keep->setAccessibleName(
                strings::get(mine ? "crosspoint.keep_local" : "crosspoint.keep_server"));
        ui::setLook(keep, ui::looks::outlined().size(chrome::labelText));
        line->addWidget(keep, 0, Qt::AlignVCenter);
        card->rows()->addWidget(panel);
        panel->hide();
        return Version{ panel, text, keep, rows, label->sizeHint().height() + rows->spacing() };
    };
    const auto local = section(strings::get("crosspoint.local"), review.local, true);
    const auto remote = section(strings::get("crosspoint.server"), review.remote, false);
    auto *later = ui::makeModalButton(card, { strings::get("crosspoint.later"), "crosspointLater" },
                                      false);
    card->rows()->addWidget(later);
    connect(later, &QPushButton::clicked, dialog, [dialog] {
        if (dialog->dismissed)
            dialog->dismissed();
    });
    dialog->setGeometry(parent->rect());
    const int clearance = 2 * metrics::notice::sideClearance;
    card->fitToWidth(qMin<int>(metrics::notice::cardWidth, parent->width() - clearance));
    const int available = parent->height() - clearance - card->height();
    const int width = card->rect().marginsRemoved(card->rows()->contentsMargins()).width();
    const auto fit = [width](const Version &version, int height) {
        auto *line = version.panel->layout();
        const auto margins = line->contentsMargins();
        const int padding = margins.top() + margins.bottom();
        const auto button = version.keep->sizeHint();
        const int textWidth =
                width - margins.left() - margins.right() - line->spacing() - button.width();
        version.text->fitToContent(
                { 0, 0, textWidth, qMax(1, height - padding - version.overhead) });
        return padding + qMax(button.height(), version.overhead + version.text->height());
    };
    const int mine = fit(local, available);
    const int theirs = fit(remote, available);
    const bool overflow = mine + theirs > available;
    int rowBudget = available / 2;
    if (overflow) {
        auto *compare = ui::makeModalButton(
                card, { strings::get("crosspoint.compare"), "crosspointCompare" }, true);
        card->rows()->removeWidget(later);
        card->adaptiveActions({ later, compare });
        // Narrow screens may stack the actions. Measure before allocating the previews.
        card->fitToWidth(card->width());
        rowBudget = (parent->height() - clearance - card->height()) / 2;
        auto *reader = new ReviewReader(dialog, review, mine <= rowBudget);
        auto *fill = new QVBoxLayout(dialog);
        fill->setContentsMargins(0, 0, 0, 0);
        fill->addWidget(reader);
        connect(compare, &QPushButton::clicked, reader, &ReviewReader::open);
    }
    const auto present = [&](const Version &version, int natural, const QString &value) {
        if (overflow && natural > rowBudget) {
            version.text->hide();
            auto *preview = new ui::PrivateTextLabel(value.simplified(), version.panel);
            preview->setTextFormat(Qt::PlainText);
            preview->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            preview->setWordWrap(true);
            preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            preview->setFont(version.text->textFont());
            const int inset = ui::px(12);
            version.panel->layout()->setContentsMargins(chrome::inset, inset, chrome::inset, inset);
            const int padding = 2 * inset;
            const int line = ui::interfaceLineHeight(preview->font());
            const int lines = qBound(1, (rowBudget - padding - version.overhead) / line, 4);
            preview->setMaximumLines(lines);
            version.rows->addWidget(preview, 1);
            natural = padding
                    + qMax(version.keep->sizeHint().height(), version.overhead + lines * line);
        }
        version.panel->setFixedHeight(natural);
        version.panel->show();
    };
    present(local, mine, review.local);
    present(remote, theirs, review.remote);
    dialog->fitCard();
    return { dialog, local.keep, remote.keep };
}

ui::ChoiceModal *KosyncPage::annotationDialog(QWidget *parent)
{
    const auto message = strings::get("crosspoint.confirm");
    auto *dialog =
            new ui::ChoiceModal(parent, { message, strings::get("crosspoint.title"), {} },
                                { strings::get("common.cancel"), "kosyncAnnotationsCancel" },
                                { strings::get("crosspoint.enable"), "kosyncAnnotationsConfirm" });
    dialog->setObjectName("kosyncAnnotationsDialog");
    return dialog;
}

bool KosyncPage::confirmAnnotations(std::function<void()> accept)
{
    if (logoutDialog_ || editorDialog)
        return false;
    auto *dialog = annotationDialog(overlayParent_);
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
            if ((syncReady() || reviewingSetup()) && serverTypeChanged)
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

void KosyncPage::showEvent(QShowEvent *event)
{
    // A cached page can reopen on a different day.
    setLastSync(lastTime_);
    QWidget::showEvent(event);
}

void KosyncPage::hideEvent(QHideEvent *event)
{
    dismissEditor();
    clearPassword();
    view_ = setupPending_ ? View::Later : View::Main;
    present();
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
    if (object == identityCaption_ && event->type() == QEvent::Resize)
        updateIdentityCaption();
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
