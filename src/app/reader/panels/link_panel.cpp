#include "ui/controls/text.h"
#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include "ui/dialogs/modals.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "link_panel.h"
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

namespace {
class WebsiteAddressScrollArea final : public QScrollArea
{
public:
    explicit WebsiteAddressScrollArea(QWidget *parent) : QScrollArea(parent) { }

    QSize minimumSizeHint() const override
    {
        // The dialog supplies the viewport size. Keep native scrollbar hints
        // out of the card's minimum-size calculation.
        return QSize(0, 0);
    }
};
} // namespace

WebsiteDialog::WebsiteDialog(QWidget *parent)
    : ui::ChoiceModal(parent,
                      { " ", strings::get("link_panel.browser_confirmation"), {}, "browserPrompt" },
                      { strings::get("common.cancel"), "linkNo" },
                      { strings::get("link_panel.open_browser"), "linkOpen" })
{
    setObjectName("browserConfirmation");
    auto *content = card();
    address = descriptionLabel();
    address->setObjectName("browserUrl");
    auto *heading = address->parentWidget();
    auto *headingRows = static_cast<QVBoxLayout *>(heading->layout());
    headingRows->removeWidget(address);
    headingRows->setContentsMargins(metrics::chrome::inset, metrics::notice::cardMargins.top(),
                                    metrics::chrome::inset, metrics::notice::headingGap);
    address->setMinimumHeight(0);
    address->setMaximumHeight(QWIDGETSIZE_MAX);
    // Keep the scroll area in the card's body. Qt's nested height-for-width
    // layout can undercount it when the footer switches to stacked buttons.
    auto *addressRow = new QWidget(content);
    auto *addressLayout = new QVBoxLayout(addressRow);
    addressLayout->setContentsMargins(metrics::chrome::inset, 0, metrics::chrome::inset,
                                      metrics::notice::cardMargins.bottom());
    addressLayout->setSpacing(0);
    scroll = new WebsiteAddressScrollArea(addressRow);
    scroll->setObjectName("browserUrlScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    address->setTextFormat(Qt::PlainText);
    address->setWordWrap(true);
    address->setAlignment(Qt::AlignCenter | Qt::AlignTop);
    address->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    // An address has no words to balance, so it wraps as Qt wraps it, with or
    // without a selection. Labels paint their own text under a host's
    // application sheet, without a selection, so the address is selectable
    // only on other hosts.
    if (auto *label = dynamic_cast<ui::InterfaceLabel *>(address))
        label->setBalancedWrapping(false);
    if (!ui::hostSheet())
        address->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    ui::setTreeLook(address, ui::looks::font(chrome::descriptionText));
    scroll->setWidget(address);
    addressLayout->addWidget(scroll);
    content->rows()->insertWidget(1, addressRow);
    error = new ui::InterfaceLabel(strings::get("link_panel.browser_unavailable"), content);
    error->setObjectName("browserError");
    error->setWordWrap(true);
    error->setAlignment(Qt::AlignCenter);
    content->rows()->insertWidget(2, error);
    error->setTextFormat(Qt::PlainText);
    error->hide();
    connect(secondaryButton(), &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    confirm = primaryButton();
    connect(confirm, &QPushButton::clicked, this, [this] {
        const QUrl url(destination, QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty()
            || (url.scheme() != "http" && url.scheme() != "https"))
            return;
        if (browserAvailable && browserAvailable() && openBrowser && openBrowser(url)) {
            if (dismissed)
                dismissed();
        } else {
            error->show();
            arrange();
        }
    });
}

void WebsiteDialog::open(const QString &target)
{
    destination = target;
    address->setText(target);
    const QUrl url(target, QUrl::StrictMode);
    const bool available = url.isValid() && !url.host().isEmpty()
            && (url.scheme() == "http" || url.scheme() == "https") && browserAvailable
            && browserAvailable();
    confirm->setEnabled(available);
    error->setVisible(!available);
    arrange();
    show();
    raise();
    confirm->setFocus();
}

void WebsiteDialog::arrange()
{
    const int width = qMin<int>(metrics::notice::cardWidth,
                                parentWidget()->width() - 2 * metrics::notice::sideClearance);
    const auto margins = card()->rows()->contentsMargins();
    const auto headingMargins = scroll->parentWidget()->layout()->contentsMargins();
    const int textWidth = qMax(1,
                               width - margins.left() - margins.right() - headingMargins.left()
                                       - headingMargins.right());
    address->ensurePolished();
    // Qt shows the scroll bar even for a short address that fits. Show it
    // only for an address taller than the box.
    const int needed =
            qMax<int>(ui::px(60),
                      ui::wrappedInterfaceTextHeight(address->text(), address->font(), textWidth));
    const int most = qMax<int>(chrome::actionHeight, height() / 3);
    scroll->setVerticalScrollBarPolicy(needed > most ? Qt::ScrollBarAsNeeded
                                                     : Qt::ScrollBarAlwaysOff);
    scroll->setFixedHeight(qMin(most, needed));
    scroll->parentWidget()->setFixedHeight(scroll->height() + headingMargins.top()
                                           + headingMargins.bottom());
    card()->fitToWidth(width);
    centerCard();
}

void WebsiteDialog::resizeEvent(QResizeEvent *event)
{
    ui::ModalOverlay::resizeEvent(event);
    if (scroll)
        arrange();
}

} // namespace kobalt
