#pragma once
#include "settings/page_navigation.h"
#include "ui/dialogs/modal_overlay.h"
#include <functional>

namespace kobalt::reader {
class TapZonesDialog final : public ui::ModalOverlay
{
public:
    TapZonesDialog(QWidget *parent, tapZones::Layout selected,
                   pageNavigation::MenuGesture settingsMenuGesture, bool rtl,
                   std::function<void(tapZones::Layout)> chosen);
};
} // namespace kobalt::reader
