#include "ui/controls/paged_text.h"
#include "link_panel.h"
#include "ui/controls/labels/private_text_label.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/buttons/caption_button.h"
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
    // Like Return to page, the row names where it goes: the chapter that
    // holds the note, usually the book's notes section.
    passage = new ui::CaptionButton(ui::ControlIcon::Link, this);
    passage->setObjectName("linkOpen");
    passage->setText(strings::get("link_panel.show_in_book"));
    passage->setChevron(true);
    passage->setRule(Qt::TopEdge);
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
                             Qt::Alignment alignment)
{
    setBodyFont(*text, bookFamily, customFamily, percent);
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
    passage->setEnabled(true);
    // Headings such as "Footnotes:" or "Chapter I." read as a fragment after "In".
    QString chapter = details.chapter.trimmed();
    while (chapter.endsWith(':') || chapter.endsWith('.'))
        chapter.chop(1);
    passage->setCaption(chapter.isEmpty() ? QString()
                                          : strings::get("link_panel.in_chapter").arg(chapter));
    passage->setAccessibleName(passage->text()
                               + (chapter.isEmpty() ? QString() : " " + passage->caption()));
    retainedTextPosition = -1;
    text->setHtml(html);
    raise();
    relayoutCard();
    show();
}

void LinkPanel::relayoutCard()
{
    // Leave room for two lines even when the heading, navigation and pager all show.
    const int rows = 2 * chrome::actionHeight
            + (destination.isEmpty() ? 0 : int(metrics::links::returnHeight));
    const int textSpace = chrome::heavyRule + metrics::control::border + 2 * chrome::blockTop
            + 2 * ui::interfaceLineHeight(text->textFont());
    const int minimum = rows + textSpace;
    if (placeCard(readingArea, reference, vertical,
                  { ui::px(440), 2 * chrome::actionHeight + textSpace })) {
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
                       : lower ? 0
                               : int(chrome::heavyRule));
    const int left = cardBorder();
    const int right = width() - left;
    const bool showPassage = !showingCard() && !destination.isEmpty();
    const int resizeWidth =
            canResizeCard() && !readingArea.isEmpty() ? int(chrome::compactCellWidth) : 0;
    heading->setGeometry(
            left + chrome::inset, top,
            qMax(1, right - left - chrome::cellWidth - resizeWidth - 2 * chrome::inset),
            chrome::actionHeight);
    close->setGeometry(right - chrome::cellWidth, top, chrome::cellWidth, chrome::actionHeight);
    sizeButton->setGeometry(right - chrome::cellWidth - resizeWidth, top, resizeWidth,
                            chrome::actionHeight);
    sizeButton->setVisible(resizeWidth > 0);
    const int textTop = top + chrome::actionHeight + metrics::control::border;
    int textBottom = bottom;
    if (showPassage) {
        textBottom -= metrics::links::returnHeight;
        passage->setGeometry(left, textBottom, right - left, metrics::links::returnHeight);
    }
    text->fitWithPager({ left, textTop, right - left, qMax(1, textBottom - textTop) },
                       chrome::actionHeight, resizeTextPosition);
    const bool paginated = text->pages() > 1;
    if (showPassage && paginated)
        passage->move(left, textBottom - chrome::actionHeight);
    // A lower sheet has no edge where it meets the footer strip, so the row
    // closes it. The pager and an upper sheet's heavy rule have their own.
    passage->setRule(!showingCard() && lower && !paginated ? ui::Edges(Qt::TopEdge) | Qt::BottomEdge
                                                           : ui::Edges(Qt::TopEdge));
    passage->setVisible(showPassage);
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
