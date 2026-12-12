#include "library_panels.h"
#include "library/library_index.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/options.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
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

ui::Button *libraryActionButton(QWidget *parent, const QString &text, const char *name,
                                bool primary)
{
    auto *button = new ui::Button(text, parent);
    button->setObjectName(name);
    button->setProperty("reader_primary_action", primary);
    ui::setLook(button,
                (primary ? ui::looks::primary() : ui::looks::outlined()).size(chrome::labelText));
    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    button->setFocusPolicy(Qt::StrongFocus);
    return button;
}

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
    arrange(isShortHeight(parentWidget()->height(), ui::density()), current.view == View::Grid);
    setGeometry(0, top, parentWidget()->width(), sizeHint().height());
    show();
    raise();
}

void SortSheet::updateCaption(ui::CaptionDropdown &button, const Settings &settings, bool scanning,
                              int found)
{
    const bool home = settings.view == View::Home;
    button.busy = scanning;
    // Home has its own order, so its caption names the view instead of a sort.
    button.plain = home;
    button.setText(scanning       ? strings::get("library.scanning").arg(found)
                           : home ? strings::get("library.now_reading")
                                  : strings::get(sortChoices[int(settings.sort)].label));
    button.setEnabled(!scanning && !home);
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

FolderPage::FolderPage(const Index &index, QWidget *parent) : ui::Panel(parent), index(index)
{
    setObjectName("libraryFolders");
    back = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
    back->setObjectName("libraryFoldersBack");
    back->setRule(Qt::RightEdge);
    back->setAccessibleName(strings::get("library.back"));
    title = new kobalt::ui::InterfaceLabel(strings::get("library.folders"), this);
    title->setTextFormat(Qt::PlainText);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
    heading = new ui::ListHeader(this);
    heading->setTrailingInset(chrome::cellWidth);
    viewport = new QWidget(this);
    content = new QWidget(viewport);
    pager = new ui::PagerBar(this, "libraryFolders");
    pager->onTurn(this, [this](int direction) {
        page = pager->turnTarget(direction);
        arrange();
    });
    check = new ui::DescribedOption(strings::get("library.check_at_start"),
                                    strings::get("library.check_at_start_description"), content);
    check->setObjectName("libraryCheckAtStart");
    auto look = check->presentation();
    look.indicator = ui::DescribedOption::Indicator::Square;
    look.dividers = Qt::BottomEdge;
    look.horizontalInset = chrome::inset;
    look.labelPixels = chrome::labelText;
    look.descriptionPixels = chrome::descriptionText;
    look.indicatorSize = { chrome::checkSize, chrome::checkSize };
    look.minimumRowHeight = chrome::optionHeight;
    check->setPresentation(look);
    add = libraryActionButton(content, strings::get("library.add_folder"), "libraryFoldersAdd",
                              true);
    rescan = libraryActionButton(content, strings::get("library.rescan"), "libraryFoldersRescan",
                                 false);
    description =
            new kobalt::ui::InterfaceLabel(strings::get("library.folders_description"), content);
    description->setWordWrap(true);
    description->setTextFormat(Qt::PlainText);
    ui::setTreeLook(description,
                    ui::looks::font(chrome::descriptionText).captionInk().transparent());
    hide();

    connect(back, &QPushButton::clicked, this, &QWidget::hide);
    connect(add, &QPushButton::clicked, parent, [this] {
        if (addRequested)
            addRequested();
    });
    connect(rescan, &QPushButton::clicked, parent, [this] {
        if (rescanRequested)
            rescanRequested();
    });
    connect(check, &QCheckBox::toggled, parent, [this](bool checked) {
        if (checked == this->index.settings.checkAtStart)
            return;
        auto settings = this->index.settings;
        settings.checkAtStart = checked;
        if (settingsRequested)
            settingsRequested(settings);
    });
}

void FolderPage::refresh()
{
    heading->setCaptions(strings::get("library.folders_summary").arg(index.folders.size()),
                         strings::get("library.books_heading"));
    while (rows.size() < index.folders.size()) {
        auto *row = new ui::ListRow(content);
        auto *remove = row->addAction({}, strings::get("library.remove_folder"));
        const int position = rows.size();
        connect(remove, &QPushButton::clicked, this, [this, position] {
            if (position < index.folders.size() && removeRequested)
                removeRequested(index.folders[position].key);
        });
        row->setEnabled(true);
        row->setObjectName(QString("libraryFolder%1").arg(position));
        remove->setObjectName(QString("libraryFolderRemove%1").arg(position));
        rows.append(row);
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (i >= index.folders.size()) {
            rows[i]->hide();
            continue;
        }
        rows[i]->setTitle(index.folders[i].label);
        rows[i]->setDetail(index.folders[i].key.startsWith('/') ? index.folders[i].key : QString());
        rows[i]->setAccessory(
                ui::ListRow::Caption{ QString::number(index.folderBooks(index.folders[i].key)) });
    }
    check->setChecked(index.settings.checkAtStart);
    arrange();
}

void FolderPage::resizeEvent(QResizeEvent *)
{
    arrange();
}

void FolderPage::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(0, chrome::actionHeight - chrome::heavyRule, width(), chrome::heavyRule,
                     palette().color(QPalette::WindowText));
}

void FolderPage::arrange()
{
    const int bar = chrome::actionHeight - chrome::heavyRule;
    back->setGeometry(0, 0, chrome::cellWidth, bar);
    title->setGeometry(chrome::cellWidth + chrome::inset, 0,
                       qMax(1, width() - chrome::cellWidth - 2 * chrome::inset), bar);
    heading->setGeometry(0, chrome::actionHeight, width(), ui::metrics::list::headerHeight);
    const int top = chrome::actionHeight + ui::metrics::list::headerHeight;
    int y = 0;
    QVector<QPair<int, int>> items;
    for (int i = 0; i < rows.size() && i < index.folders.size(); ++i) {
        rows[i]->setGeometry(0, y, width(), ui::metrics::list::twoLines);
        rows[i]->show();
        items.append({ y, y + int(ui::metrics::list::twoLines) });
        y += ui::metrics::list::twoLines;
    }
    const int checkHeight = check->heightForWidth(width());
    check->setGeometry(0, y, width(), checkHeight);
    items.append({ y, y + checkHeight });
    y += checkHeight + ui::metrics::spacing::gutter;
    const int buttons = width() - 2 * chrome::inset, buttonHeight = add->sizeHint().height();
    add->setGeometry(chrome::inset, y, buttons, buttonHeight);
    items.append({ y, y + buttonHeight });
    y += buttonHeight + ui::metrics::spacing::row;
    rescan->setGeometry(chrome::inset, y, buttons, buttonHeight);
    items.append({ y, y + buttonHeight });
    y += buttonHeight + ui::metrics::spacing::gutter;
    const int descriptionHeight = description->heightForWidth(buttons);
    description->setGeometry(chrome::inset, y, buttons, descriptionHeight);
    items.append({ y, y + descriptionHeight });
    const int bodyHeight = y + descriptionHeight;
    const bool overflow = bodyHeight > height() - top;
    const int available = qMax(1, height() - top - (overflow ? int(chrome::actionHeight) : 0));
    QVector<int> starts{ 0 };
    int start = 0;
    for (const auto &item : items) {
        if (item.second - start > available && item.first > start) {
            starts.append(item.first);
            start = item.first;
        }
        while (item.second - start > available) {
            start += available;
            starts.append(start);
        }
    }
    page = qBound(0, page, int(starts.size()) - 1);
    const int end = page + 1 < starts.size() ? starts[page + 1] : bodyHeight;
    const int used = qMin(available, qMax(0, end - starts[page]));
    viewport->setGeometry(0, top, width(), used);
    content->setGeometry(0, -starts[page], width(), bodyHeight);
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setPage(page, starts.size(), {}, true);
    pager->setBlankArea({ chrome::inset, top + used, qMax(1, width() - 2 * int(chrome::inset)),
                          available - used });
}
} // namespace kobalt::library
