#include "ui/controls/labels/interface_label.h"
#include "paging.h"
#include "widget_traits.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "ui/input/input.h"
#include "ui/controls/sliders/range_overview.h"
#include "ui/controls/sliders/range_slider.h"
#include "ui/dialogs/modal_overlay.h"
#include "page_scrubber.h"
#include <QApplication>
#include <QAbstractSlider>
#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QPainter>
#include <QResizeEvent>

namespace kobalt::ui {
bool turnVisiblePageControl(QWidget *scope, int direction)
{
    if (!scope || !scope->isVisible() || !scope->isEnabled() || (direction != -1 && direction != 1))
        return false;
    QWidget *selected = nullptr;
    int deepest = -1;
    auto widgets = scope->findChildren<QWidget *>();
    widgets.prepend(scope);
    // A dialog can be a child of the list it covers. Restrict paging to
    // the topmost blocking dialog, even if it has no arrows of its own.
    bool blocked = false;
    for (auto *widget : widgets) {
        auto *modal = dynamic_cast<ModalOverlay *>(widget);
        if (modal && modal->isVisible() && modal->inputBarrier()) {
            scope = modal;
            blocked = true;
        }
    }
    for (auto *widget : widgets) {
        if (!widget->isVisible() || !dynamic_cast<PagerBar *>(widget)
            || (blocked && !scope->isAncestorOf(widget)))
            continue;
        int depth = 0;
        for (auto *parent = widget; parent && parent != scope; parent = parent->parentWidget())
            ++depth;
        if (depth >= deepest) {
            selected = widget;
            deepest = depth;
        }
    }
    QPushButton *button = nullptr;
    if (auto *pager = dynamic_cast<PagerBar *>(selected))
        button = direction > 0 ? pager->next : pager->previous;
    if (button && button->isVisible() && button->isEnabled())
        button->click();
    return selected || blocked;
}

namespace {
// Observe descendant events too: a swipe normally starts on a row button,
// not on the panel behind it. New rows need no separate registration.
class PageSwipes final : public QObject
{
public:
    explicit PageSwipes(QWidget *pager) : QObject(pager), pager(pager)
    {
        pager->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        // A reader keeps several pagers in hidden panels. Only visible ones
        // need to see input on other widgets in the application.
        if (object == pager) {
            if (event->type() == QEvent::Show)
                qApp->installEventFilter(this);
            else if (event->type() == QEvent::Hide) {
                target.clear();
                qApp->removeEventFilter(this);
            }
            return false;
        }
        // An application-wide filter: check the event type first.
        switch (event->type()) {
        case QEvent::TouchCancel:
        case QEvent::Hide:
        case QEvent::WindowDeactivate:
        case QEvent::MouseButtonPress:
        case QEvent::MouseMove:
        case QEvent::MouseButtonRelease:
            break;
        default:
            return false;
        }
        auto *widget = qobject_cast<QWidget *>(object);
        if (!widget)
            return false;
        if ((event->type() == QEvent::TouchCancel || event->type() == QEvent::Hide
             || event->type() == QEvent::WindowDeactivate)
            && (widget == target || widget == pager->parentWidget())) {
            target.clear();
            return false;
        }
        if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove
            && event->type() != QEvent::MouseButtonRelease)
            return false;
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (event->type() == QEvent::MouseButtonPress) {
            if (mouse->button() != Qt::LeftButton) {
                target.clear();
                return false;
            }
            if (!eligible(widget))
                return false;
            target = widget;
            start = mousePosition(mouse).toPoint();
            timestamp = quint32(mouse->timestamp());
            elapsed.start();
            return false;
        }
        if (widget != target || !target)
            return false;
        const QPoint delta = mousePosition(mouse).toPoint() - start;
        const bool swipe = qAbs(delta.x()) > 4 * QApplication::startDragDistance()
                && qAbs(delta.x()) > 2 * qAbs(delta.y());
        if (event->type() != QEvent::MouseButtonRelease)
            return false;
        auto *receiver = target.data();
        target.clear();
        // A hold may already have opened a menu. It must not also turn a page,
        // including when queued input arrives before the hold timer fires.
        const quint32 duration = quint32(mouse->timestamp()) - timestamp;
        const bool held = WidgetTraits::preservesHold(receiver)
                && (elapsed.elapsed() >= metrics::input::longPressMilliseconds
                    || (timestamp && duration >= metrics::input::longPressMilliseconds));
        if (mouse->button() != Qt::LeftButton || !swipe || !eligible(receiver))
            return false;
        QPointer<QWidget> alive = pager;
        if (auto *button = qobject_cast<QAbstractButton *>(receiver))
            button->setDown(false);
        QTouchEvent cancel(QEvent::TouchCancel);
        QApplication::sendEvent(receiver, &cancel);
        if (alive && !held)
            turnVisiblePageControl(pager->parentWidget(), delta.x() < 0 ? 1 : -1);
        mouse->accept();
        return true;
    }

private:
    bool eligible(QWidget *widget) const
    {
        if (!pager->isVisible() || !pager->isEnabled())
            return false;
        auto *scope = pager->parentWidget();
        if (!scope || (widget != scope && !scope->isAncestorOf(widget)))
            return false;
        for (auto *ancestor = widget; ancestor; ancestor = ancestor->parentWidget()) {
            auto *modal = dynamic_cast<ModalOverlay *>(ancestor);
            if (ancestor != scope && modal && modal->inputBarrier())
                return false;
            if (ancestor == pager || WidgetTraits::ownsSwipes(ancestor)
                || qobject_cast<QAbstractSlider *>(ancestor) || qobject_cast<QLineEdit *>(ancestor)
                || qobject_cast<QAbstractScrollArea *>(ancestor)
                || dynamic_cast<RangeOverview *>(ancestor) || dynamic_cast<RangeSlider *>(ancestor)
                || dynamic_cast<PageScrubber *>(ancestor))
                return false;
            // The innermost paginated panel owns the gesture.
            for (auto *child :
                 ancestor->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
                if (child != pager && child->isVisible() && dynamic_cast<PagerBar *>(child))
                    return false;
            if (ancestor == scope)
                return true;
        }
        return false;
    }

    QWidget *pager;
    QPointer<QWidget> target;
    QPoint start;
    quint32 timestamp = 0;
    QElapsedTimer elapsed;
};

class ContinuationHint final : public InterfaceLabel
{
public:
    using InterfaceLabel::InterfaceLabel;

    QSize sizeHint() const override
    {
        const auto label = InterfaceLabel::sizeHint();
        return { label.width() + px(12) + px(28), qMax(label.height(), int(px(28))) };
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setFont(font());
        const auto ink = palette().color(QPalette::WindowText);
        painter.setPen(ink);
        const int textWidth = interfaceTextWidth(text(), font()), gap = px(12), icon = px(28);
        const int left = (width() - textWidth - gap - icon) / 2;
        drawInterfaceText(painter, QRect(left, 0, textWidth, height()), text(),
                          Qt::AlignLeft | Qt::AlignVCenter);
        paintOpeningIcon(painter, ControlIcon::ArrowDownRight,
                         QRect(left + textWidth + gap, (height() - icon) / 2, icon, icon), ink);
    }
};
} // namespace

PagerBar::PagerBar(QWidget *parent, const QString &prefix) : QWidget(parent)
{
    new PageSwipes(this);
    setAttribute(Qt::WA_OpaquePaintEvent);
    counter = new ui::InterfaceLabel(this);
    counter->setObjectName(prefix + "Page");
    counter->setAlignment(Qt::AlignCenter);
    setTreeLook(counter, looks::font(metrics::chrome::countText).transparent());
    previous = new CellButton(ControlIcon::Previous, this);
    previous->setObjectName(prefix + "Previous");
    next = new CellButton(ControlIcon::Next, this);
    next->setObjectName(prefix + "Next");
    previous->setAccessibleName(strings::get("common.previous_page"));
    next->setAccessibleName(strings::get("common.next_page"));
    previous->setRule(Qt::RightEdge);
    next->setRule(Qt::LeftEdge);
    setFixedHeight(metrics::chrome::actionHeight);
    continuationHint =
            new ContinuationHint(strings::get("common.more_next_page"), parent ? parent : this);
    continuationHint->setObjectName(prefix + "ContinuationHint");
    continuationHint->setTextFormat(Qt::PlainText);
    continuationHint->setAlignment(Qt::AlignCenter);
    continuationHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    setTreeLook(continuationHint,
                looks::font(metrics::chrome::descriptionText).slanted().captionInk().transparent());
    continuationHint->hide();
}

PagerBar::~PagerBar()
{
    delete continuationHint.data();
}

void PagerBar::setBlankArea(const QRect &bounds)
{
    blankArea = bounds;
    updateHint();
}

void PagerBar::updateHint()
{
    bool fits = page + 1 < count && blankArea.height() >= ui::px(48) && blankArea.width() > 0;
    if (fits) {
        const auto hint = continuationHint->sizeHint();
        fits = blankArea.height() >= hint.height() + 2 * ui::px(8)
                && blankArea.width() >= hint.width();
    }
    if (!fits) {
        // Hide at the old bounds so Qt5 invalidates every painted hint pixel.
        // Resizing to an empty blank area first can leave those pixels behind.
        continuationHint->hide();
        return;
    }
    continuationHint->setGeometry(
            { blankArea.topLeft(),
              QSize(qMax(0, blankArea.width()), qMax(0, blankArea.height())) });
    continuationHint->show();
    // Keep the hint on the pager's layer when a keyboard or dialog covers the list.
    if (parentWidget())
        continuationHint->stackUnder(this);
}

void PagerBar::resizeEvent(QResizeEvent *)
{
    arrange();
}

void PagerBar::arrange()
{
    const int top = topDivider ? int(metrics::control::border) : 0;
    const int cell = metrics::chrome::cellWidth;
    previous->setGeometry(0, top, cell, height() - top);
    next->setGeometry(width() - cell, top, cell, height() - top);
    counter->setGeometry(cell, top, qMax(1, width() - 2 * cell), height() - top);
}

void PagerBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    if (topDivider)
        painter.fillRect(0, 0, width(), metrics::control::border, dividerColor(this));
}

void PagerBar::setPage(int page, int count, const QString &label, bool wrap, const QRect &blank,
                       bool showSinglePage)
{
    count = qMax(1, count);
    page = qBound(0, page, count - 1);
    counter->setText(label.isEmpty()
                             ? strings::get("navigation.page_count").arg(page + 1).arg(count)
                             : label);
    this->page = page;
    this->count = count;
    this->wrap = wrap;
    blankArea = blank;
    updateHint();
    previous->setEnabled(count > 1 && (wrap || page > 0));
    next->setEnabled(count > 1 && (wrap || page + 1 < count));
    setVisible(count > 1 || showSinglePage);
}

void PagerBar::onTurn(QObject *context, std::function<void(int direction)> turn)
{
    connect(previous, &QPushButton::clicked, context, [turn] { turn(-1); });
    connect(next, &QPushButton::clicked, context, [turn] { turn(1); });
}

int PagerBar::turnTarget(int direction) const
{
    if (count <= 1 || direction == 0) {
        return page;
    }
    const int target = page + (direction > 0 ? 1 : -1);
    if (wrap) {
        return target < 0 ? count - 1 : target >= count ? 0 : target;
    }
    return qBound(0, target, count - 1);
}
} // namespace kobalt::ui
