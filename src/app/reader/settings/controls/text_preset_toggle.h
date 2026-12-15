#pragma once
#include "ui/controls/buttons/button.h"
#include <QSize>
#include <QString>

namespace kobalt::reader {
// The cell at the right of the Text presets bar. It names the preset in
// force and opens or closes the cards, like the book map toggle in Navigate:
// its own cell, with a rule on its left and a chevron.
class TextPresetToggle final : public ui::Button
{
public:
    explicit TextPresetToggle(QWidget *parent);
    void setState(const QString &label, bool open);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString label;
    bool open = false;
};
} // namespace kobalt::reader
