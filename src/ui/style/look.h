#pragma once
#include "fonts.h"
#include "metrics.h"
#include <QMargins>
#include <QMetaType>
#include <QVariant>
#include <QWidget>
#include <QString>
#include <Qt>

class QColor;
class QPainter;
class QPushButton;
class QRect;
class QSize;
class QStyleOptionButton;

namespace kobalt::ui {
// A theme color. Looks name tones, not colors, so a theme change can apply
// them again.
enum class Tone : quint8 {
    Inherit,
    Paper,
    Ink,
    // Captions and notes: plain ink in light, because grey text is dithered on
    // e-ink, and the secondary ink in dark.
    Caption,
    // The secondary ink in both themes.
    Note,
    // The gray of some rules and borders, which the palette's Mid role holds.
    Disabled,
    // The solid ink of a disabled control's label and icon.
    DisabledLabel,
    Pressed,
    Divider,
    Outline,
    SwipeCaption,
    Transparent,
};

enum class Face : quint8 { Inherit, Interface, Chrome, Brand, HeaderFooter, Named };

// The fill, ink and border of a push button in one state. Inherit keeps the
// tone of the state before it: normal, checked, pressed, then disabled.
struct StateTones
{
    Tone fill = Tone::Inherit, ink = Tone::Inherit, border = Tone::Inherit;

    bool operator==(const StateTones &other) const
    {
        return fill == other.fill && ink == other.ink && border == other.border;
    }
};

// A border color per side; Inherit takes the look's border tone.
struct SideTones
{
    Tone left = Tone::Inherit, top = Tone::Inherit, right = Tone::Inherit, bottom = Tone::Inherit;

    bool operator==(const SideTones &other) const
    {
        return left == other.left && top == other.top && right == other.right
                && bottom == other.bottom;
    }
};

// How Kobalt draws one widget's text and box. Unset fields keep what the
// widget's ancestors give it, down from its Kobalt root; see styleRoot().
// Sizes and widths are pixels; box sizes are of the content box, so padding
// and border widths add to them, as they did in the style sheets.
struct Look
{
    Face face = Face::Inherit;
    QString family; // Face::Named only
    int pixels = 0; // 0 keeps the inherited size
    qint8 bold = -1, italic = -1;
    Tone ink = Tone::Inherit, fill = Tone::Inherit, border = Tone::Inherit;
    // Unset margins are {-1, -1, -1, -1}.
    QMargins padding{ -1, -1, -1, -1 }, borders{ -1, -1, -1, -1 };
    int minWidth = -1, maxWidth = -1, minHeight = -1, maxHeight = -1;
    // The corner radius of the box, or -1 for square corners.
    int radius = -1;
    // Dashed borders instead of solid ones; -1 keeps the inherited style.
    qint8 dashed = -1;
    SideTones sides;
    // Left-aligned push button labels; 0 keeps the inherited alignment.
    Qt::Alignment align;
    StateTones checked, pressed, disabled;
    // A checked and disabled button, over the disabled tones.
    StateTones checkedDisabled;

    Look &size(int value)
    {
        pixels = value;
        return *this;
    }

    Look &strong(bool value = true)
    {
        bold = value;
        return *this;
    }

    Look &slanted(bool value = true)
    {
        italic = value;
        return *this;
    }

    Look &typeface(Face value, const QString &name = {})
    {
        face = value;
        family = name;
        return *this;
    }

    Look &inked(Tone value)
    {
        ink = value;
        return *this;
    }

    Look &filled(Tone value)
    {
        fill = value;
        return *this;
    }

    Look &transparent() { return filled(Tone::Transparent); }

    Look &padded(int vertical, int horizontal)
    {
        padding = QMargins(horizontal, vertical, horizontal, vertical);
        return *this;
    }

    Look &padded(int all) { return padded(all, all); }

    Look &edged(const QMargins &widths, Tone tone = Tone::Inherit)
    {
        borders = widths;
        if (tone != Tone::Inherit)
            border = tone;
        return *this;
    }

    Look &edged(int width, Tone tone = Tone::Inherit)
    {
        return edged(QMargins(width, width, width, width), tone);
    }

    Look &unedged() { return edged(0); }

    // One side's color, where it differs from the others.
    Look &sideTone(Qt::Edge edge, Tone tone)
    {
        (edge == Qt::LeftEdge            ? sides.left
                 : edge == Qt::TopEdge   ? sides.top
                 : edge == Qt::RightEdge ? sides.right
                                         : sides.bottom) = tone;
        return *this;
    }

    Look &heights(int minimum, int maximum = -1)
    {
        minHeight = minimum;
        maxHeight = maximum;
        return *this;
    }

    Look &fixedHeight(int value) { return heights(value, value); }

    Look &widths(int minimum, int maximum = -1)
    {
        minWidth = minimum;
        maxWidth = maximum;
        return *this;
    }

    Look &minimumHeight(int value)
    {
        minHeight = value;
        return *this;
    }

    Look &maximumHeight(int value)
    {
        maxHeight = value;
        return *this;
    }

    Look &minimumWidth(int value)
    {
        minWidth = value;
        return *this;
    }

    Look &maximumWidth(int value)
    {
        maxWidth = value;
        return *this;
    }

    // Secondary text: plain ink in light, the secondary ink in dark.
    Look &captionInk() { return inked(Tone::Caption); }

    Look &dashedBorder(bool value = true)
    {
        dashed = value;
        return *this;
    }

    Look &rounded(int value)
    {
        radius = value;
        return *this;
    }

    Look &leftAligned()
    {
        align = Qt::AlignLeft;
        return *this;
    }

    // A push button with no border, padding or minimum height of its own.
    Look &bare() { return unedged().padded(0).minimumHeight(0); }

    // Fields set in `over` replace the ones here.
    void merge(const Look &over);
    bool operator==(const Look &other) const;

    bool operator!=(const Look &other) const { return !(*this == other); }
};

// Looks for the descendants of a container, as a style sheet's type rules
// did: `all` reaches every descendant, then `labels` and `buttons` reach
// QLabel and QPushButton descendants.
struct ChildLooks
{
    Look all, labels, buttons;

    bool operator==(const ChildLooks &other) const
    {
        return all == other.all && labels == other.labels && buttons == other.buttons;
    }
};

// A look is always applied last. A polish under a host's style sheet sets the
// sheet's palette and font, and an unpolish gives back the palette and font
// of the polish before it, so nothing may polish a looked widget after its
// look without applying the look again. Kobalt applies looks when a widget's
// parent hears it was polished, after each style change, and after its own
// polishes; code outside looks calls repolish(), never the style's unpolish
// and polish.
//
// Gives `root` and every widget under it Kobalt's defaults: the interface
// family at regular weight, paper behind exact QWidget, QFrame and QDialog
// widgets, body-size labels and push buttons, and push buttons with a
// padding, a minimum height and a pressed fill. Widgets take their looks
// when Qt polishes them. Call it before the root's children exist.
// `extra` adds to those defaults, as a second sheet on the root did.
void styleRoot(QWidget *root, const ChildLooks &extra = {});
// Called with each new Kobalt root, before Qt polishes it. A host uses it to
// keep its own scaling out of Kobalt's windows; see native_font_scale.h.
void setStyleRootHook(void (*hook)(QWidget *root));
// The widget's own look. Applies at once if the widget is already polished.
void setLook(QWidget *widget, const Look &look);
// Looks for the widgets under `widget`, applied when they are polished.
void setChildLooks(QWidget *widget, const ChildLooks &looks);
// The same look for the widget and everything under it.
void setTreeLook(QWidget *widget, const Look &look);
Look ownLook(const QWidget *widget);
// What applies to the widget after its ancestors' looks and its own.
Look resolvedLook(const QWidget *widget);
// Whether the widget has a look: its own, a child look of an ancestor, or a
// Kobalt root above it.
bool looked(const QWidget *widget);
// Applies the resolved look again: fonts, text colors, background, sizes.
// Call it after a font or theme change for widgets that are already polished.
void restyle(QWidget *widget);
void restyleTree(QWidget *root);
// Use only when the caller will apply the palette to every non-native child
// immediately afterwards. The reset sheet can then leave their looks to that pass.
void applyReaderRootPalette(QWidget *root, const QPalette &colors);
// Polishes the widget again with its current style, then applies its look.
void repolish(QWidget *widget);
// Keeps every widget's font under `window` unhinted; see keepInterfaceUnhinted().
void keepUnhinted(QWidget *window);
inline constexpr auto styleRootProperty = "kobalt_style_root";

// Whether the widget is under a root that styleRoot() set up. Inline, so
// host code can ask without linking the looks.
inline bool styled(const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget())
        if (widget->property(styleRootProperty).toBool())
            return true;
    return false;
}

QColor toneColor(const QWidget *widget, Tone tone);

// A push button's box as its look describes it, in its current state.
struct ButtonBox
{
    QRect contents;
    QMargins borders;
    SideTones sides;
    int radius = 0;
    Tone fill = Tone::Transparent, ink = Tone::Ink, border = Tone::Transparent;
    Qt::Alignment align = Qt::AlignHCenter;
};

ButtonBox buttonBox(const QPushButton *button);
// Paints a fill under borders of these widths, as a style sheet's box did,
// with rounded corners when the radius is positive.
void paintBox(QPainter &painter, const QWidget *widget, const QRect &rect, Tone fill,
              const QMargins &borders, Tone border, int radius = 0, bool dashed = false,
              const SideTones &sides = {});
// Paints the fill and border of the button's box.
void paintButtonBox(QPainter &painter, const QPushButton *button, const ButtonBox &box);
// Paints the label and icon in the box's contents, in the box's ink.
void paintButtonLabel(QPainter &painter, const QPushButton *button, const ButtonBox &box,
                      QStyleOptionButton option);
// Whether the host runs every widget through an application style sheet, as
// Nickel does on firmware 4 and 6.
bool hostSheet();
// The size hint of a push button with these contents, as Kobalt's looks
// size it: contents clamped to the look's sizes, plus padding and borders.
QSize buttonSize(const QPushButton *button, const QSize &contents);

// The looks that the shared style sheet sources described.
namespace looks {
// A size, and bold when asked. Regular weight comes from the root.
inline Look font(int pixels, bool bold = false)
{
    Look look;
    look.size(pixels);
    if (bold)
        look.strong();
    return look;
}

inline Look brand(int pixels, bool italic = false)
{
    return Look().typeface(Face::Brand).size(pixels).strong(false).slanted(italic);
}

// Caption labels also need captionFont() for their spacing and capitals.
inline Look caption(int pixels = metrics::chrome::captionText)
{
    return Look()
            .typeface(Face::Chrome)
            .size(pixels)
            .strong(false)
            .transparent()
            .unedged()
            .inked(Tone::Caption);
}

// Joined boxes; the first one also draws its left edge.
inline Look segment(bool first)
{
    const int border = metrics::control::border;
    Look look;
    look.fixedHeight(metrics::control::segmentHeight)
            .padded(metrics::control::segmentVerticalPadding,
                    metrics::control::segmentHorizontalPadding)
            .edged(QMargins(first ? border : 0, border, border, border), Tone::Ink)
            .filled(Tone::Paper)
            .inked(Tone::Ink)
            .size(metrics::text::secondary);
    look.checked = { Tone::Ink, Tone::Paper, Tone::Inherit };
    look.pressed = { Tone::Ink, Tone::Paper, Tone::Inherit };
    return look;
}

inline Look outlined()
{
    Look look;
    look.heights(metrics::control::outlinedHeight)
            .padded(metrics::control::outlinedVerticalPadding,
                    metrics::control::outlinedHorizontalPadding)
            .edged(metrics::control::border, Tone::Outline);
    look.pressed.fill = Tone::Pressed;
    return look;
}

// Disabled push buttons all take paper, the disabled label ink and a
// pressed-paper border; see resolvedLook().
inline Look primary()
{
    auto look = outlined().filled(Tone::Ink).inked(Tone::Paper);
    look.pressed = { Tone::Pressed, Tone::Ink, Tone::Inherit };
    return look;
}

inline Look tab(bool first)
{
    const int border = metrics::settings::tabBorder;
    Look look;
    look.heights(metrics::settings::tabHeight)
            .padded(metrics::settings::tabVerticalPadding, metrics::settings::tabHorizontalPadding)
            .edged(QMargins(first ? border : 0, border, border, border), Tone::Disabled)
            .filled(Tone::Pressed);
    look.checked = { Tone::Ink, Tone::Paper, Tone::Inherit };
    look.pressed.fill = Tone::Disabled;
    return look;
}

// Labels and actions in a pop-up card.
inline ChildLooks popup()
{
    ChildLooks looks;
    looks.labels.filled(Tone::Paper).inked(Tone::Ink).unedged().size(metrics::chrome::labelText);
    looks.buttons.filled(Tone::Paper)
            .inked(Tone::Ink)
            .size(metrics::chrome::labelText)
            .padded(metrics::control::outlinedVerticalPadding,
                    metrics::control::outlinedHorizontalPadding)
            .heights(metrics::control::outlinedHeight)
            .edged(metrics::control::border, Tone::Outline);
    looks.buttons.pressed.fill = Tone::Pressed;
    return looks;
}
} // namespace looks
} // namespace kobalt::ui

Q_DECLARE_METATYPE(kobalt::ui::Look)
Q_DECLARE_METATYPE(kobalt::ui::ChildLooks)
