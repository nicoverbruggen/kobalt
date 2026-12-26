#pragma once
#include "ui/controls/buttons/button.h"

namespace kobalt::ui {
void paintPageThumbnail(QPainter &painter, const QRect &card, const QImage &image, bool bookmarked,
                        const QColor &paper, const QColor &ink);

class PageThumbnail : public Button
{
public:
    PageThumbnail(ControlIcon direction, QWidget *parent) : Button(parent), arrow(direction) { }

    void setCardGeometry(const QRect &bounds);
    bool containsPoint(QPoint parentPoint) const;
    void setImage(const QImage &source);
    bool bookmarked = false;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    ControlIcon arrow;
    QRect card;
    QImage image;
};
} // namespace kobalt::ui
