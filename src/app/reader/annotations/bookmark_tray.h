#pragma once
#include "ui/controls/panel.h"
#include <QVector>

namespace kobalt::ui {
class CellButton;
}

namespace kobalt::reader {
class BookmarkTray final : public ui::Panel
{
public:
    explicit BookmarkTray(QWidget *parent);

    const QVector<ui::CellButton *> &buttons() const { return pins; }

    void clearBook();

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QVector<ui::CellButton *> pins;
};
} // namespace kobalt::reader
