#pragma once
#include <QCoreApplication>
#include <QThread>

namespace kobalt::native {
// Nickel objects may only be accessed on the GUI thread.
inline bool onPublicationThread()
{
    return qApp && QThread::currentThread() == qApp->thread();
}
} // namespace kobalt::native
