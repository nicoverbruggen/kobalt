#include "modal_overlay.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include <QBrush>
#include <QImage>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>
#include "ui/controls/paging.h"
#include <QKeyEvent>
#include <QMouseEvent>

namespace kobalt::ui {
namespace {
class AnchorPointer final : public QWidget
{
public:
    explicit AnchorPointer(QWidget *parent) : QWidget(parent)
    {
        setObjectName("anchorPointer");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool below = property("card_below").toBool();
        const qreal base = below ? height() : 0;
        const qreal tip = below ? 1 : height() - 1;
        QPolygonF triangle;
        if (property("card_left").toBool())
            triangle << QPointF(0, 1) << QPointF(width() - 1, height() / 2.0)
                     << QPointF(0, height() - 1);
        else
            triangle << QPointF(1, base) << QPointF(width() / 2.0, tip)
                     << QPointF(width() - 1, base);
        painter.setPen(Qt::NoPen);
        painter.setBrush(palette().color(QPalette::Window));
        painter.drawPolygon(triangle);
        painter.setPen(QPen(palette().color(QPalette::WindowText), 2));
        painter.drawPolyline(triangle);
    }
};
} // namespace

const QImage &backdropTile(int pitch, const QColor &fade, const QColor &pattern)
{
    struct CachedTile
    {
        int pitch = 0;
        QRgb fade = 0;
        QRgb pattern = 0;
        QImage image;
    };

    static CachedTile cached;
    if (cached.pitch == pitch && cached.fade == fade.rgba() && cached.pattern == pattern.rgba()
        && !cached.image.isNull())
        return cached.image;
    // Pre-composite the 1-px diagonal hatch over the fade in one pitch x pitch
    // tile so painting the backdrop is a single SourceOver tiled fill.
    QImage tile(pitch, pitch, QImage::Format_ARGB32_Premultiplied);
    tile.fill(Qt::transparent);
    QPainter build(&tile);
    build.fillRect(tile.rect(), fade);
    for (int i = 0; i < pitch; ++i)
        build.fillRect(i, i, 1, 1, pattern);
    build.end();
    cached = { pitch, fade.rgba(), pattern.rgba(), std::move(tile) };
    return cached.image;
}

ModalOverlay::ModalOverlay(QWidget *parent) : QWidget(parent), WidgetTraits(this)
{
    setObjectName("modalBackdrop");
    // Clear the root's paper on the backdrop, not on its child controls.
    setLook(this, Look().transparent());
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_NoMousePropagation);
    content = new PopupCard(this);
    content->setObjectName("modalCard");
    content->installEventFilter(this);
    pointer = new AnchorPointer(this);
    pointer->hide();
    parent->installEventFilter(this);
    setGeometry(parent->rect());
    hide();
}

void ModalOverlay::setInputBarrier(bool enabled)
{
    if (blocksInput == enabled) {
        return;
    }
    blocksInput = enabled;
    updateInputRegion();
    update();
}

void ModalOverlay::setVisible(bool visible)
{
    if (visible) {
        updateInputRegion();
    } else if (blocksInput && !inputExclusions.isEmpty()) {
        // Circular grip cutouts split the exposed page into hundreds of strips.
        // Remove them before Qt computes hide damage, then restore them on show.
        clearMask();
    }
    QWidget::setVisible(visible);
}

void ModalOverlay::setInputExclusions(const QRegion &region)
{
    if (inputExclusions == region)
        return;
    inputExclusions = region;
    updateInputRegion();
}

void ModalOverlay::setDimmed(bool enabled)
{
    if (dimmed == enabled) {
        return;
    }
    dimmed = enabled;
    update();
}

void ModalOverlay::paintEvent(QPaintEvent *event)
{
    if (dimmed && blocksInput) {
        QPainter painter(this);
        const auto &colors = themeColors(this);
        const int pitch = qMax(1, int(metrics::notice::backdropPitch));
        if (painter.deviceTransform().type() <= QTransform::TxTranslate) {
            const QBrush brush(backdropTile(pitch, colors.modalFade, colors.modalPattern));
            // Match the diagonal phase of lines starting at (-height(), 0).
            painter.setBrushOrigin((pitch - (height() % pitch)) % pitch, 0);
            painter.fillRect(event->rect(), brush);
            return;
        }
        // Keep diagonal strokes one physical pixel wide on scaled/HiDPI surfaces.
        painter.fillRect(event->rect(), colors.modalFade);
        QPen lines(colors.modalPattern);
        lines.setWidth(1);
        lines.setCosmetic(true);
        painter.setPen(lines);
        painter.setRenderHint(QPainter::Antialiasing, false);
        for (int x = -height(); x < width(); x += pitch)
            painter.drawLine(x, 0, x + height(), height());
    }
}

void ModalOverlay::updateInputRegion()
{
    if (blocksInput && inputExclusions.isEmpty()) {
        clearMask();
        return;
    }
    QRegion region = blocksInput ? QRegion(rect()).subtracted(inputExclusions) : QRegion();
    // The card and arrow retain priority if a handle hit area reaches them.
    region += content->geometry();
    if (!pointer->isHidden()) {
        region += pointer->geometry();
    }
    setMask(region);
}

void ModalOverlay::centerCard()
{
    if (anchor.isEmpty()) {
        // A card taller than the screen pages its rows instead. Cards placed
        // above a keyboard keep their own fitting, and their input stays shown.
        const int room = height() - 2 * int(metrics::notice::sideClearance);
        // Long wrapped descriptions can exceed one page. Use spare landscape
        // width before paging rows, since a single row cannot be split.
        const int availableWidth = width() - 2 * int(metrics::notice::sideClearance);
        if (!pageBeforeWidening && !fitChoiceContents && cardArea.isEmpty() && room > 0
            && content->height() > room && width() > height() && content->width() < availableWidth)
            content->fitToWidth(availableWidth);
        if (!fitChoiceContents && cardArea.isEmpty() && room > 0
            && (content->height() > room || content->property("card_paged").toBool())) {
            content->setProperty("card_paged", true);
            content->fitToHeight(room,
                                 pageBeforeWidening && width() > height() ? availableWidth : 0);
        }
        pointer->hide();
        content->move((cardArea.isEmpty() ? rect() : cardArea).center() - content->rect().center());
        updateInputRegion();
        return;
    }
    const int gap = ui::px(16), inset = ui::px(24);
    const int half = ui::px(16);
    const int left = anchor.left() - content->width() - gap;
    if (anchorSide == AnchorSide::Left && left >= inset) {
        const int x = qBound(inset, left + anchorOffset.x(), anchor.left() - content->width() - 4);
        const int y = qBound(inset, anchor.center().y() - content->height() / 2 + anchorOffset.y(),
                             qMax(inset, height() - content->height() - inset));
        content->move(x, y);
        const int center =
                qBound(y + half + 2, anchor.center().y(), content->geometry().bottom() - half - 2);
        pointer->setProperty("card_left", true);
        const int base = content->geometry().right() - 1;
        pointer->setGeometry(base, center - half, anchor.left() - base, 2 * half);
        pointer->show();
        pointer->raise();
        pointer->update();
        updateInputRegion();
        return;
    }
    pointer->setProperty("card_left", false);
    const int x = qBound(inset, anchor.center().x() - content->width() / 2,
                         qMax(inset, width() - content->width() - inset));
    const int below = anchor.bottom() + gap;
    const int above = anchor.top() - content->height() - gap;
    const int y = anchorSide != AnchorSide::Below && above >= inset ? above
            : below + content->height() <= height() - inset         ? below
                                                                    : above;
    content->move(x, qBound(inset, y, qMax(inset, height() - content->height() - inset)));
    const bool cardBelow = content->y() > anchor.center().y();
    const int center = qBound(content->x() + half + 2, anchor.center().x(),
                              content->geometry().right() - half - 2);
    pointer->setProperty("card_below", cardBelow);
    pointer->setGeometry(center - half,
                         cardBelow ? content->y() - gap : content->geometry().bottom() - 1,
                         2 * half, gap + 2);
    pointer->show();
    pointer->raise();
    pointer->update();
    updateInputRegion();
}

bool ModalOverlay::eventFilter(QObject *object, QEvent *event)
{
    if (object == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    if (object == content && event->type() == QEvent::Resize)
        centerCard();
    return QWidget::eventFilter(object, event);
}

void ModalOverlay::fitCard()
{
    content->fitToWidth(qMin<int>(metrics::notice::cardWidth,
                                  qMax(1, width() - 2 * metrics::notice::sideClearance)));
    centerCard();
}

QRect ModalOverlay::progressUpdateRect(int percent, const QString &message) const
{
    if (!loadingProgress || !isVisible() || !loadingProgress->isVisible()
        || loadingProgress->value() == qBound(0, percent, 100)
        || (!message.isEmpty() && loadingMessage->text() != message)) {
        return {};
    }
    return QRect(loadingProgress->mapTo(window(), QPoint()), loadingProgress->size());
}

void ModalOverlay::setDelayedProgress(bool active, qint64 elapsedMilliseconds, int percent,
                                      const QString &message)
{
    if (!loadingProgress) {
        loadingMessage = content->findChild<QLabel *>("updatingText");
        if (!loadingMessage)
            loadingMessage = content->message(message, "updatingText");
        loadingProgress = new ProgressBar(content);
        loadingProgress->setObjectName("applyingProgress");
        content->rows()->addWidget(loadingProgress);
        loadingProgress->hide();
        setStandardModal(true);
    }
    const bool showBar = active && elapsedMilliseconds >= 1000;
    const bool wasVisible = isVisible();
    const bool changed = loadingProgress->isHidden() == showBar
            || (!message.isEmpty() && loadingMessage->text() != message);
    if (!message.isEmpty())
        loadingMessage->setText(message);
    // Hide before resetting so dismissal paints only the restored page.
    if (!showBar) {
        hide();
        loadingProgress->hide();
    }
    const int value = active ? qBound(0, percent, 100) : 0;
    loadingProgress->setValue(value);
    loadingProgress->setVisible(showBar);
    if (changed)
        fitCard();
    setVisible(showBar);
    if (isVisible() && !wasVisible)
        raise();
}

void ModalOverlay::resizeEvent(QResizeEvent *)
{
    if (fitChoiceContents) {
        fitChoiceContents(true);
    } else if (isStandardModal()) {
        // Qt delivers the first resize before showing the dialog, after its
        // caller has finished adding rows, setting styles and choosing actions.
        fitCard();
    } else {
        centerCard();
    }
}

void ModalOverlay::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && dismissed)
        dismissed();
    event->accept();
}

void ModalOverlay::mousePressEvent(QMouseEvent *event)
{
    event->accept();
}

// The card accepts its own taps, so only a tap on the backdrop arrives here.
void ModalOverlay::mouseReleaseEvent(QMouseEvent *event)
{
    if (dismissed)
        dismissed();
    event->accept();
}

bool ModalOverlay::focusNextPrevChild(bool next)
{
    auto *candidate = focusWidget();
    if (!candidate)
        candidate = this;
    auto *start = candidate;
    do {
        candidate = next ? candidate->nextInFocusChain() : candidate->previousInFocusChain();
        if (candidate != this && isAncestorOf(candidate) && candidate->isVisible()
            && candidate->isEnabled() && (candidate->focusPolicy() & Qt::TabFocus)) {
            candidate->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
            return true;
        }
    } while (candidate != start);
    return true;
}
} // namespace kobalt::ui
