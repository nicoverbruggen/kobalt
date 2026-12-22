#pragma once

#include <QPointingDevice>
#include <QElapsedTimer>
#include <QImage>
#include <QRect>
#include <QTimer>
#include <QTransform>
#include <functional>

namespace pocketbook {
class Input final : public QObject
{
    Q_OBJECT
public:
    explicit Input(QRect bounds);
    ~Input();
    void setGeometry(QRect logical, QTransform toLogical);
    Input(const Input &) = delete;
    Input &operator=(const Input &) = delete;

    // Reports whether the screen is still submitting the strips of a page turn.
    std::function<bool()> sweeping;

signals:
    void launchFrame(const QImage &frame, bool submit);
    void beforeFirmwarePoll();
    void panelCleared();
    void backgrounded();
    void orientationSample(int value);

private:
    static int dispatch(int type, int first, int second);
    void pollQueuedInput();
    void event(int type, int first, int second);
    void cancelTouch();

    // InkView has one active handler per process and supplies no user pointer.
    static Input *active;
    QRect bounds;
    QTransform toLogical;
    QTimer pump;
    QElapsedTimer lastInput, lastFirmwareStep;
    int (*pollInput)() = nullptr;
    QPointingDevice *touch;
    int moves = 0;
    bool dispatched = false;
    bool down = false, exiting = false;
};
} // namespace pocketbook
