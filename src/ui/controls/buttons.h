#pragma once
#include "icons.h"
#include "render/tap_zones.h"
#include "text.h"
#include "widget_traits.h"
#include "ui/style/theme.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QEvent>
#include <QPushButton>
#include <QImage>
#include <functional>

class QStyleOptionButton;

namespace kobalt::ui {
inline bool isHoverEvent(const QEvent *event)
{
    return event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverLeave
            || event->type() == QEvent::HoverMove;
}

class Button : public QPushButton
{
public:
    using QPushButton::QPushButton;
    void setPaintMode(ButtonPaintMode mode);

    // Content stays vertically centered in either horizontal alignment.
    void setContentAlignment(Qt::Alignment alignment)
    {
        const auto next = alignment.testFlag(Qt::AlignLeft) ? Qt::AlignLeft : Qt::AlignHCenter;
        if (contentAlignment == next)
            return;
        contentAlignment = next;
        update();
    }

    void clearIconConfiguration();

    void setFill(QPalette::ColorRole role)
    {
        if (fill == role)
            return;
        fill = role;
        update();
    }

    ButtonPaintMode paintMode() const { return mode; }

    void setIconConfiguration(ButtonIcon configuration);

    const ButtonIcon *iconConfiguration() const
    {
        return hasConfiguredIcon ? &configuredIcon : nullptr;
    }

    void refreshIcon();

    void setIconLabelGap(int pixels)
    {
        if (iconLabelGap == pixels) {
            return;
        }
        iconLabelGap = pixels;
        update();
    }

    // With a gap set, draw the icon centred above the label, as the bottom
    // tabs do, instead of beside it.
    void setIconAboveLabel(bool above)
    {
        if (iconAboveLabel == above) {
            return;
        }
        iconAboveLabel = above;
        update();
    }

    bool isIconAboveLabel() const { return iconAboveLabel; }

    // Under a Kobalt root, the size of the label and icon in the button's
    // look: its box sizes, padding and borders. Elsewhere, the host style's.
    QSize sizeHint() const override;

protected:
    // Under a Kobalt root, the box and label of the button's look; elsewhere,
    // the host style's push button. Clear the option's text and icon to draw
    // only the box.
    void drawPushButton(QPainter &painter, const QStyleOptionButton &option) const;
    // The rectangle inside the padding and borders.
    QRect labelRect(const QStyleOptionButton &option) const;
    QSize sizeForContents(const QSize &contents, const QStyleOptionButton &option) const;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void initStyleOption(QStyleOptionButton *option) const override;
#else
    void initStyleOption(QStyleOptionButton *option) const;
#endif
    bool event(QEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    ButtonPaintMode mode = ButtonPaintMode::Native;
    QPalette::ColorRole fill = QPalette::Window;
    ButtonIcon configuredIcon;
    Qt::Alignment contentAlignment = Qt::AlignHCenter;
    int iconLabelGap = 0;
    bool iconAboveLabel = false;
    bool hasConfiguredIcon = false, hasIconTheme = false;
    QColor iconInk;
};

// The rail and the section list share a button. Changing its displayed text
// must not discard the original capitalization or the icon used for tinting.
class TabButton final : public Button
{
public:
    TabButton(const QString &label, ControlIcon glyph, QWidget *parent)
        : Button(label, parent), label(label), glyph(glyph)
    {
    }

    const QString label;
    const ControlIcon glyph;
};

class ActionButton : public Button, public WidgetTraits
{
public:
    explicit ActionButton(QWidget *parent) : Button(parent), WidgetTraits(this) { }

    ActionButton(const QString &text, QWidget *parent)
        : Button(text, parent), WidgetTraits(this) { }
};

// A selectable diagram of the actual page hit regions, with a label below it.
// A list strip's caption that opens choices: the choice's name in capitals
// and a chevron, as the Library's sort. Busy shows scan progress beside it;
// plain names the view, with no choices to open.
class CaptionDropdown : public Button
{
public:
    explicit CaptionDropdown(QWidget *parent);
    bool open = false, busy = false, plain = false;
    // A small line above the value, such as "Sort by". Empty draws the value
    // alone.
    QString label;
    // The scan progress beside the caption, or zero when it is hidden.
    int progressWidth = 0;
    // Whether the caption fits beside scan progress this wide.
    bool fitsBeside(int progress) const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    static QFont labelFont();
};

class TapZoneButton : public Button
{
public:
    TapZoneButton(tapZones::Layout layout, tapZones::MenuTap menuTap, bool rightToLeft,
                  QWidget *parent);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    tapZones::Layout layout;
    tapZones::MenuTap menuTap;
    bool rightToLeft;
};

class BackButton : public Button
{
public:
    using Button::Button;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;
};

class ElidingButton : public Button
{
public:
    using Button::Button;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;
};

class StepButton : public Button
{
public:
    StepButton(ControlIcon icon, QWidget *parent);

protected:
    bool hitButton(const QPoint &point) const override;
    void paintEvent(QPaintEvent *) override;

private:
    QIcon normal, pressed;
};

class DropdownButton : public Button
{
public:
    explicit DropdownButton(QWidget *parent);

    // A forward button opens another page instead of a list, so it shows a
    // right chevron or the supplied action icon in place of the arrow.
    void setForward(bool value, ControlIcon icon = ControlIcon::Next)
    {
        if (forward == value && forwardIcon == icon)
            return;
        forward = value;
        forwardIcon = icon;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override;

    virtual QFont labelFont() const { return font(); }

    virtual bool opticalLabel() const { return false; }

    virtual SampleAppearance sampleAppearance() const { return {}; }

private:
    bool forward = false;
    ControlIcon forwardIcon = ControlIcon::Next;
};

class FontButton : public DropdownButton
{
public:
    explicit FontButton(QWidget *parent);
    void setFace(const QString &face);
    QString resolvedFace() const;

    void setAppearance(const SampleAppearance &value)
    {
        if (appearance == value)
            return;
        appearance = value;
        update();
    }

protected:
    QFont labelFont() const override { return sample; }

    bool opticalLabel() const override { return true; }

    SampleAppearance sampleAppearance() const override { return appearance; }

private:
    QFont sample;
    SampleAppearance appearance;
};

// Caption rows and list actions retain their different text and icon placement.
class CaptionButton : public Button
{
public:
    enum class Presentation { Caption, ListAction, ToolbarAction, CompactAction };
    CaptionButton(ControlIcon icon, QWidget *parent);
    CaptionButton(Presentation presentation, QWidget *parent);
    QSize sizeHint() const override;
    static int compactActionWidth(const QString &label);

    Presentation presentation() const { return mode; }

    void setCaption(const QString &caption)
    {
        if (note == caption)
            return;
        note = caption;
        if (!description.isEmpty())
            updateGeometry();
        update();
    }

    enum class DescriptionStyle { Standard, Compact, Information };
    void setDescription(const QString &text, DescriptionStyle style = DescriptionStyle::Standard);

    void setValueCaption(bool enabled)
    {
        valueCaption = enabled;
        update();
    }

    bool hasHeightForWidth() const override { return !description.isEmpty(); }

    int heightForWidth(int width) const override;

    QString caption() const { return note; }

    // Typeface rows reserve an Aa sample before their chevron.
    void setTypefacePreview(const QString &face);

    void setSample(QWidget *sample);

    QWidget *sample() const { return rowSample; }

    QString typefacePreview() const { return previewFace; }

    Edges rules() const { return rule; }

    void setRule(Edges edges)
    {
        if (rule == edges)
            return;
        rule = edges;
        update();
    }

    void setChevron(bool shown)
    {
        if (chevron == shown)
            return;
        chevron = shown;
        update();
    }

    // List actions have an optional icon; caption rows retain their required glyph.
    void setIconVisible(bool shown)
    {
        if (mode != Presentation::ListAction || iconVisible == shown)
            return;
        iconVisible = shown;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Presentation mode;
    ControlIcon glyph = ControlIcon::Link;
    QString note, previewFace, description;
    DescriptionStyle descriptionStyle = DescriptionStyle::Standard;
    QWidget *rowSample = nullptr;
    QFont previewFont;
    int previewDensity = 0;
    Edges rule;
    bool chevron = false, iconVisible = true, valueCaption = false;
    // The width of the row sample or typeface preview, or 0 without one.
    int previewWidth() const;
};

CaptionButton *makeCaptionButton(QWidget *parent, QBoxLayout *layout, const char *name,
                                 const QString &text, std::function<void()> action);

CaptionButton *listAction(QWidget *parent, QBoxLayout *rows, const char *name, const QString &label,
                          std::function<void()> action, bool wrap = false,
                          int rowHeight = metrics::chrome::listActionHeight);

// The hit area follows the widget's bounds. Contents margins position the smaller visible mark.
class DismissButton : public Button
{
public:
    explicit DismissButton(QWidget *parent) : Button(parent) { }

protected:
    void paintEvent(QPaintEvent *) override;
};

// A header or pager cell: an icon, or an uppercase label with a chevron. It has
// a rule on its inner side and fills with ink while pressed, like a tab.
class CellButton : public Button
{
public:
    CellButton(ControlIcon icon, QWidget *parent, int iconPixels = metrics::chrome::cellIcon);

    void setDropdownIndicator(bool value)
    {
        if (dropdownIndicator == value)
            return;
        dropdownIndicator = value;
        updateGeometry();
        update();
    }

    void setCircular(bool value)
    {
        circular = value;
        update();
    }

    void setGrayPress(bool value)
    {
        grayPress = value;
        update();
    }

    void setGlyph(ControlIcon icon)
    {
        if (glyph != icon) {
            glyph = icon;
            update();
        }
    }

    // Optional bounded alpha mask, tinted by the same palette as built-in icons.
    void setGlyphMask(const QImage &mask)
    {
        if (glyphMask.cacheKey() != mask.cacheKey()) {
            glyphMask = mask;
            update();
        }
    }

    void setRule(Edges edges)
    {
        rule = edges;
        update();
    }

    void setTrailingInset(int pixels)
    {
        pixels = qMax(0, pixels);
        if (trailingInset == pixels)
            return;
        trailingInset = pixels;
        updateGeometry();
        update();
    }

    int widthForLabel(int maximumWidth) const;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;
    void paintCell(bool fillWhenChecked, int glyphOffset = 0);

private:
    ControlIcon glyph;
    QImage glyphMask;
    int iconPixels;
    Edges rule;
    bool dropdownIndicator = false;
    bool circular = false;
    bool grayPress = false;
    int trailingInset = metrics::chrome::inset;
};

// A header icon with a separate checkbox at the lower right.
class CheckCellButton final : public CellButton
{
public:
    CheckCellButton(ControlIcon icon, QWidget *parent);

protected:
    void paintEvent(QPaintEvent *) override;
};

QPushButton *makeButton(QWidget *parent, QBoxLayout *layout, const char *name, const QString &text,
                        std::function<void()> action);

} // namespace kobalt::ui
