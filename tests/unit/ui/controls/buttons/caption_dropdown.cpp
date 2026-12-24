#include "ui/controls/buttons/caption_dropdown.h"
#include "app/library/sort_sheet.h"
#include "library/library_index.h"
#include "support/strings.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "check.h"

// The sort sheet of the cover grid fits a 6-inch screen in both orientations.
static void checkSortSheetFits()
{
    using namespace kobalt;
    library::Settings settings;
    settings.view = library::View::Grid;
    const int density = ui::density();
    ui::setDensity(300);
    for (const auto size : { QSize(1072, 1448), QSize(1448, 1072) }) {
        QWidget host;
        ui::styleRoot(&host);
        host.resize(size);
        library::SortSheet sheet(settings, &host);
        host.show();
        sheet.open();
        require(host.rect().contains(sheet.geometry()), "The sort sheet runs off the screen");
    }
    ui::setDensity(density);
}

void checkCaptionDropdown()
{
    checkSortSheetFits();
    using namespace kobalt;
    ui::CaptionDropdown caption(nullptr);
    library::Settings settings;
    settings.view = library::View::Home;
    library::SortSheet::updateCaption(caption, settings, true, 17);
    require(!caption.isEnabled() && caption.text() == strings::get("library.scanning").arg(17),
            "Scanning must take priority over Home");
    caption.resize(1, 100);
    require(!caption.reserveProgress(30), "Scan progress overlapped narrow text");
    caption.resize(3000, 100);
    require(caption.reserveProgress(30), "Scan progress missing beside a short caption");
    library::SortSheet::updateCaption(caption, settings, false, 17);
    require(!caption.isEnabled() && caption.text() == strings::get("library.now_reading"),
            "Home retained the scan caption");
    require(!caption.reserveProgress(30), "Plain heading reserved scan progress");
    settings.view = library::View::List;
    library::SortSheet::updateCaption(caption, settings, false, 17);
    require(caption.isEnabled(), "Sort choices remained disabled after scanning");
}
