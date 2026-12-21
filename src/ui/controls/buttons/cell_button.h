#pragma once
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QEvent>
#include <QImage>

#include "button.h"

namespace kobalt::ui {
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
        if (rule == edges)
            return;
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
    void paintCell(bool fillWhenChecked, int glyphOffset = 0,
                   IconRendition rendition = IconRendition::OriginalAsset);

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
} // namespace kobalt::ui
