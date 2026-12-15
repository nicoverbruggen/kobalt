#include <QCoreApplication>

// The bootstrap polls this export after loading the verified reader image.
extern "C" Q_DECL_EXPORT bool kobaltCoreReady()
{
    QCoreApplication::quit();
    return true;
}
