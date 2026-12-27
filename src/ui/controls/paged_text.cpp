#include "ui/style/fonts.h"
#include "paged_text.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/input/input.h"
#include <QPainter>
#include <QEvent>
#include <QMouseEvent>

namespace kobalt::ui {
PagedText::PagedText(QWidget *parent) : QWidget(parent)
{
    const int margin = metrics::acknowledgments::textMargin;
    margins = QMargins(margin, margin, margin, margin);
    setAttribute(Qt::WA_OpaquePaintEvent);
    QFont font = kobalt::ui::interfaceFont();
    font.setPixelSize(metrics::text::body);
    document.setFont(font);
    wordHold.setSingleShot(true);
    wordHold.setInterval(metrics::lookup::holdMilliseconds);
    connect(&wordHold, &QTimer::timeout, this, [this] { selectHeldWord(); });
}

void PagedText::clear()
{
    cancelWordHold();
    selectedWord = {};
    source.clear();
    document.clear();
    current = 0;
    stale = true;
    update();
}

void PagedText::setHtml(const QString &html)
{
    cancelWordHold();
    selectedWord = {};
    source = html;
    document.setHtml(html);
    current = 0;
    stale = true;
    update();
}

void PagedText::setPlainText(const QString &text)
{
    cancelWordHold();
    selectedWord = {};
    source.clear();
    document.setPlainText(text);
    current = 0;
    stale = true;
    update();
}

void PagedText::setTextFont(const QFont &font, int steps)
{
    cancelWordHold();
    weight = steps;
    document.setFont(font);
    stale = true;
    update();
}

void PagedText::setTextAlignment(Qt::Alignment alignment)
{
    cancelWordHold();
    document.setAlignment(alignment);
    stale = true;
    update();
}

void PagedText::setMinimumLineHeight(int percent)
{
    if (minimumLineHeight == percent)
        return;
    cancelWordHold();
    minimumLineHeight = percent;
    stale = true;
    update();
}

void PagedText::changeEvent(QEvent *event)
{
    // Rebuild inherited font attributes after interface settings change.
    if (event->type() == QEvent::FontChange) {
        cancelWordHold();
        document.setFont(renewedFont(document.font()));
        if (!source.isEmpty())
            document.setHtml(source);
        stale = true;
        update();
    }
    QWidget::changeEvent(event);
}

void PagedText::setMargins(const QMargins &value)
{
    if (margins == value)
        return;
    cancelWordHold();
    margins = value;
    stale = true;
    update();
}

int PagedText::pages() const
{
    ensureLayout();
    return document.pages();
}

int PagedText::contentHeight() const
{
    ensureLayout();
    return document.height() + margins.top() + margins.bottom();
}

int PagedText::balanceVerticalMargins()
{
    const int height = contentHeight();
    const auto ink = document.inkBounds(palette(), weight);
    if (ink.isEmpty())
        return height;
    // Drop a spare pixel rather than leave one side wider or exceed the card's cap.
    const int gap = (height - ink.height()) / 2;
    const int top = gap - ink.top();
    const int bottom = gap - (document.height() - ink.bottom() - 1);
    if (top < 0 || bottom < 0)
        return height;
    setMargins({ margins.left(), top, margins.right(), bottom });
    return ink.height() + 2 * gap;
}

void PagedText::setPage(int number)
{
    if (number != current)
        cancelWordHold();
    // A stale layout clamps the page when it is next laid out.
    current = qMax(0, number);
    if (!stale && layoutSize == textSize(size()))
        current = qMin(current, document.pages() - 1);
    update();
}

int PagedText::pageStartPosition(int page) const
{
    ensureLayout();
    return document.textPositionAtHeight((page < 0 ? current : page) * layoutSize.height());
}

void PagedText::fitWithPager(const QRect &available, int pagerHeight, int textPosition)
{
    fitGeometry(available, pagerHeight);
    if (textPosition >= 0)
        setPage(document.heightAtTextPosition(textPosition) / layoutSize.height());
}

void PagedText::fitToContent(const QRect &available)
{
    fitGeometry(available, 0);
}

QSize PagedText::textSize(QSize size) const
{
    return { qMax(1, size.width() - margins.left() - margins.right()),
             qMax(1, size.height() - margins.top() - margins.bottom()) };
}

void PagedText::fitGeometry(const QRect &available, int pagerHeight)
{
    ensurePolished();
    if (stale || fitSize != available.size() || fitPagerHeight != pagerHeight) {
        const auto full = textSize(available.size());
        fitHeight = available.height();
        if (pagerHeight > 0) {
            const int reduced = qMax(1, fitHeight - pagerHeight);
            if (document.layoutWithPager(full.width(), full.height(),
                                         textSize({ available.width(), reduced }).height(),
                                         minimumLineHeight))
                fitHeight = reduced;
        } else {
            document.layout(full.width(), full.height(), minimumLineHeight);
            // All laid-out lines fit above this new bottom, so they keep their positions.
            if (document.pages() == 1)
                fitHeight = qMin(fitHeight, document.height() + margins.top() + margins.bottom());
        }
        fitSize = available.size();
        fitPagerHeight = pagerHeight;
        layoutSize = textSize({ available.width(), fitHeight });
        stale = false;
        current = qBound(0, current, document.pages() - 1);
    }
    setGeometry(QRect(available.topLeft(), QSize(available.width(), fitHeight)));
}

void PagedText::ensureLayout() const
{
    const auto wanted = textSize(size());
    if (!stale && layoutSize == wanted)
        return;
    stale = false;
    fitSize = {};
    layoutSize = wanted;
    document.layout(wanted.width(), wanted.height(), minimumLineHeight);
    current = qBound(0, current, document.pages() - 1);
}

QString PagedText::wordAt(const QPoint &point) const
{
    return wordHit(point).text;
}

PrivateRichText::Word PagedText::wordHit(const QPoint &point) const
{
    ensureLayout();
    if (!rect().adjusted(margins.left(), margins.top(), -margins.right(), -margins.bottom())
                 .contains(point))
        return {};
    const int start = current * layoutSize.height();
    return document.wordAt(point + QPoint(-margins.left(), start - margins.top()));
}

void PagedText::cancelWordHold()
{
    wordHold.stop();
    if (!heldWord.text.isEmpty()) {
        heldWord = {};
        update();
    }
}

void PagedText::selectHeldWord()
{
    if (wordHoldAllowed && !wordHoldAllowed())
        return;
    heldWord = wordHit(holdOrigin);
    if (!heldWord.text.isEmpty())
        update();
}

QPair<int, int> PagedText::wordSelection() const
{
    return heldWord.text.isEmpty() ? selectedWord : heldWord.range;
}

void PagedText::setWordSelection(QPair<int, int> range)
{
    if (selectedWord != range) {
        selectedWord = range;
        update();
    }
}

bool PagedText::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::Hide:
    case QEvent::Leave:
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::TouchCancel:
    case QEvent::UngrabMouse:
        cancelWordHold();
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void PagedText::mousePressEvent(QMouseEvent *event)
{
    if (!wordHeld) {
        QWidget::mousePressEvent(event);
        return;
    }
    cancelWordHold();
    if (event->buttons() == Qt::LeftButton) {
        holdOrigin = mousePosition(event).toPoint();
        wordHold.start(event);
    }
    event->accept();
}

void PagedText::mouseMoveEvent(QMouseEvent *event)
{
    if ((mousePosition(event).toPoint() - holdOrigin).manhattanLength()
        > metrics::lookup::moveTolerance)
        cancelWordHold();
    QWidget::mouseMoveEvent(event);
}

void PagedText::mouseReleaseEvent(QMouseEvent *event)
{
    if (!wordHeld) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    const auto position = mousePosition(event).toPoint();
    if (event->button() == Qt::LeftButton && rect().contains(position)
        && (position - holdOrigin).manhattanLength() <= metrics::lookup::moveTolerance) {
        if (wordHold.finish(event))
            selectHeldWord();
        if (!heldWord.text.isEmpty()) {
            const auto word = heldWord;
            cancelWordHold();
            setWordSelection(word.range);
            event->accept();
            wordHeld(word.text);
            return;
        }
    }
    cancelWordHold();
    event->accept();
}

void PagedText::paintEvent(QPaintEvent *)
{
    ensureLayout();
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    const int start = current * layoutSize.height();
    painter.translate(margins.left(), margins.top() - start);
    const QRectF clip(0, start, layoutSize.width(), layoutSize.height());
    document.draw(painter, clip, palette(), weight);
    const auto selection = wordSelection();
    if (selection.first < selection.second) {
        painter.setClipRect(clip.adjusted(-margins.left(), 0, margins.right(), 0));
        const int outline = metrics::selection::outline;
        painter.setPen(QPen(palette().color(QPalette::WindowText), outline));
        painter.setBrush(Qt::NoBrush);
        for (const auto &bounds : document.rangeRectangles(selection, clip))
            painter.drawRect(bounds.adjusted(-outline, 1, outline, -1));
    }
}
} // namespace kobalt::ui
