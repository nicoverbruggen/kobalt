#pragma once
#include <QBoxLayout>
#include <QDialog>
#include <QPixmap>

#include "popup_card.h"
#include "modal_overlay.h"

namespace kobalt::ui {
// Opening a book has no Reader parent yet. This modal host captures the
// library only in RAM and uses the same overlay and card as in-reader alerts.
class PopupWindow : public QDialog
{
public:
    explicit PopupWindow(QWidget *background, bool dark = false);

    PopupCard *card() const { return overlay->card(); }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QPixmap background;
    ModalOverlay *overlay;
};
} // namespace kobalt::ui
