#pragma once
#include "hosts/standalone/reader.h"
#include "library/library_store.h"
#include <QWidget>

class QStackedWidget;
class QPushButton;
class QLabel;

namespace kobalt::standalone {
class StartScreen;
class WidgetCanvas;
} // namespace kobalt::standalone

namespace kobalt::kindle {
class Device;

class Splash final : public QWidget
{
public:
    enum class Mode { Starting, Returning, Restarting };

    explicit Splash(Mode mode, QWidget *parent = nullptr) : QWidget(parent), mode(mode) { }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Mode mode;
};

class Window final : public QWidget
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder, QString libraryRoot);
    ~Window() override;
    void openBook(const QString &path, const QString &position = {},
                  const QString &fingerprint = {});
    void closeBook();

    ReaderWindow *readerWindow() const { return controller.window(); }

    QJsonObject savedState(const QString &path) const { return controller.savedState(path); }

    bool idle() const { return controller.idle(); }

    bool deviceFailed() const { return deviceFailure; }

    bool libraryContains(const QString &path) const;
    void setPreview(bool enabled);
    void startDeviceLifecycle();
#ifdef KOBALT_KINDLE_NATIVE_TESTING
    standalone::WidgetCanvas *readerCanvas() const { return canvas; }

    void simulatePowerEvent(const QByteArray &event);
    void simulateBattery(int percent, bool charging);
#endif
signals:
    void bookOpened();
    void bookClosed();
    void bookFailed(QString error);

protected:
    void resizeEvent(QResizeEvent *) override;
    void closeEvent(QCloseEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    std::shared_ptr<Device> device;
    // The controller can return orientation to the host during destruction.
    QPointer<QStackedWidget> stack;
    standalone::ReaderController controller;
    library::Store store;
    QString openedKey, libraryRoot, pendingOpen, pendingPosition, pendingFingerprint;
    standalone::StartScreen *start;
    standalone::WidgetCanvas *canvas;
    QLabel *sleepView, *retirementView;
    QTimer standby;
    bool closing = false, failed = false;
    bool deviceFailure = false;
    bool exitFramePending = false, exitFrameReady = false;
    bool preview = false;
    int readerAngle = 0;
    QSize readerPixels() const;
    void sizeCanvas();
    void sleepingChanged(bool sleeping);
    QImage librarySleepFrame() const;
    void updateSleepView();
};
} // namespace kobalt::kindle
