#include "ui/controls/panel.h"
#include "ui/controls/paging.h"
#include "appearance_sheet.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/buttons/dropdown_button.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "model/appearance.h"
#include "support/reading_density.h"
#include "ui/style/look.h"

#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QRegion>
#include <QScrollBar>

namespace kobalt::reader {
namespace metrics = ui::metrics;

AppearanceSheet::AppearanceSheet(QWidget *parent) : ui::Panel(parent, Qt::BottomEdge)
{
    setObjectName("readingMenuPanel");
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(metrics::panel::margins);
    rows->setSpacing(metrics::panel::gap);
    rows->setSizeConstraint(QLayout::SetNoConstraint);
    // Rows that do not fit are shown a page at a time inside the clip.
    clip = new QWidget(this);
    clip->setObjectName("appearanceClip");
    clip->hide();
    rows->addWidget(clip, 1);
    pages = new QStackedWidget(this);
    pages->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    // QStackedLayout otherwise keeps the largest hidden page's minimum size.
    pages->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    rows->addWidget(pages, 1);
    for (int index = int(AppearancePage::Typography); index <= int(AppearancePage::Layout);
         ++index) {
        auto *page = new QWidget;
        auto *controls = new QVBoxLayout(page);
        controls->setContentsMargins(metrics::panel::rowsMargins);
        pages->addWidget(page);
    }
    pager = new ui::PagerBar(this, "appearance");
    pager->setFixedHeight(metrics::chrome::actionHeight);
    pager->hide();
    rows->addWidget(pager);
    pager->onTurn(this, [this](int direction) { showRows(pager->turnTarget(direction)); });
    message = new ui::InterfaceLabel(this);
    message->setObjectName("previewLabel");
    message->setAlignment(Qt::AlignCenter);
    message->setWordWrap(true);
    rows->addWidget(message);
    message->hide();
}

AppearanceLayout AppearanceSheet::controls() const
{
    const auto rows = [this](int page) {
        return static_cast<QVBoxLayout *>(pages->widget(page)->layout());
    };
    return { pages->widget(int(AppearancePage::Typography)),
             pages->widget(int(AppearancePage::Layout)),
             nullptr,
             rows(int(AppearancePage::Typography)),
             rows(int(AppearancePage::Layout)),
             nullptr };
}

void AppearanceSheet::setTopSection(QWidget *section)
{
    topSection = section;
}

int AppearanceSheet::fitHeight(int width, int availableHeight)
{
    ensurePolished();
    QMargins margins = topSection ? QMargins(metrics::panel::margins) : layout()->contentsMargins();
    const int innerWidth = qMax(1, width - margins.left() - margins.right());
    auto *rows = pages->currentWidget()->layout();
    const int contentHeight = qMax(rows->minimumSize().height(),
                                   rows->hasHeightForWidth() ? rows->totalHeightForWidth(innerWidth)
                                                             : rows->sizeHint().height());
    const int note = message->isHidden()
            ? 0
            : qMax(0, message->heightForWidth(innerWidth)) + layout()->spacing();
    int sectionHeight = 0;
    if (topSection) {
        // Phones in landscape have no room for presets. E-readers keep them
        // in either orientation and page the controls when needed.
        const auto *screen = window();
        bool shown = pages->currentIndex() == int(AppearancePage::Typography)
                && !isShortHeight(screen->height(), ui::density());
        if (shown && screen->height() >= screen->width())
            shown = contentHeight + margins.top() + margins.bottom() + note
                            + int(metrics::list::headerHeight)
                    <= availableHeight;
        if (shown) {
            sectionHeight = topSection->sizeHint().height();
            topSection->setGeometry(0, metrics::chrome::heavyRule, width, sectionHeight);
        }
        topSection->setVisible(shown);
        margins.setTop(margins.top() + sectionHeight);
        layout()->setContentsMargins(margins);
    }
    const int extra = margins.top() + margins.bottom() + note;
    const bool overflow = contentHeight + extra > availableHeight;
    // Keep the ordinary hierarchy when everything fits, so a row that
    // updates its layout hint does not repaint rows on another page.
    if (overflow != (pages->parentWidget() == clip)) {
        QPointer<QWidget> focused = QApplication::focusWidget();
        auto *sheetRows = static_cast<QVBoxLayout *>(layout());
        if (overflow) {
            sheetRows->removeWidget(pages);
            pages->setParent(clip);
            pages->setGeometry(0, 0, innerWidth, contentHeight);
        } else {
            pages->clearMask();
            pages->setParent(this);
            sheetRows->insertWidget(0, pages, 1);
        }
        pages->show();
        clip->setVisible(overflow);
        pager->setVisible(overflow);
        if (focused && !focused->isVisible())
            pages->setFocus(Qt::OtherFocusReason);
    }
    if (pages->currentIndex() != pagedIndex) {
        pagedIndex = pages->currentIndex();
        rowPage = 0;
    }
    rowPages.clear();
    if (overflow) {
        // Lay out at the natural height, then split on complete row
        // boundaries. Squeezing the rows would overlap their controls.
        const int room = qMax(1,
                              availableHeight - extra - int(metrics::chrome::actionHeight)
                                      - layout()->spacing());
        pages->setGeometry(0, 0, innerWidth, contentHeight);
        pages->currentWidget()->setGeometry(0, 0, innerWidth, contentHeight);
        rows->setGeometry(QRect(0, 0, innerWidth, contentHeight));
        int start = 0;
        for (int index = 0; index < rows->count(); ++index) {
            auto *item = rows->itemAt(index);
            if (item->isEmpty() || !item->widget())
                continue;
            const auto bounds = item->geometry();
            if (bounds.bottom() + 1 - start > room && bounds.top() > start) {
                rowPages.append({ start, bounds.top() });
                start = bounds.top();
            }
        }
        rowPages.append({ start, contentHeight });
    }
    const int height = overflow ? qMax(1, availableHeight) : contentHeight + extra;
    resize(width, height);
    if (topSection && sectionHeight)
        topSection->raise();
    layout()->activate();
    if (overflow)
        showRows(rowPage);
    return height;
}

void AppearanceSheet::showRows(int page)
{
    if (rowPages.isEmpty())
        return;
    rowPage = qBound(0, page, int(rowPages.size()) - 1);
    const auto range = rowPages[rowPage];
    // Only this page's rows show and take touches; the next page's first
    // row must not peek out below them.
    pages->move(0, -range.first);
    pages->setMask(QRegion(0, range.first, pages->width(), range.second - range.first));
    pager->setPage(rowPage, rowPages.size());
    pager->setBlankArea({});
}
} // namespace kobalt::reader
