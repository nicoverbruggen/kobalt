#pragma once
#include <QBoxLayout>
#include <QPointer>
#include <QTimer>

#include "modal_overlay.h"

namespace kobalt::ui {
// Brief, nonblocking confirmation anchored to the button that caused it.
class ButtonFeedback final : public ModalOverlay
{
public:
    explicit ButtonFeedback(QWidget *parent);

    struct Placement
    {
        AnchorSide side;
        QRect area;
        QPoint sideOffset;
    };

    void showFor(QWidget *button, const QString &text,
                 const Placement &placement = { AnchorSide::Above, {}, {} });
    void reposition();

protected:
    void hideEvent(QHideEvent *event) override;

private:
    QPointer<QWidget> target;
    Placement placement{ AnchorSide::Above, {}, {} };
    QLabel *label;
    QTimer hideTimer;
};
} // namespace kobalt::ui
