#pragma once
#include "hosts/standalone/reader.h"
#include "hosts/standalone/start_screen.h"
#include "library/library_store.h"
#include <QMainWindow>
#include <QTimer>

#include <functional>
#include <memory>

class QStackedWidget;
class QComboBox;
class QScreen;
class QActionGroup;
class QAction;
class QLabel;
class QPushButton;
class QCheckBox;
class QScrollArea;
class QSlider;

namespace kobalt::standalone {
class WidgetCanvas;
} // namespace kobalt::standalone

namespace kobalt::desktop {
class DeviceFrame;
class RefreshSimulation;

class Window final : public QMainWindow
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
           std::function<QString()> clock = {},
           std::function<void(ReaderHostServices &)> configureServices = {});
    ~Window() override;
    void openBook(const QString &path, const QString &position = {},
                  const QString &fingerprint = {});
    // Saves the visible preview without Mac chrome. Device surroundings remain transparent.
    // Returns the new PNG path, or an empty string and an error. Existing files are never replaced.
    QString saveScreenshot(const QString &directory, QString *error = nullptr);

    ReaderWindow *readerWindow() const { return controller.window(); }

    void discardStandby() { controller.discardStandby(); }

    void setReadingClock(ReadingTimer::Clock clock)
    {
        controller.setReadingClock(std::move(clock));
    }

    QWidget *libraryWidget();

    bool idle() const { return controller.idle(); }

signals:
    void profileResetConfirmed();
    void engineMonitorRequested();
    void bookOpened();
    void bookFailed(QString error);
    void drained();

protected:
    void closeEvent(QCloseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;

private:
    void openSelection(standalone::StartScreen::Origin origin, const QString &path,
                       const QString &position = {}, const QString &fingerprint = {});
    const std::function<QString()> clockSource;
    // A test's changes to the desktop services, applied last.
    const std::function<void(ReaderHostServices &)> configureServices;
    // The services the reader gets when a book opens.
    ReaderHostServices hostServices();
    // This controller and canvas contain no Android API calls. Reuse their
    // publication lifetime and physical-pixel rendering on the desktop.
    standalone::ReaderController controller;
    library::Store store;
    // The library entry of the book being read.
    QString openedKey;
    // The white paper behind the device. It sits in a scroll area, so a
    // fixed zoom larger than the window can scroll.
    QWidget *stage;
    QScrollArea *scroller;
    QStackedWidget *stack;
    DeviceFrame *deviceFrame;
    standalone::StartScreen *start;
    standalone::WidgetCanvas *canvas;
    QComboBox *screenPicker, *resolutionPicker, *textSizePicker;
    QActionGroup *screenActions, *resolutionActions, *textSizeActions;
    QAction *rotateAction;
    int screenPreset = 1, renderingDpi = 300, textSize = 100;
    bool touchCursorVisible = false, touchCursorPressed = false;
    void setTouchCursor(bool visible, bool pressed = false);
    bool overStage(QPoint global) const;
    QTimer resizeTimer;
    QMetaObject::Connection screenChanged, logicalDpiChanged, physicalDpiChanged;
    bool resetOnClose = false;
    bool closing = false, repairPending = false, failed = false;
    bool phonePreview() const;
    // Whether the configured host offers color schemes, as Android does.
    bool hostColorSchemes = false;
    void applyLibraryTheme();
    QPushButton *powerButton;
    QLabel *offScreen;
    // The old page, shown while a text size change builds a new reader window.
    QLabel *reloadFrame;

    QComboBox *refreshPreviewPicker;
    std::unique_ptr<RefreshSimulation> refreshSimulation;

    enum class PowerState { Awake, Asleep, Locked, Off };
    PowerState powerState = PowerState::Awake;
    QAction *sleepAction, *shutdownAction, *lockOnWake;
    QImage powerFrame;
    void fitPowerFrame();
    void showPowerFrame(const QImage &image, const QString &fallback);
    void sleepOrWake();
    void togglePower();
    QString previewClock() const;
    BatteryStatus previewBattery() const;
    QImage libraryPowerFrame(bool poweredOff) const;
    void updateDeviceControls();
    // The status bar sizes an e-reader or phone preview. Automatic fits it
    // to the window. A fixed zoom is a percentage of the device's real size
    // on this display.
    QCheckBox *zoomAutomatic;
    QSlider *zoomSlider;
    QLabel *zoomLabel;
    int zoomPercent = 0; // 0 is Automatic.
    qreal realSizeScale() const;
    void updateZoomControls();
    QSize pixels() const;
    void sizeCanvas();
    void watchScreen(QScreen *screen);
    void selectScreen(int index);
    void setPreviewControlsEnabled(bool enabled);
    void chooseBook();
    void chooseFolder();
    void turnPage(int direction, bool hardware = false);
};
} // namespace kobalt::desktop
