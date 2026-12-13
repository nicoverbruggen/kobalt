#pragma once
#include "reading/reading_activity.h"
#include <QPair>
#include <QWidget>

class QPainter;

namespace kobalt::activity_ui {
// "Less", the five shades and "More".
class ShadeLegend final : public QWidget
{
public:
    ShadeLegend(QWidget *parent, bool colorDisplay);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    const bool colorDisplay;
};
} // namespace kobalt::activity_ui
