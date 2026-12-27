#include "ui/controls/panel.h"
#include "folder_page.h"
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
#include <QHash>
#include <QPainter>
#include <QVBoxLayout>
#include "library_action_button.h"

namespace kobalt::library {
namespace chrome = ui::metrics::chrome;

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
    description = new ui::InterfaceLabel(content);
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
    QHash<QString, int> counts;
    for (const auto &book : index.books)
        if (!book.hidden)
            ++counts[book.folder];
    for (int i = 0; i < rows.size(); ++i) {
        if (i >= index.folders.size()) {
            rows[i]->hide();
            continue;
        }
        rows[i]->setTitle(index.folders[i].label);
        rows[i]->setDetail(index.folders[i].key.startsWith('/') ? index.folders[i].key : QString());
        rows[i]->setAccessory(
                ui::ListRow::Caption{ QString::number(counts.value(index.folders[i].key)) });
    }
    const bool folders = !index.folders.isEmpty();
    description->setText(strings::get(folders ? "library.folders_description"
                                              : "library.add_folder_description"));
    rescan->setText(strings::get(folders ? "library.rescan" : "library.check_books"));
    rescan->setVisible(folders || counts.contains(QString()));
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
    y += buttonHeight;
    if (!rescan->isHidden()) {
        y += ui::metrics::spacing::row;
        rescan->setGeometry(chrome::inset, y, buttons, buttonHeight);
        items.append({ y, y + buttonHeight });
        y += buttonHeight;
    }
    y += ui::metrics::spacing::gutter;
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
