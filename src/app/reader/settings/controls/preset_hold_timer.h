#pragma once
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/panel.h"
#include "ui/style/font_preview.h"

#include <QHash>
#include <QImage>
#include <QTimer>
#include <QVector>
#include <functional>

class QLabel;

namespace kobalt::ui {
class CellButton;
class ListHeader;
class PagerBar;
struct ThemeColors;
} // namespace kobalt::ui

namespace kobalt::reader {
// Calls `held` after a long press and suppresses the click that would follow.
class HoldTimer : public QObject
{
public:
    HoldTimer(QWidget *owner, std::function<void()> held);

    bool consumed() const { return fired; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QTimer timer;
    bool fired = false;
};
} // namespace kobalt::reader
