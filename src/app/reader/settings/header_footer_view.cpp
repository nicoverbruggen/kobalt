#include "ui/controls/panel.h"
#include "ui/controls/buttons/cell_button.h"
#include "header_footer_view.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "settings_panel.h"
#include "app/reader/views/reading_page.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"

#include <QPainter>
#include <QResizeEvent>
#include <QtMath>
#include <QVBoxLayout>

#include "header_footer_style.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace headerFooterMetrics = metrics::headerFooter;
using headerfooter::Content;
using headerfooter::Field;
using headerfooter::Layout;
using headerfooter::Preset;
using ui::px;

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
    // Match the visible top inset, including the space above the preset miniatures.
    QMargins margins = metrics::panel::contentMargins;
    margins.setBottom(margins.top() + headerFooterMetrics::miniatureTop);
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
    clip->setGeometry(0, header, width(), available);
    showPage(currentPage);
}

void HeaderFooterView::showPage(int page)
{
    if (pages.isEmpty())
        return;
    currentPage = qBound(0, page, int(pages.size()) - 1);
    const auto range = pages[currentPage];
    clip->setFixedHeight(
            qMax(1,
                 qMin(height() - headingHeight(width())
                              - (pages.size() > 1 ? int(metrics::chrome::actionHeight) : 0),
                      range.second - range.first)));
    content->move(0, -range.first);
    pager->setPage(currentPage, pages.size());
    pager->setBlankArea({ metrics::chrome::inset, clip->geometry().bottom() + 1,
                          width() - 2 * metrics::chrome::inset,
                          qMax(0, pager->y() - clip->geometry().bottom() - 1) });
}
} // namespace kobalt::reader
