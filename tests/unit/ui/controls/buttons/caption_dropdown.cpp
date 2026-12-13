#include "ui/controls/buttons/caption_dropdown.h"
#include "app/library/sort_sheet.h"
#include "library/library_index.h"
#include "support/strings.h"
#include "check.h"

void checkCaptionDropdown()
{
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
