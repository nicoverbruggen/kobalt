#include "runtime.h"
#include "dictionaries/stardict.h"
#include "reading/open_request.h"
#include "support/main_thread.h"
#include "ui/style/private_text.h"
#include <QCoreApplication>
#include <QJniObject>
#include <QJniEnvironment>
#include <QPointer>
#include <QStandardPaths>
#include <atomic>
#include <QtCore/qnativeinterface.h>
#include <utility>

namespace {
QPointer<QObject> owner;
kobalt::android::BookOpened bookOpened;
std::function<void(int, int)> volumeButton;
std::function<void(QString, QString)> chosenFolder;
std::function<void(QSize, QMargins, kobalt::SafeArea)> resizedSurface;
std::atomic<bool> pageButtonsAvailable{ false };
} // namespace

namespace kobalt::android {
void setCallbacks(QObject *receiver, BookOpened openBook, std::function<void(int, int)> turnPage,
                  std::function<void(QString, QString)> folderChosen,
                  std::function<void(QSize, QMargins, SafeArea)> surfaceResized)
{
    pageButtonsAvailable.store(false);
    owner = receiver;
    bookOpened = std::move(openBook);
    volumeButton = std::move(turnPage);
    chosenFolder = std::move(folderChosen);
    resizedSurface = std::move(surfaceResized);
}

void releaseFolder(const QString &uri)
{
    QNativeInterface::QAndroidApplication::context().callMethod<void>(
            "releaseFolder", QJniObject::fromString(uri).object<jstring>());
}

QStringList resourceFolderLabels()
{
    QStringList labels;
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    for (int i = 0; i < 3; ++i)
        labels.append(
                context.callObjectMethod("resourceFolderLabel", "(I)Ljava/lang/String;", jint(i))
                        .toString());
    return labels;
}

void chooseResourceFolder(int kind, bool clear)
{
    // Clearing updates SharedPreferences in memory and queues its disk write.
    if (clear) {
        QNativeInterface::QAndroidApplication::context().callMethod<void>(
                "chooseResourceFolder", jint(kind), jboolean(true));
        return;
    }
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([kind, clear] {
        QNativeInterface::QAndroidApplication::context().callMethod<void>(
                "chooseResourceFolder", jint(kind), jboolean(clear));
    });
}

QString syncFilename(const QString &path)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return context
            .callObjectMethod("syncFilename", "(Ljava/lang/String;)Ljava/lang/String;",
                              QJniObject::fromString(path).object<jstring>())
            .toString();
}

void configureOpeningResources(OpenRequest &request)
{
    // Materialize the selected document trees before the engine discovers
    // fonts. This factory runs on the opening worker, after the old reader drains.
    const auto resources = request.resources;
    request.resources = [resources](const QMap<QString, qint64> &sizes, const QString &font,
                                    std::shared_ptr<std::atomic_bool> rejected) {
        mainthread::BlockingOperation operation("android-resource-folder-refresh");
        if (QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
                    "refreshUserFolders")) {
            // Posted before this worker's opening completion constructs the next reader.
            QMetaObject::invokeMethod(
                    qApp,
                    [] {
                        ui::forgetPrivateInterfaceFonts(
                                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                + "/user-folders/fonts");
                    },
                    Qt::QueuedConnection);
        }
        return resources(sizes, font, std::move(rejected));
    };
    request.syncFilename = syncFilename(request.path);
    // An absent legacy name must not silently identify the internal hashed filename.
    if (request.syncFilename.isNull())
        request.syncFilename = QStringLiteral("");
    request.customPinsPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + "/user-folders/custom-pins";
}

void openLibraryBook(const QString &uri, const QString &destination, qint64 size, qint64 modified,
                     qint64 request)
{
    QNativeInterface::QAndroidApplication::context().callMethod<void>(
            "openLibraryBook", QJniObject::fromString(uri).object<jstring>(),
            QJniObject::fromString(destination).object<jstring>(), jlong(size), jlong(modified),
            jlong(request));
}

void supersedeBookRequest()
{
    QNativeInterface::QAndroidApplication::context().callMethod<void>("supersedeBookRequest");
}

bool cancelPendingImport()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "cancelPendingImport");
}

void setPageButtonsAvailable(bool available)
{
    pageButtonsAvailable.store(available);
}

void activity(const char *method)
{
    const QByteArray name(method);
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([name] {
        QNativeInterface::QAndroidApplication::context().callMethod<void>(name.constData());
    });
}

bool readingGeometryReady()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "readerGeometryReady");
}

bool launchingBook()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jboolean>("launchingBook");
}

bool libraryGeometryReady()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "libraryGeometryReady");
}

QSize libraryContentSize()
{
    const auto size = quint64(QNativeInterface::QAndroidApplication::context().callMethod<jlong>(
            "libraryContentSize"));
    return { int(size >> 32), int(size & 0xffffffff) };
}

int volumeButtons()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jint>("volumeButtons");
}

int screenDensity()
{
    return qBound(
            100,
            int(QNativeInterface::QAndroidApplication::context().callMethod<jint>("readerDensity")),
            600);
}

void setLibraryDark(bool dark)
{
    QNativeInterface::QAndroidApplication::context().callMethod<void>("readerLibraryDark",
                                                                      jboolean(dark));
}

bool refreshAvailable()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "readerRefreshAvailable");
}

bool prepareRefreshRegions(const QRegion &uiPixels, const QRegion &textPixels,
                           const QRegion &strongPixels, qint64 cleanRequest)
{
    QVector<jint> entries;
    entries.reserve((uiPixels.rectCount() + textPixels.rectCount() + strongPixels.rectCount()) * 5);
    const QRegion *regions[] = { &uiPixels, &textPixels, &strongPixels };
    for (int kind = 0; kind < 3; ++kind)
        for (const auto &area : *regions[kind])
            entries << area.left() << area.top() << area.right() + 1 << area.bottom() + 1 << kind;
    QJniEnvironment environment;
    const auto array = environment->NewIntArray(entries.size());
    if (!array) {
        environment.checkAndClearExceptions();
        return false;
    }
    environment->SetIntArrayRegion(array, 0, entries.size(), entries.constData());
    const bool accepted = QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "readerPrepareRefresh", array, jlong(cleanRequest));
    environment->DeleteLocalRef(array);
    return accepted;
}

bool lightAvailable()
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "readerLightAvailable");
}

int lightValue(int operation, int type, int value)
{
    return QNativeInterface::QAndroidApplication::context().callMethod<jint>(
            "readerLight", operation, type, value);
}

Battery battery()
{
    const int value =
            QNativeInterface::QAndroidApplication::context().callMethod<jint>("readerBattery");
    return { value < 0 ? -1 : value % 256, value >= 256 };
}
} // namespace kobalt::android

extern "C" JNIEXPORT void JNICALL
Java_org_kobalt_android_KobaltActivity_openBook(JNIEnv *, jobject activity, jstring value,
                                                jlong request, jlong generation, jstring sourceName)
{
    if (!value)
        return;
    const auto path = QJniObject(value).toString();
    const auto name = sourceName ? QJniObject(sourceName).toString() : QString();
    QMetaObject::invokeMethod(
            qApp, [path, request, generation, name, activity = QJniObject(activity)] {
                if (!owner || !bookOpened
                    || !activity.callMethod<jboolean>("currentBookRequest", generation))
                    return;
                auto finish = [activity, generation](bool accept) {
                    return bool(activity.callMethod<jboolean>("finishBookRequest", generation,
                                                              jboolean(accept)));
                };
                if (!request && !path.isEmpty())
                    bookOpened(path, request, { name, finish });
                else if (finish(true))
                    bookOpened(path, request, {});
            });
}

extern "C" JNIEXPORT void JNICALL Java_org_kobalt_android_KobaltActivity_surfaceResized(
        JNIEnv *, jobject, jint width, jint height, jint left, jint top, jint right, jint bottom,
        jint corner, jint cutoutLeft, jint cutoutRight)
{
    const QSize pixels(width, height);
    if (pixels.isEmpty())
        return;
    const QMargins safe(left, top, right, bottom);
    const kobalt::SafeArea readerArea{ top, bottom, corner, cutoutLeft, cutoutRight };
    QMetaObject::invokeMethod(qApp, [pixels, safe, readerArea] {
        if (owner && resizedSurface)
            resizedSurface(pixels, safe, readerArea);
    });
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_kobalt_android_KobaltActivity_turnPage(JNIEnv *, jobject, jint direction, jint volumeKey)
{
    // Android's UI thread must not wait for Qt while Qt can request Android UI work.
    if (!pageButtonsAvailable.load())
        return false;
    QMetaObject::invokeMethod(qApp, [direction, volumeKey] {
        if (owner && volumeButton)
            volumeButton(direction, volumeKey);
    });
    return true;
}

extern "C" JNIEXPORT void JNICALL Java_org_kobalt_android_KobaltActivity_folderChosen(JNIEnv *,
                                                                                      jobject,
                                                                                      jstring uri,
                                                                                      jstring label)
{
    if (!uri)
        return;
    const auto key = QJniObject(uri).toString();
    if (key.isEmpty())
        return;
    const auto name = label ? QJniObject(label).toString() : QString();
    QMetaObject::invokeMethod(qApp, [key, name] {
        if (owner && chosenFolder)
            chosenFolder(key, name);
    });
}

extern "C" JNIEXPORT void JNICALL
Java_org_kobalt_android_KobaltActivity_prepareDictionaries(JNIEnv *, jobject, jstring directory)
{
    // Called on the reader opening worker while refreshing selected folders.
    kobalt::FolderDictionaries::prepare(QJniObject(directory).toString());
}
