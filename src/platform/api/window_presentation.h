#pragma once
#include <functional>
#include <memory>
#include <QImage>
#include <QRect>
#include <QWidget>
class QDialog;

namespace kobalt {
namespace sleep {
struct Snapshot;
}

class WindowPresentation
{
public:
    virtual ~WindowPresentation() = default;
    // The host released modal input. Resume work deferred while its dialog was open.
    std::function<void()> inputResumed;

    virtual void pauseBackground(bool waking = false) = 0;
    virtual void resumeBackground() = 0;
    virtual void resumeAndRepaintBackground() = 0;

    virtual bool supportsSleepScreen() const { return false; }

    // The host owns the frame until its native sleep view closes. Failure
    // leaves the stock sleep screen in place. Native unlocking stays with the host.
    // A clean transition requests one flashing refresh when the frame reaches the display.
    virtual bool presentSleepScreen(QImage, Qt::ScreenOrientation, bool clean = false)
    {
        Q_UNUSED(clean);
        return false;
    }

    // Updates an existing sleep frame only. Never creates a view after wake.
    virtual bool updateSleepScreen(QImage, const QRect &) { return false; }

    virtual void clearSleepScreen() { }

    // Called before the reader releases its page and returns to the host.
    // An empty image invalidates a previous saved screen.
    virtual void saveSleepScreen(const sleep::Snapshot &) { }

    // The continuation accepts the dialog. The host keeps the appropriate
    // backing store covered while that continuation installs its reader.
    virtual void acceptHandoff(QDialog &dialog, const std::function<void()> &accept) = 0;

    // The reader shows and hides itself only through these, whether it is
    // its own window or a page inside another window. A host can decide what
    // each step means for the window around it.
    // Shows the reader again, after sleep or for a save notice.
    virtual void showReader(QWidget *reader, bool fullScreen)
    {
        if (fullScreen)
            reader->showFullScreen();
        else
            reader->show();
    }

    // Hides the reader for sleep, once its sleep frame has been handed over.
    virtual void hideReader(QWidget *reader) { reader->hide(); }
};

using PresentationFactory = std::function<std::unique_ptr<WindowPresentation>(QWidget *)>;
} // namespace kobalt
