#pragma once
#include "platform/api/safe_area.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QRegion>
#include <QSize>
#include <QMargins>
#include <functional>

namespace kobalt {
struct OpenRequest;
}

namespace kobalt::android {
// With Open With, finish(true) transfers the copy to the Library. Until then
// finish(false), Back or another picker request can discard the copy.
struct PendingImport
{
    QString name;
    std::function<bool(bool accept)> finish;
};

using BookOpened = std::function<void(QString, qint64, PendingImport)>;
// Install on Qt's GUI thread. Delivery stops when owner is destroyed.
// Book opens have a Library copy request ID, or zero for a document picked or shared externally.
void setCallbacks(QObject *owner, BookOpened openBook, std::function<void(int, int)> turnPage,
                  std::function<void(QString, QString)> folderChosen = {},
                  std::function<void(QSize, QMargins, SafeArea)> surfaceResized = {});
QString syncFilename(const QString &path);
void supersedeBookRequest();
bool cancelPendingImport();
void setPageButtonsAvailable(bool available);
void setLibraryDark(bool dark);
void activity(const char *method);
bool readingGeometryReady();
bool launchingBook();
bool libraryGeometryReady();
QSize libraryContentSize();
int screenDensity();
int volumeButtons();
bool refreshAvailable();
bool prepareRefreshRegions(const QRegion &uiPixels, const QRegion &textPixels,
                           const QRegion &strongPixels, qint64 cleanRequest);
bool lightAvailable();
int lightValue(int operation, int type, int value = 0);

struct Battery
{
    int percent = -1;
    bool charging = false;
};

Battery battery();
// Library folders are granted document trees, read through the activity.
void releaseFolder(const QString &uri);
QStringList resourceFolderLabels();
void chooseResourceFolder(int kind, bool clear);
void configureOpeningResources(OpenRequest &request);
void openLibraryBook(const QString &uri, const QString &destination, qint64 size, qint64 modified,
                     qint64 request);
} // namespace kobalt::android
