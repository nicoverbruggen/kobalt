#pragma once
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
// The hit area follows the widget's bounds. Contents margins position the smaller visible mark.
class DismissButton : public Button
{
public:
    explicit DismissButton(QWidget *parent) : Button(parent) { }

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::ui
