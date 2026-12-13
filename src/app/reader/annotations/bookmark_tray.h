#pragma once
#include "ui/controls/panel.h"

namespace kobalt::reader {
class BookmarkTray final : public ui::Panel
{
public:
    explicit BookmarkTray(QWidget *parent);

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::reader
