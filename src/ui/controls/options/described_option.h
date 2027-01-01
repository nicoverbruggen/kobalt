#pragma once
#include "ui/style/theme.h"
#include "ui/style/font_preview.h"
#include "ui/style/private_text.h"
#include <QCheckBox>
#include <QFont>

namespace kobalt::ui {
enum class ControlIcon;

class DescribedOption : public QCheckBox
{
public:
    DescribedOption(const QString &text, const QString &description, QWidget *parent);
    int heightForWidth(int width) const override;
    void setDescription(const QString &text);

    const QString &descriptionText() const { return description; }

    void setFontPreviewSource(const FontPreviewSource &value)
    {
        fontPreview = value;
        update();
    }
    enum class Indicator { Toggle, Square, Radio };

    struct Presentation
    {
        Presentation();
        Indicator indicator = Indicator::Toggle;
        Edges dividers;
        int horizontalInset = 0, minimumRowHeight = 116;
        int labelPixels, descriptionPixels, descriptionPadding;
        QSize indicatorSize;
        // A held row turns the list's pressed gray and fills its radio.
        bool pressedFill = true;
        // The indicator sits before the label instead of after it.
        bool leadingIndicator = false;
        // Align a font-name preview by its visible ink, like the font panel.
        bool opticalLabel = false;
        // Narrow field lists keep the complete label above its sample value.
        bool valueBelowLabel = false;
        bool wrapLabel = false;
        bool balanceDescription = false;
        bool operator==(const Presentation &other) const;
    };

    void setPresentation(const Presentation &value);

    const Presentation &presentation() const { return appearance; }

    // A short value on the right of the label line, before the indicator.
    // It can end with a battery and keep half-width spaces, as the strips do.
    struct ValueStyle
    {
        bool battery = false;
        int percent = -1;
        bool charging = false;
        bool halfSpaces = false;
        qreal opacity = 1.0;
        TextDigits digits = TextDigits::Default;
        QFont sampleFont;
        int sampleWeight = -1;

        bool operator==(const ValueStyle &other) const
        {
            return battery == other.battery && percent == other.percent
                    && charging == other.charging && halfSpaces == other.halfSpaces
                    && opacity == other.opacity && digits == other.digits
                    && sampleFont == other.sampleFont && sampleWeight == other.sampleWeight;
        }
    };

    void setValue(const QString &value);
    void setValue(const QString &value, const ValueStyle &style);
    // A non-interactive thumbnail shares the row's click target.
    void setPreview(QWidget *widget, QSize size);

    QWidget *previewWidget() const { return preview; }

    // An icon before the label, placed like the icons of list action rows.
    enum class IconBranch { None, Parent, Child };
    void setLeadingIcon(ControlIcon icon, IconBranch branch = IconBranch::None);
    // A toggle whose change is still happening: its track takes the dimmed
    // backdrop's diagonal lines, a hollow knob waits on the checked side and
    // taps do nothing until the owner clears it.
    void setBusy(bool value);

    bool busy() const { return changing; }

protected:
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    bool hitButton(const QPoint &position) const override;
    void paintEvent(QPaintEvent *) override;

private:
    Presentation appearance;
    FontPreviewSource fontPreview;
    QString description, value;
    ValueStyle valueStyle;
    QWidget *preview = nullptr;
    QSize previewSize;
    int leadingIcon = -1;
    IconBranch iconBranch = IconBranch::None;
    bool changing = false;
    int iconSpace() const;
    // Large text makes the title line taller by what it adds to the line
    // height; the description moves down with it.
    int labelHeight(int textWidth = 0) const;
    int valueHeight() const;
    // How far a label that stands alone beside its indicator is raised, so
    // its capitals center on the indicator.
    int labelRaise(const QFont &labelFont) const;
    int descriptionTop(int textWidth) const;
    // The title line, before a label that stands alone is raised.
    QRect labelLine() const;
    QFont labelFont() const;
    void placePreview();
};
} // namespace kobalt::ui
