#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/modal_overlay.h"
#include "update_settings_modal.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/notice_modal.h"
#include <QJsonObject>
#include "ui/controls/icons.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/brand_icon.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "support/strings.h"
#include "build_info.h"
#include <QFrame>
#include <QGridLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QStringList>
#include <QVBoxLayout>
#include <utility>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

static bool defaultsToStable(const QString &version)
{
    return !version.contains('-') || version.contains(QStringLiteral("-RC."));
}

static bool stableChannelAvailable(const QString &version)
{
    const auto numbers = version.mid(1).section('-', 0, 0).split('.');
    return numbers.value(0).toInt() > 1
            || (numbers.value(0).toInt() == 1
                && (numbers.value(1).toInt() > 0 || numbers.value(2).toInt() > 0
                    || defaultsToStable(version)));
}

UpdateChannel updateChannelFromPreferences(const QJsonObject &preferences, const QString &version)
{
    const auto value = preferences.value("update_channel").toString();
    if (value == "nightly")
        return UpdateChannel::Nightly;
    if (value == "beta")
        return UpdateChannel::Beta;
    if (stableChannelAvailable(version) && (value == "stable" || defaultsToStable(version)))
        return UpdateChannel::Stable;
    return UpdateChannel::Beta;
}

UpdateChannel updateChannelFromPreferences(const QJsonObject &preferences)
{
    return updateChannelFromPreferences(preferences, QStringLiteral(KOBALT_VERSION));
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
        auto *row = ui::listAction(panel, panel->rows(), name, title, [this, picker] {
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
    // The full title does not fit a six-inch screen once the interface text grows.
    const auto automaticTitle = strings::get(ui::textScale() > 1 ? "about.automatic_updates_short"
                                                                 : "about.automatic_updates");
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
    if (preference.trial) {
        selectedChannel = UpdateChannel::Trial;
        auto *row = ui::listAction(panel, panel->rows(), "trialChannel", channelTitle, [] { });
        row->setIconVisible(true);
        ui::buttonIcon(row, ui::ControlIcon::Download);
        row->setCaption(strings::get("about.channel_trial").toUpper());
        row->setChevron(false);
        // This is a fixed value. Keep the regular caption contrast on e-ink.
        row->setFocusPolicy(Qt::NoFocus);
        row->setAttribute(Qt::WA_TransparentForMouseEvents);
    } else {
        const auto picker = ui::makeChoiceSheet(this, "updateChannel", channelTitle);
        auto *channelRow =
                addPickerRow(picker, "updateChannels", channelTitle, ui::ControlIcon::Download);
        selectedChannel = preference.read ? preference.read() : updateChannelFromPreferences({});
        const bool stableAvailable = stableChannelAvailable(QStringLiteral(KOBALT_VERSION));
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
            // Tapping the current default makes it an explicit choice across releases.
            selectedChannel = channel;
            channelRow->setCaption(picker.list->options().at(index)->text().toUpper());
            fitCard();
            if (preference.write)
                preference.write(channel);
        };
    }
    auto *button = ui::listAction(panel, panel->rows(), "checkForUpdate",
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
                  if (!install && label.isEmpty()) {
                      checking->dismissed();
                      return; // The host presents its own completion dialog.
                  }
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
} // namespace kobalt
