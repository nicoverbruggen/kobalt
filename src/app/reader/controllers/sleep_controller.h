#pragma once
#include "platform/api/reader_host_services.h"
#include "render/sleep_frame.h"
#include <QFileInfo>
#include <QObject>
#include <QPointer>
#include <functional>
#include <future>

class QLabel;

namespace kobalt {
class ReadingBook;
class ReadingPage;
class ReaderSession;
class WindowPresentation;

namespace reader {
class SleepEditor;
class SleepGallery;

// One per open book. The page and presentation outlive the controller.
// The reader owns the gallery and editor and clears their slots on dismissal.
class SleepController final : public QObject
{
public:
    struct Sources
    {
        QString coverPath;
        bool preferEmbedded = false;
        QStringList overlays, wallpapers;
        bool allowPrivate = true;
    };

    struct Callbacks
    {
        std::function<QString()> clockText;
        std::function<void(const QString &)> registerFont;
        std::function<Qt::ScreenOrientation()> orientation;
        std::function<bool()> readyForCapture;
        std::function<void(bool)> wallpaperReady;
#ifdef KOBALT_SCENARIO_PLAYER
        std::function<const sleep::Mode *()> overrideMode;
        std::function<void(bool)> coverPending, coverReady;
#endif
    };

    struct State
    {
        bool dark, hidden, wholeVolume;
    };

    SleepController(ReadingBook &book, ReadingPage &page, WindowPresentation &presentation,
                    const QJsonObject &preferences, const QPointer<SleepGallery> &gallery,
                    const QPointer<SleepEditor> &editor, Sources sources, Callbacks callbacks);
    void prepareImages();
    void prepareWakeImages();
    void loadTodayReading();
    void prepareCover();
    void prepareOverlay();
    void prepareWallpapers();
    void releaseUnusedImages();

    bool hasOverlay() const { return !sleepOverlay.isNull(); }

    bool hasCover() const { return !sleepCover.isNull(); }

    void setGalleryWallpapers();
    void setGalleryImages();
    void setEditorImages(SleepEditor &editor);
    void requestEditorWallpapers(QPointer<SleepEditor> editor, const QStringList &wanted,
                                 QSize bound);
    sleep::Snapshot previewSample(State state);

    // A submitted hide takes effect before the next sleep or power capture.
    // A reveal must wait until storage confirms the draft.
    void setPendingHide(bool hide) { pendingHide = hide; }

    bool privateScreen() const;
    sleep::Snapshot powerSnapshot(State state, bool exporting);
    void captureExit(State state, bool poweredOff);

    const sleep::Snapshot &exitSnapshot() const { return exitShot; }

    void releaseExitSnapshot() { exitShot = {}; }

    void compose(State state, QWidget &window, const std::function<BatteryStatus()> &battery);
    bool present(bool needsCleanup);
    void updateBattery(const BatteryStatus &battery, const QWidget &window);
    void removePrivateFrame();
    void clearImage();

    void resetStatus() { statusPickDue = true; }

private:
    void loadGalleryCover();
    void updateOverlayOption();
    void updateWallpaperOption();
    sleep::Details details();
    sleep::Snapshot capture(State state, bool poweredOff);
    sleep::Design statusPick(bool poweredOff);
    sleep::Snapshot privateSnapshot(State state, bool poweredOff);
    // The clean backdrop and cover bounds. A null image means no usable backdrop.
    void backdrop(const sleep::Look &look, QSize size, sleep::Snapshot &shot, bool poweredOff,
                  bool dark);

    ReadingBook *const book;
    ReaderSession *const session;
    ReadingPage *const page;
    WindowPresentation *const presentation;
    const QJsonObject &preferences;
    const QPointer<SleepGallery> &sleepGallery;
    const QPointer<SleepEditor> &sleepEditor;
    const Sources sources;
    const Callbacks callbacks;

    QImage sleepImage, sleepCover, sleepOverlay;
    bool sleepOverlayLoading = false;
    QImage sleepWallpaper, sleepOffWallpaper;
    QStringList sleepWallpaperNames;
    quint64 sleepWallpaperRequest = 0;
    // Keep only the text, design and areas behind the battery status alongside the frame.
    sleep::Snapshot sleepShot, exitShot;
    QVector<QImage> sleepUnderlay;
    // Sleep and power-off share one random status until the reader wakes.
    sleep::Design pickedStatus = sleep::Design::Stock;
    bool statusPickDue = true;
    bool pendingHide = false;
    QPointer<QLabel> privateSleepFrame;
    QFileInfo sleepCoverSource;
    BatteryStatus sleepBattery;
    quint64 sleepCoverRequest = 0;
    Qt::ScreenOrientation sleepOrientation = Qt::PrimaryOrientation;
    // Other openings on this local date, loaded off the GUI thread.
    // The current opening is counted from memory to avoid checkpoint races.
    std::future<qint64> todayReading;
    QString todayReadingDate;
    qint64 todayReadingFinished = -1;
};
} // namespace reader
} // namespace kobalt
