#pragma once
#include <QObject>
#include <QTimer>
#include <functional>

class QEvent;
class QWidget;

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
