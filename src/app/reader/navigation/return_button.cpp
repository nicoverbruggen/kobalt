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
        const auto *button = qobject_cast<QPushButton *>(parentWidget());
        // A large interface scale can leave the button only the arrow's cell.
        if (button && button->width() <= int(metrics::chrome::cellWidth))
            return;
        QPainter painter(this);
        painter.setFont(font());
        const bool pressed = button && button->isEnabled() && button->isDown();
        const auto colors = button ? button->palette() : palette();
        painter.setPen(!isEnabled()
                               ? ui::labelInk(this)
                               : colors.color(pressed ? QPalette::Window : QPalette::WindowText));
        const auto bounds = contentsRect().adjusted(margin(), margin(), -margin(), -margin());
        // Font line boxes include padding above and below the visible letters.
        ui::drawOpticalText(painter, bounds.translated(0, metrics::chrome::returnTitleOffset),
                            text(), true);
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

void ReturnButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const bool pressed = isEnabled() && isDown();
    const auto paper = palette().color(QPalette::Window);
    const auto ink = ui::labelInk(this);
    painter.fillRect(rect(), pressed ? ink : paper);
    // Zen mode shows the arrow alone, centered in its cell.
    const QRect iconCell = arrowOnly ? rect() : QRect(0, 0, metrics::chrome::cellWidth, height());
    if (divider)
        ui::paintEdges(painter, rect(), Qt::RightEdge, palette().color(QPalette::Mid));
    qreal letterOffset = 0;
    if (!arrowOnly && !title->text().isEmpty()) {
        const auto word = ui::interfaceInkBounds(title->text(), title->font());
        const auto first = ui::interfaceInkBounds(title->text().left(1), title->font());
        letterOffset = (first.top() + first.bottom() - word.top() - word.bottom()) / 2.0;
    }
    const int top =
            qRound((height() - 1) / 2.0 + letterOffset - (arrowInk.top() + arrowInk.bottom()) / 2.0)
            + int(metrics::chrome::returnArrowOffset);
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
