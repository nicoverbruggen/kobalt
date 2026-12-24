#pragma once
#include <QCoreApplication>
#include <QEvent>

namespace kobalt::pocketbook {
// The input plugin sends a close event to the application when the firmware
// ends the task or shares its storage over USB. The reader window handles it.
// Before that window exists, only this filter can end the task.
class ExitRequest final : public QObject
{
public:
    explicit ExitRequest(QCoreApplication &app) { app.installEventFilter(this); }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object != qApp || event->type() != QEvent::Close)
            return false;
        QCoreApplication::quit();
        return true;
    }
};
} // namespace kobalt::pocketbook
