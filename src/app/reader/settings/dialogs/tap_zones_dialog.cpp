#include "tap_zones_dialog.h"
#include "app/reader/settings/controls/tap_zone_button.h"
#include "app/reader/settings/pages/controls_page.h"
#include "support/strings.h"
#include "ui/style/metrics.h"
#include <QButtonGroup>
#include <QBoxLayout>
#include <QLabel>

namespace kobalt::reader {
namespace metrics = ui::metrics;

namespace {
const char *menuGestureTapZonesHint(pageNavigation::MenuGesture gesture)
{
    switch (gesture) {
    case pageNavigation::MenuGesture::Tap:
        return "settings.tap_zones_hint";
    case pageNavigation::MenuGesture::SwipeUp:
        return "settings.tap_zones_swipe_up_hint";
    case pageNavigation::MenuGesture::SwipeDown:
        return "settings.tap_zones_swipe_down_hint";
    case pageNavigation::MenuGesture::TapOrSwipe:
        return "settings.tap_zones_tap_or_swipe_hint";
    }
    return "settings.tap_zones_hint";
}
} // namespace

TapZonesDialog::TapZonesDialog(QWidget *parent, tapZones::Layout selected,
                               pageNavigation::MenuGesture settingsMenuGesture, bool rtl,
                               std::function<void(tapZones::Layout)> chosen)
    : ui::ModalOverlay(parent)
{
    namespace chrome = metrics::chrome;
    this->setObjectName("settingsTapZonesPopup");
    this->setDimmed(true);
    setGeometry(parent->rect());
    auto *card = this->card();
    const auto menuTap = pageNavigation::menuTap(settingsMenuGesture);
    card->heading(strings::get("settings.tap_zones"),
                  strings::get(menuGestureTapZonesHint(settingsMenuGesture)),
                  "settingsTapZonesTitle", "settingsTapZonesHint");
    auto *pairs = new QVBoxLayout;
    pairs->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    pairs->setSpacing(metrics::control::itemGap);
    card->rows()->addLayout(pairs);
    auto *group = new QButtonGroup(card);
    QHBoxLayout *pair = nullptr;
    for (const auto layout : tapZones::layouts) {
        auto *button = new ui::TapZoneButton(layout, menuTap,
                                             rtl && layout != tapZones::Layout::Reversed, card);
        button->setObjectName("settingsTapZones_" + pageNavigation::tapValue(layout));
        button->setText(controlLabels::tapZone(layout));
        button->setAccessibleName(button->text());
        button->setChecked(layout == selected);
        group->addButton(button);
        if (!pair || pair->count() == 2) {
            pair = new QHBoxLayout;
            pair->setSpacing(metrics::control::itemGap);
            pairs->addLayout(pair, 1);
        }
        pair->addWidget(button, 1);
        connect(button, &QPushButton::clicked, this, [chosen, layout] { chosen(layout); });
    }
    auto *note = card->message(strings::get("settings.tap_one_handed_hint"),
                               "settingsTapZonesOneHandedHint");
    note->setContentsMargins(chrome::inset, metrics::notice::cardGap, chrome::inset,
                             metrics::notice::cardMargins.bottom());
    // A phone in landscape has room for all four diagrams side by side.
    // Measure again on rotation so the hints can wrap at the new width.
    fitChoiceContents = [this, card, pairs](bool) {
        const int clearance = 2 * metrics::notice::sideClearance;
        const int available = qMax(1, width() - clearance);
        pairs->setDirection(QBoxLayout::TopToBottom);
        card->fitToWidth(qMin<int>(metrics::notice::cardWidth, available));
        if (width() > height() && card->height() > height() - clearance) {
            pairs->setDirection(QBoxLayout::LeftToRight);
            card->fitToWidth(available);
        }
        centerCard();
    };
    fitChoiceContents(false);
}
} // namespace kobalt::reader
