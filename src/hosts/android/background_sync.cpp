#include "platform/api/background_sync.h"
#include <QCoreApplication>
#include <QJniObject>
#include <QtCore/qnativeinterface.h>

namespace kobalt::platform {
namespace {
constexpr auto worker = "org/kobalt/android/KosyncWork";
}

bool beginForegroundSync()
{
    return QJniObject::callStaticMethod<jboolean>(worker, "beginNative");
}

void endForegroundSync()
{
    QJniObject::callStaticMethod<void>(worker, "endNative");
}

qint64 backgroundSyncTimestamp(const QString &identity)
{
    return QJniObject::callStaticMethod<jlong>(
            worker, "lastSync", "(Landroid/content/Context;Ljava/lang/String;)J",
            QNativeInterface::QAndroidApplication::context().object(),
            QJniObject::fromString(identity).object<jstring>());
}
} // namespace kobalt::platform
