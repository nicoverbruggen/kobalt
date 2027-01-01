#pragma once

#include "support/strings.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/widget_theme.h"

namespace kobalt::pocketbook {
class Launcher final : public QWidget
{
public:
    Launcher(QWidget *parent, const QWidget *library, std::function<void()> tryLibrary,
             std::function<void()> transferBooks, std::function<void()> integration,
             std::function<void()> exit)
        : QWidget(parent)
    {
        ui::WidgetTheme::setDark(this, ui::darkTheme(library));
        setProperty("kobalt_palette", ui::interfacePalette(library));
        setProperty(ui::softerDividersProperty, ui::softerDividers(library));
        setPalette(library->palette());
        setAutoFillBackground(true);
        using Icon = ui::ControlIcon;
        auto *menu = new ui::ActionMenu(
                this, {},
                { ui::actionItem(strings::get("pocketbook.try_library"), "pocketbookTryLibrary",
                                 Icon::Books, tryLibrary, true),
                  ui::actionItem(strings::get("transfer.title"), "pocketbookTransfer",
                                 Icon::WifiHigh, transferBooks, true),
                  ui::actionItem(strings::get("pocketbook.integration"), "pocketbookIntegration",
                                 Icon::Settings, integration, true),
                  ui::actionItem(strings::get("reader.exit"), "pocketbookExit", Icon::Close,
                                 exit) });
        menu->dismissOnAction = false;
        menu->dismissed = exit;
        menu->setDimmed(true);
        menu->show();
        setFocusProxy(menu);
    }
};
} // namespace kobalt::pocketbook
