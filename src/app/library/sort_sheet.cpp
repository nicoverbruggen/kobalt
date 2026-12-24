#include "ui/controls/panel.h"
#include "sort_sheet.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "library/library_index.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QPainter>
#include <QVBoxLayout>

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;

namespace {
// In Sort order. The toolbar and the sheet use the same labels.
struct SortChoice
{
    const char *name;
    const char *label;
};

constexpr SortChoice sortChoices[] = { { "librarySortOpened", "library.sort_opened" },
                                       { "librarySortAdded", "library.sort_added" },
                                       { "librarySortTitle", "library.sort_title" },
                                       { "librarySortAuthor", "library.sort_author" },
                                       { "librarySortSeries", "library.sort_series" } };
} // namespace

SortSheet::SortSheet(const Settings &settings, QWidget *parent)
    : ui::Panel(parent), current(settings)
{
    setObjectName("librarySortSheet");
    auto *rows = new QHBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, chrome::heavyRule);
    rows->setSpacing(0);
    for (int index = 0; index < 3; ++index) {
        columns[index] = new ui::Panel(this, index ? ui::Edges(Qt::LeftEdge) : ui::Edges());
        columnRows[index] = new QVBoxLayout(columns[index]);
        columnRows[index]->setContentsMargins(index ? int(ui::metrics::control::border) : 0, 0, 0,
                                              0);
        columnRows[index]->setSpacing(0);
        rows->addWidget(columns[index], 1);
    }
    auto *sortHeading = new ui::ListHeader(this);
    sortHeading->setShaded(true);
    sortHeading->setCaptions(strings::get("library.sort_heading"));
    sorts = new ui::RadioList(this);
    sorts->setObjectName("librarySortChoices");
    for (const auto &option : sortChoices)
        sorts->add(option.name, strings::get(option.label));
    auto *showHeading = new ui::ListHeader(this);
    showHeading->setShaded(true);
    showHeading->setCaptions(strings::get("library.show_heading"));
    filters = new ui::RadioList(this);
    filters->setObjectName("libraryFilterChoices");
    filters->add("libraryShowAll", strings::get("library.show_all"));
    filters->add("libraryHideFinished", strings::get("library.hide_finished"));
    coverHeading = new ui::ListHeader(this);
    coverHeading->setShaded(true);
    coverHeading->setCaptions(strings::get("library.cover_heading"));
    covers = new ui::RadioList(this);
    covers->setObjectName("libraryCoverChoices");
    covers->add("libraryCoverSmall", strings::get("library.cover_small"));
    covers->add("libraryCoverMedium", strings::get("library.cover_medium"));
    covers->add("libraryCoverLarge", strings::get("library.cover_large"));
    groups = { sortHeading, sorts, showHeading, filters, coverHeading, covers };
    arrange(false, true);

    sorts->chosen = [this](int choice) {
        auto next = current;
        next.sort = Sort(choice);
        if (chosen)
            chosen(next);
    };
    filters->chosen = [this](int choice) {
        auto next = current;
        next.hideFinished = choice == 1;
        if (chosen)
            chosen(next);
    };
    covers->chosen = [this](int choice) {
        auto next = current;
        next.coverSize = CoverSize(choice);
        if (chosen)
            chosen(next);
    };
}

void SortSheet::open()
{
    sorts->setCurrent(int(current.sort));
    filters->setCurrent(current.hideFinished ? 1 : 0);
    covers->setCurrent(int(current.coverSize));
    const int top = chrome::actionHeight + chrome::toolStripHeight;
    const bool grid = current.view == View::Grid;
    const bool sideBySide = isShortHeight(parentWidget()->height(), ui::density());
    arrange(sideBySide, grid);
    // The cover sizes make the list longer than some landscape screens.
    if (!sideBySide && top + sizeHint().height() > parentWidget()->height())
        arrange(true, grid);
    setGeometry(0, top, parentWidget()->width(), sizeHint().height());
    show();
    raise();
}

void SortSheet::updateCaption(ui::CaptionDropdown &button, const Settings &settings, bool scanning,
                              int found)
{
    const bool home = settings.view == View::Home;
    using Mode = ui::CaptionDropdown::Mode;
    // Home has its own order, so its caption names the view instead of a sort.
    button.setCaption(scanning       ? Mode::Scanning
                              : home ? Mode::Plain
                                     : Mode::Choices,
                      scanning       ? strings::get("library.scanning").arg(found)
                              : home ? strings::get("library.now_reading")
                                     : strings::get(sortChoices[int(settings.sort)].label));
}

void SortSheet::arrange(bool sideBySide, bool grid)
{
    coverHeading->setVisible(grid);
    covers->setVisible(grid);
    for (int index = 0; index < groups.size(); ++index) {
        const int column = sideBySide ? index / 2 : 0;
        for (auto *layout : columnRows)
            layout->removeWidget(groups[index]);
        columnRows[column]->addWidget(groups[index]);
    }
    // A shorter column keeps its rows at the top.
    for (auto *layout : columnRows) {
        for (int index = layout->count() - 1; index >= 0; --index)
            if (layout->itemAt(index)->spacerItem())
                delete layout->takeAt(index);
        layout->addStretch(1);
    }
    columns[1]->setVisible(sideBySide);
    columns[2]->setVisible(sideBySide && grid);
}

void SortSheet::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(0, height() - chrome::heavyRule, width(), chrome::heavyRule,
                     palette().color(QPalette::WindowText));
}
} // namespace kobalt::library
