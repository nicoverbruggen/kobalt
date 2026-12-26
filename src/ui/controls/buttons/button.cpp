#include "button.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QtMath>
#include <QStyle>
#include <QStyleOptionButton>
#include <utility>
#include "tab_button.h"
#include "ui/input/hover.h"

namespace kobalt::ui {
void Button::initStyleOption(QStyleOptionButton *option) const
{
    QPushButton::initStyleOption(option);
    // Keep keyboard focus without drawing Nickel's focus frame on reader buttons.
    option->state &= ~QStyle::State_HasFocus;
}

void Button::holdReleasePaint(bool hold)
{
    if (releasePaintHeld == hold)
        return;
    releasePaintHeld = hold;
    setUpdatesEnabled(!hold);
}

void Button::mouseReleaseEvent(QMouseEvent *event)
{
    // Qt repaints the released button synchronously before emitting clicked.
    // Queue that paint with the panel changes made by the click handler.
    const bool enabled = updatesEnabled();
    if (enabled)
        setUpdatesEnabled(false);
    QPointer<Button> alive(this);
    QPointer<QWidget> parent = parentWidget();
    const QRect oldGeometry = geometry();
    const bool visible = isVisible();
    QPushButton::mouseReleaseEvent(event);
    if (alive && enabled && !alive->releasePaintHeld)
        alive->setUpdatesEnabled(true);
    // Hiding a button while its updates are disabled can leave its pressed
    // background behind. Queue that exposed area with the destination view.
    if (enabled && visible && parent && (!alive || !alive->isVisible()))
        parent->update(oldGeometry);
}

void Button::drawPushButton(QPainter &painter, const QStyleOptionButton &option) const
{
    if (!looked(this)) {
        style()->drawControl(QStyle::CE_PushButton, &option, &painter, this);
        return;
    }
    const auto box = buttonBox(this);
    paintButtonBox(painter, this, box);
    if (isEnabled() || option.icon.isNull()) {
        paintButtonLabel(painter, this, box, option);
        return;
    }
    // Qt would fade a disabled icon; give it the label's solid ink instead.
    auto label = option;
    label.icon = tintedIcon(option.icon, option.iconSize, toneColor(this, box.ink));
    paintButtonLabel(painter, this, box, label);
}

QRect Button::labelRect(const QStyleOptionButton &option) const
{
    if (!looked(this))
        return style()->subElementRect(QStyle::SE_PushButtonContents, &option, this);
    return buttonBox(this).contents;
}

QSize Button::sizeForContents(const QSize &contents, const QStyleOptionButton &option) const
{
    if (!looked(this))
        return style()->sizeFromContents(QStyle::CT_PushButton, &option, contents, this);
    return buttonSize(this, contents);
}

QSize Button::sizeHint() const
{
    if (!looked(this))
        return QPushButton::sizeHint();
    // The contents that QPushButton measures, without the host style's margins.
    ensurePolished();
    QStyleOptionButton option;
    initStyleOption(&option);
    int width = 0, height = 0;
    if (!icon().isNull()) {
        width += option.iconSize.width() + 4;
        height = option.iconSize.height();
    }
    const bool empty = text().isEmpty();
    const auto measured =
            fontMetrics().size(Qt::TextShowMnemonic, empty ? QStringLiteral("XXXX") : text());
    if (!empty || !width)
        width += measured.width();
    if (!empty || !height)
        height = qMax(height, measured.height());
    return sizeForContents(QSize(width, height), option);
}

void Button::setPaintMode(ButtonPaintMode value)
{
    if (mode == value)
        return;
    mode = value;
    update();
}

bool Button::event(QEvent *event)
{
    // Qt repaints a hover-tracking widget when a pointer enters or leaves it.
    // Reader buttons draw no hover state, so that repaint would only refresh
    // unchanged pixels, for example a toolbar button when a drag starts.
    if (isHoverEvent(event))
        return true;
    return QPushButton::event(event);
}

void Button::paintEvent(QPaintEvent *)
{
    if (mode == ButtonPaintMode::Native) {
        if (iconLabelGap || contentAlignment == Qt::AlignLeft
            || (!icon().isNull() && !text().isEmpty())) {
            QStyleOptionButton option;
            initStyleOption(&option);
            option.text.clear();
            option.icon = QIcon();
            QPainter painter(this);
            drawPushButton(painter, option);
            const bool primary = WidgetTraits::isPrimaryAction(this);
            // Ordinary actions use a gray pressed fill and keep their ink.
            // Checkable controls, keyboard keys and primary actions use inverted content.
            const bool invertPressed = isCheckable() || WidgetTraits::invertsOnPress(this);
            const bool active = isEnabled()
                    && (primary ? !isDown() : invertPressed && (isChecked() || isDown()));
            const auto colors = primary
                    ? readerPalette(palette(), darkTheme(this), interfacePalette(this))
                    : palette();
            painter.setPen(
                    !isEnabled() ? labelInk(this)
                                 : colors.color(active ? QPalette::Window : QPalette::WindowText));
            painter.setFont(font());
            const int labelWidth = interfaceTextWidth(text(), font());
            const QSize glyph = icon().isNull() ? QSize(0, 0) : iconSize();
            const int gap = text().isEmpty() || icon().isNull()
                    ? 0
                    : (iconLabelGap ? iconLabelGap : px(12));
            const auto paintIcon = [&](const QRect &area) {
                if (const auto *tab = dynamic_cast<const TabButton *>(this); tab && isEnabled()) {
                    paintStyledIcon(painter, widgetIconStyle(this), tab->glyph, area,
                                    painter.pen().color(), tabIconColor(this));
                    return;
                }
                if (!isEnabled())
                    paintTintedIcon(painter, icon(), area, painter.pen().color());
                else
                    icon().paint(&painter, area, Qt::AlignCenter, QIcon::Normal,
                                 active ? QIcon::On : QIcon::Off);
            };
            if (iconAboveLabel) {
                // Capitals' height is the label's ink, so the icon and that
                // ink centre as one group, as in the bottom tabs.
                const int capital = interfaceInkBounds(QStringLiteral("H"), font()).height();
                const int top = (height() - iconSize().height() - gap - capital) / 2;
                const QRect area((width() - iconSize().width()) / 2, top, iconSize().width(),
                                 iconSize().height());
                paintIcon(area);
                drawOpticalText(painter, QRect(0, area.bottom() + 1 + gap, width(), capital),
                                text(), true);
                return;
            }
            const int left = contentAlignment == Qt::AlignLeft
                    ? qMax(int(px(24)), labelRect(option).left())
                    : (width() - glyph.width() - gap - labelWidth) / 2;
            paintIcon(QRect(left, (height() - glyph.height()) / 2, glyph.width(), glyph.height()));
            drawOpticalText(painter, QRect(left + glyph.width() + gap, 0, labelWidth, height()),
                            text(), true);
            return;
        }
        QStyleOptionButton option;
        initStyleOption(&option);
        QPainter painter(this);
        if (needsPrivateText(text(), font())) {
            option.text.clear();
            drawPushButton(painter, option);
            painter.setFont(font());
            // The stylesheet can keep the normal text color on a selected or pressed
            // control. Match the ink to the background painted above.
            const bool primary = WidgetTraits::isPrimaryAction(this);
            const bool segment = property("segment_first").isValid();
            const bool invertPressed = segment || WidgetTraits::invertsOnPress(this);
            const bool inverted = invertPressed ? isChecked() || isDown() : primary && !isDown();
            const auto colors = primary || invertPressed
                    ? readerPalette(palette(), darkTheme(this), interfacePalette(this))
                    : palette();
            painter.setPen(!isEnabled() ? labelInk(this)
                                        : colors.color(inverted ? QPalette::Window
                                                                : QPalette::WindowText));
            if (property("keyboard.character").isValid() || property("keyboard.accent").isValid()) {
                const auto glyph = renderPrivateText(text(), font());
                // Use the same font line for every key, including fallback symbols.
                const auto line = measurePrivateTextLayout(QStringLiteral("H"), font());
                const int baseline = (height() - line.lineHeight) / 2 + line.lineAscent;
                painter.drawImage(QPoint((width() - glyph.advance) / 2, baseline) + glyph.origin,
                                  tintedPrivateText(glyph.image, painter.pen().color()));
            } else if (segment) {
                const auto label = elidePrivateText(text(), font(), width());
                if (property("segment_line_centered").toBool())
                    drawLineCenteredText(painter, rect(), label, Qt::AlignHCenter);
                else
                    drawSegmentPrivateText(painter, rect(), label);
            } else
                drawOpticalText(painter, rect(), text(), true);
        } else {
            // Qt treats an ampersand as a mnemonic marker when it paints the label.
            if (option.text == QLatin1String("&"))
                option.text = QStringLiteral("&&");
            drawPushButton(painter, option);
        }
        return;
    }
    QPainter painter(this);
    const bool active = isEnabled() && (isChecked() || isDown());
    const auto ink = labelInk(this);
    const auto paper = fill == QPalette::Midlight ? sectionColor(this) : palette().color(fill);
    const bool toolbar =
            mode == ButtonPaintMode::ToolbarSquare || mode == ButtonPaintMode::ToolbarCell;
    if (toolbar) {
        painter.fillRect(rect(), paper);
        if (active) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(ink);
            const int diameter = qMin(width(), height());
            painter.drawRect(mode == ButtonPaintMode::ToolbarCell
                                     ? QRectF(rect())
                                     : QRectF((width() - diameter) / 2.0,
                                              (height() - diameter) / 2.0, diameter, diameter));
        }
    } else {
        paintButtonShape(painter, rect(), paper, active ? ink : paper,
                         isEnabled() ? themeColors(paper == Qt::black).outline
                                     : palette().color(QPalette::Midlight));
    }
    painter.setPen(active ? paper : ink);
    if (!text().isEmpty()) {
        painter.setFont(font());
        drawOpticalText(painter, toolbar ? rect() : rect().adjusted(px(8), px(4), -px(8), -px(4)),
                        text(), contentAlignment != Qt::AlignLeft);
    } else {
        // Toolbar cells keep their size; large text can enlarge their icons.
        const QSize glyph = toolbar ? iconSize() * detail::iconScale : iconSize();
        const QRect bounds((width() - glyph.width()) / 2, (height() - glyph.height()) / 2,
                           glyph.width(), glyph.height());
        const auto style = toolbar && hasConfiguredIcon ? widgetIconStyle(this) : IconStyle::Plain;
        // A disabled styled icon keeps its shape in the disabled label ink.
        if (style != IconStyle::Plain) {
            paintStyledIcon(painter, style, configuredIcon.glyph, bounds, active ? paper : ink);
        } else if (!isEnabled()) {
            paintTintedIcon(painter, icon(), bounds, ink);
        } else {
            icon().paint(&painter, bounds, Qt::AlignCenter, QIcon::Normal,
                         active ? QIcon::On : QIcon::Off);
        }
    }
}

QPushButton *makeButton(QWidget *parent, QBoxLayout *layout, const char *name, const QString &text,
                        std::function<void()> action)
{
    auto *button = new Button(text, parent);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    if (layout)
        layout->addWidget(button);
    QObject::connect(button, &QPushButton::clicked, parent, std::move(action));
    return button;
}

void Button::setIconConfiguration(ButtonIcon configuration)
{
    if (!hasConfiguredIcon || !(configuredIcon == configuration)) {
        configuredIcon = configuration;
        hasConfiguredIcon = true;
        hasIconTheme = false;
    }
    refreshIcon();
}

void Button::clearIconConfiguration()
{
    hasConfiguredIcon = hasIconTheme = false;
    setIcon({});
}

void Button::refreshIcon()
{
    if (!hasConfiguredIcon)
        return;
    const auto &colors = themeColors(this);
    if (hasIconTheme && iconInk == colors.ink)
        return;
    const auto &configuration = configuredIcon;
    setIcon(configuredButtonIcon(configuration, colors.ink, colors.paper));
    iconInk = colors.ink;
    hasIconTheme = true;
}
} // namespace kobalt::ui
