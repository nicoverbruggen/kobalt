#include "about_page.h"
#include <QJsonObject>
#include "app/reader/settings/settings_panel.h"
#include "ui/controls/icons.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/controls/buttons.h"
#include "ui/controls/panels.h"
#include "ui/controls/options.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/styles.h"
#include "support/strings.h"
#include "build_info.h"
#include <QGridLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QVBoxLayout>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;
namespace styles = ui::styles;
using ui::readerStyle;

namespace {
class AuthorCredit final : public QWidget
{
public:
    explicit AuthorCredit(QWidget *parent) : QWidget(parent)
    {
        setAccessibleName(before + " " + strings::get("bookmarks.icon_heart") + " " + after);
    }

    QSize sizeHint() const override
    {
        return { ui::interfaceTextWidth(line, font()) + ui::px(2),
                 ui::interfaceLineHeight(font()) };
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = ui::labelInk(this);
        painter.setPen(ink);
        // Draw both halves in a single run. Centering them independently lifts the
        // author's name because its descenders extend below the baseline.
        ui::drawOpticalText(painter, rect(), line, true, { 0, QStringLiteral("off") });
        const auto bounds = ui::interfaceInkBounds(line, font());
        const auto cap = ui::interfaceInkBounds(QStringLiteral("H"), font());
        const int left = (width() - bounds.width()) / 2 - bounds.left();
        const int x = left + ui::interfaceTextWidth(before, font())
                + ui::interfaceTextWidth(space, font()) / 2;
        const int y = height() / 2 - bounds.center().y() + cap.center().y();
        const int side = cap.height() + ui::px(2);
        // The credit uses the solid silhouette of the Phosphor heart.
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(x, y);
        painter.scale(side / 224.0, side / 224.0);
        QPainterPath heart;
        heart.moveTo(0, -72);
        heart.cubicTo(-35, -119, -112, -96, -112, -34);
        heart.cubicTo(-112, 36, -8, 93, -4, 95);
        heart.quadTo(0, 97, 4, 95);
        heart.cubicTo(8, 93, 112, 36, 112, -34);
        heart.cubicTo(112, -96, 35, -119, 0, -72);
        heart.closeSubpath();
        painter.fillPath(heart, ink);
    }

private:
    const QString before = strings::get("about.made_with");
    const QString after = strings::get("about.by_author");
    const QString space = QStringLiteral(" \u2003 ");
    const QString line = before + space + after;
};

QString buildPlatform()
{
#if defined(KOBALT_CONFIG_DIR)
    // Kobo and Tolino both run Kobalt inside Nickel.
    return QStringLiteral("Nickel");
#elif defined(KOBALT_KINDLE)
    return QStringLiteral("Kindle");
#elif defined(KOBALT_POCKETBOOK)
    return QStringLiteral("PocketBook");
#elif defined(Q_OS_ANDROID)
    return QStringLiteral("Android");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macOS");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("Linux");
#else
    return QStringLiteral("desktop");
#endif
}
} // namespace

QString AboutPage::versionText(Qt::TextFormat format)
{
    const QString release = QStringLiteral(KOBALT_VERSION);
    const int separator = release.indexOf('-');
    const auto number = release.left(separator);
    const auto display = format == Qt::RichText ? QStringLiteral("<b>%1</b>").arg(number) : number;
    if (separator < 0)
        return display;
    auto stage = release.mid(separator + 1);
    stage.replace('.', ' ').replace('-', ' ');
    return strings::get("about.version_stage").arg(display, stage);
}

AboutPage::AboutPage(QWidget *parent, std::function<void()> manageUpdates) : QWidget(parent)
{
    setObjectName("about");
    auto *aboutLayout = new QGridLayout(this);
    aboutLayout->setContentsMargins(metrics::about::margins);
    auto *aboutContent = new QWidget(this);
    aboutContent->setObjectName("aboutContent");
    aboutLayout->addWidget(aboutContent, 0, 0, Qt::AlignCenter);
    auto *aboutRows = new QVBoxLayout(aboutContent);
    aboutRows->setContentsMargins(0, 0, 0, 0);
    aboutRows->setSpacing(metrics::about::gap);
    auto *logo = new kobalt::ui::BrandIcon(this);
    logo->setObjectName("aboutLogo");
    logo->setFixedSize(metrics::about::logoSize, metrics::about::logoSize);
    aboutRows->addWidget(logo, 0, Qt::AlignHCenter);
    auto *wordmark = new ui::InterfaceLabel(strings::get("app.wordmark"), this);
    wordmark->setObjectName("aboutWordmark");
    wordmark->setAlignment(Qt::AlignCenter);
    readerStyle(wordmark, styles::brand(metrics::about::wordmarkText));
    aboutRows->addWidget(wordmark);
    // A short rule above and below sets the build apart from the name and the actions.
    const auto buildRule = [&](const char *name) {
        auto *rule = new QFrame(this);
        rule->setObjectName(name);
        rule->setFixedSize(metrics::about::ruleWidth, metrics::control::border);
        readerStyle(rule, "border:none;background:palette(light);");
        aboutRows->addWidget(rule, 0, Qt::AlignHCenter);
        return rule;
    };
    // The rules keep more room on their outer side than next to the build lines.
    aboutRows->addSpacing(metrics::about::sectionGap);
    buildStart = buildRule("aboutBuildTop");
    auto *build = new QVBoxLayout;
    build->setSpacing(metrics::about::buildGap);
    aboutRows->addLayout(build);
    auto *version = new ui::InterfaceLabel(versionText(Qt::RichText), this);
    version->setTextFormat(Qt::RichText);
    version->setObjectName("aboutVersion");
    version->setAlignment(Qt::AlignCenter);
    build->addWidget(version, 0, Qt::AlignHCenter);
    auto *platform = new ui::InterfaceLabel(
            strings::get("about.platform").arg(QT_VERSION >> 16).arg(buildPlatform()), this);
    platform->setObjectName("aboutPlatform");
    platform->setAlignment(Qt::AlignCenter);
    readerStyle(platform, styles::font(metrics::chrome::captionText));
    build->addWidget(platform);
    const QString revision =
            QString::fromLatin1(kobaltCommit) + (KOBALT_COMMIT_MODIFIED ? "*" : "");
    auto *commit = new ui::InterfaceLabel(revision, this);
    commit->setObjectName("aboutCommit");
    commit->setAlignment(Qt::AlignCenter);
    build->addWidget(commit);
    commit->setVisible(kobaltCommit[0] != '\0');
    if (kobaltBuildNumber[0]) {
        auto *number = new ui::InterfaceLabel(
                strings::get("about.build_number").arg(QString::fromLatin1(kobaltBuildNumber)),
                this);
        number->setObjectName("aboutBuildNumber");
        number->setAlignment(Qt::AlignCenter);
        number->setFont(ui::chromeFont(metrics::about::buildNumberText));
        readerStyle(number,
                    QStringLiteral("font-family:'@ui-caption-family@';")
                            + styles::font(metrics::about::buildNumberText));
        build->addWidget(number);
    }
    buildRule("aboutBuildBottom");
    aboutRows->addSpacing(metrics::about::sectionGap);
    auto *aboutActions = kobalt::ui::horizontalRow();
    aboutRows->addLayout(aboutActions);
    aboutActions->addStretch(1);
    acknowledgmentsButton = new ui::Button(strings::get("acknowledgments.acknowledgments"), this);
    acknowledgmentsButton->setObjectName("openAcknowledgments");
    acknowledgmentsButton->setFocusPolicy(Qt::NoFocus);
    aboutActions->addWidget(acknowledgmentsButton);
    if (manageUpdates) {
        auto *manage = new ui::Button(strings::get("about.manage_updates_button"), this);
        manage->setObjectName("manageUpdates");
        readerStyle(manage,
                    styles::outlined() + "QPushButton{" + styles::font(chrome::labelText) + "}");
        aboutRows->addWidget(manage, 0, Qt::AlignHCenter);
        connect(manage, &QPushButton::clicked, this, std::move(manageUpdates));
    }
    aboutActions->addStretch(1);
    // The credit line already has space above its ink. Match the gap above the button.
    aboutRows->addSpacing(ui::px(12));
    auto *credit = new AuthorCredit(this);
    credit->setObjectName("aboutAuthorCredit");
    readerStyle(credit, styles::font(metrics::about::commitText));
    aboutRows->addWidget(credit, 0, Qt::AlignHCenter);
    ui::readerStyle(version, styles::font(chrome::labelText));
    commit->setFont(ui::chromeFont(metrics::about::commitText));
    ui::readerStyle(commit,
                    QStringLiteral("font-family:'@ui-caption-family@';")
                            + styles::font(metrics::about::commitText));
    ui::readerStyle(acknowledgmentsButton,
                    styles::outlined() + "QPushButton{" + styles::font(chrome::labelText) + "}");
}

UpdateChannel updateChannelFromPreferences(const QJsonObject &preferences)
{
    const auto value = preferences.value("update_channel").toString();
    if (value == "nightly")
        return UpdateChannel::Nightly;
    if (value == "stable" && UpdateSettingsModal::stableChannelAvailable())
        return UpdateChannel::Stable;
    return UpdateChannel::Beta;
}

UpdateChannelPreference updatePreferencesFor(std::function<QJsonObject()> read,
                                             std::function<void(QString, QJsonValue)> write)
{
    return { [read] { return updateChannelFromPreferences(read()); },
             [write](UpdateChannel channel) {
                 write(QStringLiteral("update_channel"),
                       channel == UpdateChannel::Nightly          ? QStringLiteral("nightly")
                               : channel == UpdateChannel::Stable ? QStringLiteral("stable")
                                                                  : QStringLiteral("beta"));
             },
             [read] { return read().value("automatic_update_checks").toBool(); },
             [write](bool enabled) { write(QStringLiteral("automatic_update_checks"), enabled); } };
}

bool UpdateSettingsModal::stableChannelAvailable()
{
    const auto version = QStringLiteral(KOBALT_VERSION).mid(1);
    const auto numbers = version.section('-', 0, 0).split('.');
    return numbers.value(0).toInt() > 1
            || (numbers.value(0).toInt() == 1
                && (numbers.value(1).toInt() > 0 || numbers.value(2).toInt() > 0
                    || !version.contains('-')));
}

ui::ChoiceModal *makeUpdateOffer(QWidget *parent, const QString &version)
{
    return new ui::ChoiceModal(parent, { version, strings::get("about.available_title"), {} },
                               { strings::get("about.update_not_now"), "updateNotNow" },
                               { strings::get("about.update_now"), "updateNow" });
}

void UpdateSettingsModal::showResult(ui::ModalOverlay *modal, QPushButton *focus)
{
    card()->hide();
    modal->setPalette(card()->palette());
    modal->setDimmed(false);
    modal->dismissed = [this, modal] {
        modal->hide();
        modal->deleteLater();
        card()->show();
        setFocus();
    };
    modal->show();
    modal->fitCard();
    focus->setFocus();
}

UpdateSettingsModal::UpdateSettingsModal(QWidget *parent, CheckForUpdate check,
                                         UpdateChannelPreference preference)
    : ui::ModalOverlay(parent)
{
    setObjectName("updateSettings");
    setDimmed(true);
    setGeometry(parent->rect());
    auto *panel = card();
    panel->heading(strings::get("about.manage_updates"));
    const auto addPickerRow = [this, panel](ui::ChoiceSheet picker, const char *name,
                                            const QString &title, ui::ControlIcon icon) {
        picker.overlay->setDimmed(false);
        auto *row = reader::listAction(panel, panel->rows(), name, title, [this, picker] {
            card()->hide();
            ui::presentChoiceSheet(picker.overlay, picker.list);
            picker.overlay->setFocus();
        });
        row->setIconVisible(true);
        ui::buttonIcon(row, icon);
        picker.overlay->dismissed = [this, picker] {
            picker.overlay->hide();
            card()->show();
            setFocus();
        };
        return row;
    };
    const auto automaticTitle = strings::get("about.automatic_updates");
    const auto schedule = ui::makeChoiceSheet(this, "automaticUpdateSchedule", automaticTitle);
    auto *automatic =
            addPickerRow(schedule, "automaticUpdateChecks", automaticTitle, ui::ControlIcon::Clock);
    automatic->setRule(ui::Edges(Qt::TopEdge) | Qt::BottomEdge);
    schedule.list->add("automaticUpdatesOff", strings::get("common.off"),
                       strings::get("about.automatic_updates_off_detail"));
    schedule.list->add("automaticUpdatesDaily", strings::get("about.daily"),
                       strings::get("about.automatic_updates_detail"));
    const bool enabled = preference.automatic && preference.automatic();
    schedule.list->setCurrent(enabled ? 1 : 0);
    automatic->setCaption(schedule.list->options().at(enabled ? 1 : 0)->text().toUpper());
    schedule.list->chosen = [schedule, automatic, preference](int index) {
        automatic->setCaption(schedule.list->options().at(index)->text().toUpper());
        schedule.overlay->dismissed();
        if (preference.setAutomatic
            && (!preference.automatic || preference.automatic() != (index == 1)))
            preference.setAutomatic(index == 1);
    };
    const auto channelTitle = strings::get("about.update_channel");
    const auto picker = ui::makeChoiceSheet(this, "updateChannel", channelTitle);
    auto *channelRow =
            addPickerRow(picker, "updateChannels", channelTitle, ui::ControlIcon::Download);
    auto *button = reader::listAction(panel, panel->rows(), "checkForUpdate",
                                      strings::get("about.check_update_now"), [] { });
    button->setIconVisible(true);
    ui::buttonIcon(button, ui::ControlIcon::Refresh);
    button->setChevron(false);
    auto *done = ui::makeModalButton(panel, { strings::get("common.done"), "closeUpdateSettings" },
                                     true);
    panel->adaptiveActions({ done });
    connect(done, &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    selectedChannel = preference.read ? preference.read() : UpdateChannel::Beta;
    const bool stableAvailable = stableChannelAvailable();
    if (!stableAvailable && selectedChannel == UpdateChannel::Stable)
        selectedChannel = UpdateChannel::Beta;
    QVector<UpdateChannel> channels;
    const auto addChannel = [&](UpdateChannel channel, const char *id, const char *key,
                                const char *detail) {
        const auto label = strings::get(key);
        picker.list->add(id, label, strings::get(detail));
        if (channel == selectedChannel) {
            picker.list->setCurrent(channels.size());
            channelRow->setCaption(label.toUpper());
        }
        channels.append(channel);
    };
    if (stableAvailable)
        addChannel(UpdateChannel::Stable, "updateStable", "about.channel_stable",
                   "about.channel_stable_detail");
    addChannel(UpdateChannel::Beta, "updateBeta", "about.channel_beta",
               "about.channel_beta_detail");
    addChannel(UpdateChannel::Nightly, "updateNightly", "about.channel_nightly",
               "about.channel_nightly_detail");
    picker.list->chosen = [this, picker, channels, channelRow, preference](int index) {
        picker.overlay->dismissed();
        const auto channel = channels.at(index);
        if (channel == selectedChannel)
            return;
        selectedChannel = channel;
        channelRow->setCaption(picker.list->options().at(index)->text().toUpper());
        fitCard();
        if (preference.write)
            preference.write(channel);
    };
    connect(button, &QPushButton::clicked, this, [this, check] {
        const auto title = strings::get("about.check_update");
        auto *checking =
                new ui::NoticeModal(this, { strings::get("about.checking_update"), title, {} },
                                    { strings::get("common.cancel"), "cancelUpdateCheck" });
        showResult(checking, checking->primaryButton());
        connect(checking->primaryButton(), &QPushButton::clicked, checking, checking->dismissed);
        check(selectedChannel, UpdateCheckMode::Manual,
              [guard = QPointer<UpdateSettingsModal>(this),
               checking = QPointer<ui::NoticeModal>(checking),
               title](QString label, std::function<void()> install) {
                  if (!guard || !checking || !checking->isVisible())
                      return;
                  checking->hide();
                  checking->deleteLater();
                  if (!install) {
                      auto *notice = new ui::NoticeModal(
                              guard, { label, title, {} },
                              { strings::get("common.ok"), "closeUpdateResult" });
                      guard->showResult(notice, notice->primaryButton());
                      connect(notice->primaryButton(), &QPushButton::clicked, notice,
                              notice->dismissed);
                      return;
                  }
                  auto *offer = makeUpdateOffer(guard, label);
                  guard->showResult(offer, offer->secondaryButton());
                  connect(offer->secondaryButton(), &QPushButton::clicked, offer, offer->dismissed);
                  connect(offer->primaryButton(), &QPushButton::clicked, offer,
                          [guard, offer, install] {
                              offer->dismissed();
                              if (guard && guard->dismissed)
                                  guard->dismissed();
                              install();
                          });
              });
    });
    fitCard();
}

int AboutPage::actionsTop() const
{
    return acknowledgmentsButton->mapTo(this, QPoint()).y();
}

QVector<int> AboutPage::pageStarts(int availableHeight) const
{
    const int buildTop = buildStart->mapTo(this, QPoint()).y() - int(metrics::about::sectionGap);
    const int actionsStart = actionsTop() - int(metrics::about::sectionGap);
    QVector<int> starts{ 0 };
    int start = 0, previous = 0;
    // Keep the build lines together. The button and its credit also stay
    // together when they fit, just as they do in reader Settings.
    for (int end : { buildTop, actionsStart, height() }) {
        if (end - start > availableHeight && previous > start) {
            start = previous;
            starts.append(start);
        }
        while (end - start > availableHeight) {
            start += availableHeight;
            starts.append(start);
        }
        previous = end;
    }
    return starts;
}

} // namespace kobalt
