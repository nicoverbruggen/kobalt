#include "../tap_trace.h"
#include "input.h"
#include "input_queue.h"
#include <QCoreApplication>
#include <QVariant>
#include <qpa/qwindowsysteminterface.h>
#include <inkview.h>
#include "panel_orientation.h"
#include <dlfcn.h>

namespace pocketbook {
Input *Input::active = nullptr;

static int qtKey(int key)
{
    switch (key) {
    case IV_KEY_PREV:
    case IV_KEY_PREV2:
        return Qt::Key_PageUp;
    case IV_KEY_NEXT:
    case IV_KEY_NEXT2:
        return Qt::Key_PageDown;
    case IV_KEY_LEFT:
        return Qt::Key_Left;
    case IV_KEY_RIGHT:
        return Qt::Key_Right;
    case IV_KEY_UP:
        return Qt::Key_Up;
    case IV_KEY_DOWN:
        return Qt::Key_Down;
    case IV_KEY_OK:
        return Qt::Key_Return;
    case IV_KEY_MENU:
        return Qt::Key_Menu;
    case IV_KEY_BACK:
        return Qt::Key_Escape;
    default:
        return Qt::Key_unknown;
    }
}

Input::Input(QRect screen)
    : bounds(screen),
      touch(new QPointingDevice(QStringLiteral("PocketBook touchscreen"), 1,
                                QInputDevice::DeviceType::TouchScreen,
                                QPointingDevice::PointerType::Finger,
                                QInputDevice::Capability::Position, 1, 0, QString(), {}, &pump))
{
    QWindowSystemInterface::registerInputDevice(touch);
    active = this;
    PrepareForLoop(dispatch);
    QCoreApplication::instance()->setProperty("kobalt.inkviewInput",
                                              QVariant::fromValue(static_cast<QObject *>(this)));
    pollInput = reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "iv_process_event_loop_quick"));
    // InkViewMain treats 1 as a request to exit. ProcessEventLoopQuick calls
    // the same function but discards its result. On reboot the firmware can
    // set that request without delivering EVT_EXIT to an embedded loop.
    const auto processLoop =
            reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "iv_process_event_loop_ex"));
    lastFirmwareStep.start();
    QObject::connect(&pump, &QTimer::timeout, &pump, [this, processLoop] {
        // The SDK's Quick function can wait for input on the GUI thread. During
        // interaction and page turn sweeps use the firmware's nonwaiting poll.
        if (pollInput) {
            pollQueuedInput();
            if (exiting
                || deferFirmwareStep(lastInput.isValid() && lastInput.elapsed() < 200,
                                     sweeping && sweeping(), lastFirmwareStep.elapsed()))
                return;
        }
        emit beforeFirmwarePoll();
        QElapsedTimer wait;
        if (pbtrace::tracing())
            wait.start();
        if (!processLoop)
            ProcessEventLoopQuick();
        else if (processLoop() == 1)
            event(EVT_EXIT, 0, 0);
        if (wait.isValid() && lastInput.isValid() && lastInput.elapsed() < 500)
            pbtrace::mark("firmware-loop-us", int(wait.nsecsElapsed() / 1000));
        lastFirmwareStep.restart();
        // Input can arrive while the firmware is waiting. Deliver it before
        // returning to Qt instead of waiting for the next timer tick.
        if (pollInput && !exiting)
            pollQueuedInput();
    });
    pump.start(pollInput ? 10 : 20);
}

void Input::pollQueuedInput()
{
    QElapsedTimer budget;
    budget.start();
    drainInput(
            [this] {
                dispatched = false;
                pollInput();
                return dispatched && !exiting;
            },
            [&budget] { return budget.nsecsElapsed() >= 2000000; });
}

Input::~Input()
{
    pump.stop();
    active = nullptr;
}

int Input::dispatch(int type, int first, int second)
{
    if (active) {
        active->dispatched = true;
        active->event(type, first, second);
    }
    return 0;
}

void Input::setGeometry(QRect logical, QTransform inverse)
{
    cancelTouch();
    bounds = logical;
    toLogical = inverse;
}

void Input::cancelTouch()
{
    if (down)
        QWindowSystemInterface::handleTouchCancelEvent(nullptr, touch);
    down = false;
}

void Input::event(int type, int first, int second)
{
    if (type == EVT_POINTERDOWN) {
        moves = 0;
        pbtrace::mark("ink-down", pollInput != nullptr, QRect(first, second, 1, 1));
    } else if (type == EVT_POINTERMOVE || type == EVT_POINTERDRAG) {
        ++moves;
    } else if (type == EVT_POINTERUP)
        pbtrace::mark("ink-up", down ? moves : -1, QRect(first, second, 1, 1));
    else if (type == EVT_POINTERCANCEL)
        pbtrace::mark("ink-cancel", down);
    if (type == EVT_KEYPRESS || type == EVT_KEYPRESS_EXT || type == EVT_KEYRELEASE
        || type == EVT_KEYRELEASE_EXT || type == EVT_KEYREPEAT || type == EVT_KEYREPEAT_EXT) {
        const auto key = qtKey(first);
        if (key == Qt::Key_PageUp || key == Qt::Key_PageDown)
            pbtrace::mark("ink-page-key", type, QRect(first, second, 1, 1));
    }
    if (type == EVT_INIT) {
        SetActiveTask(GetCurrentTask(), 0);
        return;
    }
    if (type == EVT_EXIT || type == EVT_USBSTORE_IN
        || (type == EVT_SUBTASKCLOSE && first == GetCurrentTask() && second == 0)) {
        if (!exiting) {
            exiting = true;
            QCoreApplication::instance()->setProperty("kobalt.firmwareClosing", true);
            pump.stop();
            cancelTouch();
            QCoreApplication::postEvent(QCoreApplication::instance(), new QEvent(QEvent::Close));
        }
        return;
    }
    if (exiting)
        return;
    if (type == EVT_ORIENTATION) {
        if (first >= 0 && first <= 3) {
            setProperty("orientation", first);
            emit orientationSample(first);
        }
        return;
    }
    if (type == EVT_HIDE || type == EVT_BACKGROUND) {
        emit backgrounded();
        cancelTouch();
        QWindowSystemInterface::handleApplicationStateChanged(Qt::ApplicationHidden);
        return;
    }
    if (type == EVT_SHOW || type == EVT_FOREGROUND || type == EVT_REPAINT) {
        // SHOW and FOREGROUND can arrive separately while Qt is already active.
        if (restorePanelOrientation())
            emit panelCleared();
        if (type != EVT_REPAINT)
            QWindowSystemInterface::handleApplicationStateChanged(Qt::ApplicationActive);
        return;
    }
    if (type == EVT_POINTERCANCEL) {
        cancelTouch();
        return;
    }
    if (type == EVT_POINTERDOWN || type == EVT_POINTERMOVE || type == EVT_POINTERDRAG
        || type == EVT_POINTERUP) {
        lastInput.start();
        if (type == EVT_POINTERDOWN)
            cancelTouch();
        else if (!down)
            return;
        down = type != EVT_POINTERUP;
        QWindowSystemInterface::TouchPoint point;
        point.id = 0;
        point.state = type == EVT_POINTERDOWN ? QEventPoint::State::Pressed
                : type == EVT_POINTERUP       ? QEventPoint::State::Released
                                              : QEventPoint::State::Updated;
        const auto center = toLogical.map(QPointF(first + 0.5, second + 0.5));
        point.area = QRectF(center.x() - 0.5, center.y() - 0.5, 1, 1);
        point.normalPosition = QPointF(center.x() / bounds.width(), center.y() / bounds.height());
        point.pressure = down ? 1 : 0;
        QWindowSystemInterface::handleTouchEvent(nullptr, touch, { point });
        return;
    }
    bool release = type == EVT_KEYRELEASE || type == EVT_KEYRELEASE_EXT;
    bool repeat = type == EVT_KEYREPEAT || type == EVT_KEYREPEAT_EXT;
    if (release || repeat || type == EVT_KEYPRESS || type == EVT_KEYPRESS_EXT) {
        lastInput.start();
        int key = qtKey(first);
        if (key != Qt::Key_unknown)
            QWindowSystemInterface::handleKeyEvent(nullptr,
                                                   release ? QEvent::KeyRelease : QEvent::KeyPress,
                                                   key, Qt::NoModifier, {}, repeat);
    }
}
} // namespace pocketbook
