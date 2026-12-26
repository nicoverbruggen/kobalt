#pragma once
#include "app/reader/settings/pages/controls_page.h"

namespace kobalt {
struct ReaderHardware;
}

namespace kobalt::ui {
class ModalOverlay;
}

namespace kobalt::reader {
pageButtons::Buttons heldButtonControls(const ReaderHardware &hardware);

using ControlChosen = std::function<void(const QString &, const QJsonValue &)>;

// The direction checkbox leaves the navigation sheet open. The other choices finish the edit.
ui::ModalOverlay *controlChoice(QWidget *parent, ControlsPage::Row row,
                                const QJsonObject &preferences,
                                const QJsonObject &featurePreferences, bool buttons,
                                ControlChosen chosen);
} // namespace kobalt::reader
