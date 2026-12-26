#include "ui/controls/paged_text.h"
#include "link_panel.h"
#include "ui/controls/labels/private_text_label.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include <QPainter>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

LinkPanel::LinkPanel(QWidget *parent) : ReadingCard(parent, "linkResize")
{
    setEdgeWidth(chrome::heavyRule);
    setObjectName("linkPanel");
    heading = new ui::PrivateTextLabel(this);
    heading->setObjectName("linkHeading");
    QFont headingFont = ui::interfaceFont(chrome::countText);
    headingFont.setCapitalization(QFont::AllUppercase);
    heading->setFont(headingFont);
    heading->setTextFormat(Qt::PlainText);
    ui::setTreeLook(heading, ui::looks::font(chrome::countText).transparent());
    close = new ui::CellButton(ui::ControlIcon::Close, this);
    close->setObjectName("linkClose");
    close->setRule(Qt::LeftEdge);
    close->setAccessibleName(strings::get("link_panel.close_footnote_or_link"));
    connect(close, &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    text = new ui::PagedText(this);
    text->setObjectName("linkText");
    text->setTextFont(ui::interfaceFont(chrome::labelText));
    text->setMargins(QMargins(chrome::inset, chrome::blockTop, chrome::inset, chrome::blockTop));
    pages = new ui::PagerBar(this, "link");
    pages->counter->setObjectName("linkPages");
    connect(pages->previous, &QPushButton::clicked, this, [this] {
        turnTextPage(-1);
        refresh();
    });
    connect(pages->next, &QPushButton::clicked, this, [this] {
        turnTextPage(1);
        refresh();
    });
    passage = new ui::ActionButton(this);
    passage->setObjectName("linkOpen");
    ui::setLook(passage, ui::looks::outlined().size(chrome::labelText));
    ui::buttonIcon(passage, ui::ControlIcon::Link);
    passage->setIconSize({ chrome::selectorIcon, chrome::selectorIcon });
    connect(passage, &QPushButton::clicked, this, [this] {
        if (!destination.isEmpty() && navigate)
            navigate(destination);
    });
    hide();
}

int LinkPanel::rowTop() const
{
    return showingCard() ? cardBorder() : lower ? int(chrome::heavyRule) : 0;
}

void LinkPanel::setTextStyle(const QString &bookFamily, const QString &customFamily, int percent,
                             Qt::Alignment alignment, int weight)
{
    setBodyFont(*text, bookFamily, customFamily, percent, weight);
    text->setTextAlignment(alignment);
}

void LinkPanel::open(const LinkDetails &details, const QRect &reference, const QRect &readingArea)
{
    destination = details.target;
    this->reference = reference;
    this->readingArea = readingArea;
    vertical = details.vertical;
    if (details.kind != LinkKind::Footnote)
        setTextStyle({}, {}, 100, {});
    heading->setText(details.kind == LinkKind::Footnote ? strings::get("link_panel.footnote")
                                                        : strings::get("link_panel.link"));
    QString html = details.html;
    if (!details.error.isEmpty())
        html = "<p>" + details.error.toHtmlEscaped() + "</p>";
    // Headings such as "Footnotes:" or "Chapter I." read as a fragment after "In".
    QString chapter = details.chapter.trimmed();
    while (chapter.endsWith(':') || chapter.endsWith('.'))
        chapter.chop(1);
    const auto caption =
            chapter.isEmpty() ? QString() : strings::get("link_panel.in_chapter").arg(chapter);
    const auto label = strings::get("reader.follow_link");
    passage->setAccessibleName(chapter.isEmpty() ? label : label + " " + caption);
    passage->setToolTip(passage->accessibleName());
    retainedTextPosition = -1;
    text->setHtml(html);
    raise();
    relayoutCard();
    show();
}

void LinkPanel::relayoutCard()
{
    // Leave room for two lines between the toolbar and the pager.
    const int rows = 2 * chrome::actionHeight;
    const int textSpace = chrome::heavyRule + metrics::control::border + 2 * chrome::blockTop
            + 2 * ui::interfaceLineHeight(text->textFont());
    const int minimum = rows + textSpace;
    const int headerWidth = 2 * metrics::control::border + 2 * chrome::inset
            + heading->sizeHint().width() + chrome::cellWidth + chrome::compactCellWidth
            + (destination.isEmpty() ? 0 : chrome::blockTop + chrome::compactCellWidth);
    if (placeCard(readingArea, reference, vertical, { qMax(ui::px(440), headerWidth), minimum })) {
        arrange();
        return;
    }
    const auto area = readingArea.isEmpty() ? parentWidget()->rect() : readingArea;
    const int preferred = parentWidget()->height() * metrics::lookup::heightPercent / 100;
    const int h = qMin(area.height(), qMax(minimum, preferred));
    // Anchor the sheet to the edge opposite the reference.
    lower = reference.center().y() < area.center().y();
    useSheet(lower ? Qt::TopEdge : Qt::BottomEdge);
    setGeometry(area.left(), lower ? area.bottom() + 1 - h : area.top(), area.width(), h);
    arrange();
}

void LinkPanel::dismiss()
{
    if (isHidden())
        return;
    hide();
    text->clear();
}

void LinkPanel::resizeEvent(QResizeEvent *)
{
    arrange();
}

void LinkPanel::arrange()
{
    const int top = rowTop();
    const int bottom = height()
            - (showingCard()   ? cardBorder()
                       : lower ? int(metrics::control::border)
                               : int(chrome::heavyRule));
    const int left = cardBorder();
    const int right = width() - left;
    const int resizeWidth =
            canResizeCard() && !readingArea.isEmpty() ? int(chrome::compactCellWidth) : 0;
    close->setGeometry(right - chrome::cellWidth, top, chrome::cellWidth, chrome::actionHeight);
    sizeButton->setGeometry(right - chrome::cellWidth - resizeWidth, top, resizeWidth,
                            chrome::actionHeight);
    sizeButton->setVisible(resizeWidth > 0);
    int titleRight = sizeButton->x();
    if (!destination.isEmpty()) {
        titleRight -= chrome::blockTop;
        passage->setText(strings::get("reader.follow_link"));
        auto actionSize = passage->sizeHint();
        if (titleRight - left - actionSize.width()
            < heading->sizeHint().width() + 2 * chrome::inset) {
            passage->setText({});
            actionSize.setWidth(chrome::compactCellWidth);
        }
        titleRight -= actionSize.width();
        passage->setGeometry(titleRight, top + (chrome::actionHeight - actionSize.height()) / 2,
                             actionSize.width(), actionSize.height());
    }
    passage->setVisible(!destination.isEmpty());
    heading->setGeometry(left + chrome::inset, top, qMax(1, titleRight - left - 2 * chrome::inset),
                         chrome::actionHeight);
    const int textTop = top + chrome::actionHeight + metrics::control::border;
    text->fitWithPager({ left, textTop, right - left, qMax(1, bottom - textTop) },
                       chrome::actionHeight, resizeTextPosition);
    setDividers(!showingCard() && lower ? ui::Edges(Qt::BottomEdge) : ui::Edges());
    pages->setGeometry(left, bottom - chrome::actionHeight, right - left, chrome::actionHeight);
    refresh();
}

void LinkPanel::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    painter.fillRect(cardBorder(), rowTop() + chrome::actionHeight, width() - 2 * cardBorder(),
                     metrics::control::border, palette().color(QPalette::Mid));
}

void LinkPanel::refresh()
{
    // Counting the pages lays the text out and clamps its page first.
    const int count = text->pages();
    pages->setPage(text->page(), count);
}
} // namespace kobalt
