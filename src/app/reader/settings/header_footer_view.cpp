#include "header_footer_view.h"
#include "header_footer_style.h"
#include "support/strings.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/paging.h"
#include "ui/style/metrics.h"
#include <QLabel>
#include <QMargins>
#include <QPushButton>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace headerFooterMetrics = metrics::headerFooter;

namespace {
// The visible top inset, including the space above the preset miniatures.
int visibleInset()
{
    return metrics::panel::contentMargins.top() + headerFooterMetrics::miniatureTop;
}
} // namespace

HeaderFooterView::HeaderFooterView(QWidget *parent) : ui::Panel(parent)
{
    setObjectName("headerFooterView");
    heading = new ui::Panel(this, Qt::BottomEdge);
    heading->setEdgeWidth(metrics::chrome::heavyRule);
    title = barTitle(heading, "headerFooterTitle");
    title->setText(strings::get("header_footer.customize_title"));
    title->setWordWrap(true);
    fontButton = new ui::CellButton(ui::ControlIcon::Typography, heading);
    fontButton->setObjectName("stripFontPicker");
    fontButton->setAccessibleName(strings::get("settings.header_footer_font"));
    fontButton->setRule(Qt::LeftEdge);
    close = new ui::CellButton(ui::ControlIcon::Close, heading);
    close->setObjectName("headerFooterClose");
    close->setRule(Qt::LeftEdge);
    close->setAccessibleName(strings::get("header_footer.close"));
    connect(close, &QPushButton::clicked, this, [this] {
        if (closed)
            closed();
    });
    clip = new QWidget(this);
    clip->setObjectName("headerFooterClip");
    content = new QWidget(clip);
    pager = new ui::PagerBar(this, "headerFooter");
    pager->onTurn(this, [this](int direction) { showPage(pager->turnTarget(direction)); });
    contentRows = new QVBoxLayout(content);
    QMargins margins = metrics::panel::contentMargins;
    margins.setBottom(visibleInset());
    contentRows->setContentsMargins(margins);
    hide();
}

int HeaderFooterView::headingHeight(int width) const
{
    const int titleWidth =
            qMax(1, width - 2 * metrics::chrome::cellWidth - 2 * metrics::chrome::inset);
    return qMax(int(metrics::chrome::actionHeight),
                title->heightForWidth(titleWidth) + metrics::chrome::heavyRule);
}

int HeaderFooterView::preferredHeight(int width) const
{
    const int rows = contentRows->hasHeightForWidth() ? contentRows->totalHeightForWidth(width)
                                                      : contentRows->totalSizeHint().height();
    return headingHeight(width) + rows;
}

void HeaderFooterView::resizeEvent(QResizeEvent *)
{
    const int header = headingHeight(width());
    const int cell = metrics::chrome::cellWidth;
    const int controlsHeight = header - metrics::chrome::heavyRule;
    heading->setGeometry(0, 0, width(), header);
    title->setGeometry(metrics::chrome::inset, 0,
                       qMax(1, width() - 2 * cell - 2 * metrics::chrome::inset), controlsHeight);
    fontButton->setGeometry(width() - 2 * cell, 0, cell, controlsHeight);
    close->setGeometry(width() - cell, 0, cell, controlsHeight);
    // Lay out at the natural height before splitting on complete row boundaries.
    // Squeezing this layout makes the slot targets overlap in landscape.
    const int natural = preferredHeight(width()) - header;
    const bool overflow = natural > height() - header;
    const int available =
            qMax(1, height() - header - (overflow ? int(metrics::chrome::actionHeight) : 0));
    content->resize(width(), qMax(natural, available));
    contentRows->setGeometry(content->rect());
    pages.clear();
    int start = 0;
    for (int index = 0; overflow && index < contentRows->count(); ++index) {
        auto *item = contentRows->itemAt(index);
        if (item->isEmpty())
            continue;
        const auto bounds = item->geometry();
        if (bounds.bottom() + 1 - start > available && bounds.top() > start) {
            pages.append({ start, bounds.top() });
            start = bounds.top();
        }
    }
    pages.append({ start, content->height() });
    pager->setGeometry(0, height() - metrics::chrome::actionHeight, width(),
                       metrics::chrome::actionHeight);
    showPage(currentPage);
}

void HeaderFooterView::showPage(int page)
{
    if (pages.isEmpty())
        return;
    currentPage = qBound(0, page, int(pages.size()) - 1);
    const auto range = pages[currentPage];
    const int header = headingHeight(width());
    const int available = qMax(
            1, height() - header - (pages.size() > 1 ? int(metrics::chrome::actionHeight) : 0));
    const int shown = qMin(available, range.second - range.first);
    // A later page keeps the first page's space above its rows, as far as it has room.
    const int space = currentPage > 0 ? qMin(visibleInset(), available - shown) : 0;
    clip->setGeometry(0, header + space, width(), shown);
    content->move(0, -range.first);
    pager->setPage(currentPage, pages.size());
    pager->setBlankArea({ metrics::chrome::inset, clip->geometry().bottom() + 1,
                          width() - 2 * metrics::chrome::inset,
                          qMax(0, pager->y() - clip->geometry().bottom() - 1) });
}
} // namespace kobalt::reader
