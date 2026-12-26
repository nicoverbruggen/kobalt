#pragma once
#include "ui/controls/icons.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/theme.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QEvent>
#include <QPushButton>
#include <functional>

class QStyleOptionButton;

namespace kobalt::ui {
class Button : public QPushButton
{
public:
    using QPushButton::QPushButton;
    void setPaintMode(ButtonPaintMode mode);
    // Keep the press on screen until the click handler's asynchronous work finishes.
    void holdReleasePaint(bool hold);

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
    bool releasePaintHeld = false;
    ButtonPaintMode mode = ButtonPaintMode::Native;
    QPalette::ColorRole fill = QPalette::Window;
    ButtonIcon configuredIcon;
    Qt::Alignment contentAlignment = Qt::AlignHCenter;
    int iconLabelGap = 0;
    bool iconAboveLabel = false;
    bool hasConfiguredIcon = false, hasIconTheme = false;
    QColor iconInk;
};

QPushButton *makeButton(QWidget *parent, QBoxLayout *layout, const char *name, const QString &text,
                        std::function<void()> action);
} // namespace kobalt::ui
