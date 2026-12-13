#include "tap_zones_dialog.h"
#include "app/reader/settings/controls/tap_zone_button.h"
#include "app/reader/settings/pages/controls_page.h"
#include "support/strings.h"
#include "ui/style/metrics.h"
#include <QButtonGroup>
#include <QGridLayout>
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
    auto *grid = new QGridLayout;
    grid->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    grid->setSpacing(metrics::control::itemGap);
    card->rows()->addLayout(grid);
    auto *group = new QButtonGroup(card);
    int index = 0;
    for (const auto layout : tapZones::layouts) {
        auto *button = new ui::TapZoneButton(layout, menuTap,
                                             rtl && layout != tapZones::Layout::Reversed, card);
        button->setObjectName("settingsTapZones_" + pageNavigation::tapValue(layout));
        button->setText(controlLabels::tapZone(layout));
        button->setAccessibleName(button->text());
        button->setChecked(layout == selected);
        group->addButton(button);
        grid->addWidget(button, index / 2, index % 2);
        ++index;
        connect(button, &QPushButton::clicked, this, [chosen, layout] { chosen(layout); });
    }
    auto *note = card->message(strings::get("settings.tap_one_handed_hint"),
                               "settingsTapZonesOneHandedHint");
    note->setContentsMargins(chrome::inset, metrics::notice::cardGap, chrome::inset,
                             metrics::notice::cardMargins.bottom());
    card->fitToWidth(
            qMin<int>(metrics::notice::cardWidth, width() - 2 * metrics::notice::sideClearance));
    this->centerCard();
}
} // namespace kobalt::reader
