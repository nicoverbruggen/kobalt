#pragma once
#include "ui/style/theme.h"
#include <QLabel>
#include "ui/controls/panel.h"

namespace kobalt::ui {
class LightSwipeNotice final : public Panel
{
public:
    explicit LightSwipeNotice(QWidget *parent);
    void setLevel(bool warmth, int percentage);
    void centerIn(const QSize &viewport);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QLabel *percentage, *caption;
    int level = 0;
    bool warm = false;
};
} // namespace kobalt::ui
