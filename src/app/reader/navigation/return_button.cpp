#include "return_button.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/icons.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/controls/text.h"
#include "ui/controls/labels/interface_label.h"
#include "support/strings.h"
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionButton>

namespace kobalt::reader {
namespace metrics = ui::metrics;
using ui::ControlIcon;

namespace {
class ReturnTitle final : public ui::InterfaceLabel
{
public:
    using ui::InterfaceLabel::InterfaceLabel;

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto *button = static_cast<ReturnButton *>(parentWidget());
        // A large interface scale can leave the button only the arrow's cell.
        if (button->width() <= int(metrics::chrome::cellWidth))
            return;
        QPainter painter(this);
        painter.setFont(font());
        const bool pressed = button->pressedForPaint();
        const auto colors = button->palette();
        painter.setPen(pressed ? colors.color(QPalette::Active, QPalette::Window)
                               : ui::labelInk(this));
        const auto bounds = contentsRect().adjusted(margin(), margin(), -margin(), -margin());
        // Move a quarter of the way from the capital center to the lowercase
        // center. Round once so Back and Library keep the same baseline.
        const QRectF word = ui::interfaceInkBounds(text(), font());
        const QRectF capital = ui::interfaceInkBounds(QStringLiteral("H"), font());
        const QRectF lowercase = ui::interfaceInkBounds(QStringLiteral("x"), font());
        const auto lift = qRound((lowercase.center().y() - capital.center().y()) / 4);
        const auto shift = word.center().y() - capital.center().y() - lift;
        ui::drawOpticalText(painter, QRectF(bounds).translated(0, shift), text(), true);
    }
};

} // namespace

ReturnButton::ReturnButton(const QString &caption, QWidget *parent) : ui::Button(caption, parent)
{
    QImage mask(glyph, glyph, QImage::Format_ARGB32_Premultiplied);
    mask.fill(Qt::transparent);
    QPainter painter(&mask);
    ui::controlIcon(ControlIcon::Back, Qt::black).paint(&painter, mask.rect());
    painter.end();
    for (int y = 0; y < mask.height(); ++y)
        for (int x = 0; x < mask.width(); ++x)
            if (qAlpha(mask.pixel(x, y)))
                arrowInk |= QRect(x, y, 1, 1);

    setObjectName("readingMenuReturn");
    setAccessibleName(caption);
    setFocusPolicy(Qt::NoFocus);
    ui::setLook(this, ui::Look().bare().minimumWidth(0).strong());
    auto *returnRow = new QHBoxLayout(this);
    returnRow->setContentsMargins(0, 0, 0, 0);
    returnRow->setSpacing(0);

    title = new ReturnTitle(caption, this);
    title->setObjectName("readingMenuReturnTitle");
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    title->setAlignment(Qt::AlignCenter);
    title->setContentsMargins(0, 0, metrics::chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::brand(metrics::chrome::titleText).transparent());
    title->ensurePolished();
    returnRow->addSpacing(labelStart(title->font()));
    returnRow->addWidget(title, 1);
    const auto repaintTitle = [title = title] { title->update(); };
    QObject::connect(this, &QPushButton::pressed, title, repaintTitle);
    QObject::connect(this, &QPushButton::released, title, repaintTitle);
}

void ReturnButton::setCaption(const QString &caption)
{
    setText(caption);
    setAccessibleName(caption);
    title->setText(caption);
    layout()->itemAt(0)->spacerItem()->changeSize(labelStart(title->font()), 0, QSizePolicy::Fixed,
                                                  QSizePolicy::Minimum);
    layout()->invalidate();
    updateGeometry();
}

int ReturnButton::labelStart(const QFont &captionFont) const
{
    const int arrowLeft = (int(metrics::chrome::cellWidth) - glyph) / 2;
    return arrowLeft + arrowInk.right() + 1 + int(metrics::chrome::returnLabelGap)
            - ui::interfaceInkBounds(text(), captionFont).left();
}

QSize ReturnButton::sizeHint() const
{
    ensurePolished();
    const auto content = layout() ? layout()->sizeHint() : QSize();
    return { content.width(), qMax(content.height(), int(metrics::chrome::actionHeight)) };
}

// The reader disables input during the save. Keep the press visible until
// the host replaces the menu or the reader needs an answer.
void ReturnButton::setExitPending(bool pending)
{
    if (exitPending == pending)
        return;
    exitPending = pending;
    // Button temporarily disables updates while it delivers the click. A second
    // update of the pressed pixels can stall the save callback on e-ink.
    // A quick tap or a keyboard click may still need its first pressed paint.
    holdReleasePaint(pending && paintedDown && !updatesEnabled());
    update();
    title->update();
}

void ReturnButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const bool pressed = pressedForPaint();
    paintedDown = isEnabled() && isDown();
    const auto paper = palette().color(QPalette::Active, QPalette::Window);
    const auto ink =
            pressed ? palette().color(QPalette::Active, QPalette::WindowText) : ui::labelInk(this);
    painter.fillRect(rect(), pressed ? ink : paper);
    // Zen mode shows the arrow alone, centered in its cell.
    const QRect iconCell = arrowOnly ? rect() : QRect(0, 0, metrics::chrome::cellWidth, height());
    if (divider)
        ui::paintEdges(painter, rect(), Qt::RightEdge, palette().color(QPalette::Mid));
    const int top = qRound((height() - 1 - arrowInk.top() - arrowInk.bottom()) / 2.0);
    const QRect bounds((iconCell.width() - glyph) / 2, top, glyph, glyph);
    if (arrowOnly) {
        const int side = metrics::chrome::cellIcon;
        ui::paintStyledIcon(painter, ui::widgetIconStyle(this), ControlIcon::Back,
                            QRect((width() - side) / 2, (height() - side) / 2, side, side),
                            pressed ? paper : ink);
    } else {
        ui::controlIcon(ControlIcon::Back, pressed ? paper : ink).paint(&painter, bounds);
    }
}

void ReturnButton::setArrowOnly(bool enabled)
{
    if (enabled) {
        title->hide();
        arrowOnly = true;
    } else if (arrowOnly) {
        arrowOnly = false;
        title->show();
        update();
    }
}

void ReturnButton::setDivider(bool visible)
{
    if (divider == visible)
        return;
    divider = visible;
    update();
}
} // namespace kobalt::reader
