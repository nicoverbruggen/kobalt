#pragma once
#include "ui/controls/buttons/button.h"
#include <QLabel>

namespace kobalt::reader {
class ReturnButton final : public ui::Button
{
public:
    ReturnButton(const QString &caption, QWidget *parent);
    void setCaption(const QString &caption);
    QSize sizeHint() const override;
    void setArrowOnly(bool enabled);
    void setDivider(bool visible);
    void setExitPending(bool pending);

    bool pressedForPaint() const { return exitPending || (isEnabled() && isDown()); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    int labelStart(const QFont &captionFont) const;
    const int glyph = ui::metrics::chrome::backIcon;
    QRect arrowInk;
    QLabel *title = nullptr;
    bool exitPending = false;
    bool paintedDown = false;
    bool arrowOnly = false, divider = false;
};
} // namespace kobalt::reader
