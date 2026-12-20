#include "window_presentation.h"
#include "native_dialog_overlay.h"
#include "native_font_scale.h"
#include "native_ui.h"
#include "../display/sleep_refresh.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "render/image_damage.h"
#include "support/qt_compat.h"
#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QGraphicsProxyWidget>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QLabel>
#include <QPaintEvent>
#include <QPointer>
#include <QVector>
#include <QPainter>
#include <QScreen>
#include <utility>
#include <algorithm>
#include <vector>

namespace kobalt::nickel {
namespace {
// A widget shown through a graphics scene, as the Library's book list is,
// is a top-level widget of its own. It belongs to the reader when a view of
// its scene does.
bool partOf(const QWidget *reader, const QWidget *widget)
{
    if (widget == reader || reader->isAncestorOf(widget))
        return true;
    const auto *proxy = widget->graphicsProxyWidget();
    if (!proxy || !proxy->scene())
        return false;
    for (const auto *view : proxy->scene()->views())
        if (partOf(reader, view->window()))
            return true;
    return false;
}

bool nativeDialog(const QWidget *widget)
{
    return qobject_cast<const QDialog *>(widget) || widget->inherits("ConfirmationDialog")
            || widget->inherits("ProgressDialog")
            || widget->objectName() == QStringLiteral("N3Dialog");
}

class SleepFrame final : public QWidget
{
public:
    SleepFrame(QWidget *parent, QImage image, Qt::ScreenOrientation orientation,
               platform::SleepRefresh &refresh)
        : QWidget(parent), image(std::move(image)), orientation(orientation), refresh(refresh)
    {
        setObjectName("sleepFrame");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setGeometry(parent->rect());
        parent->installEventFilter(this);
    }

    void replaceImage(QImage next, const QRect &damage)
    {
        const auto previous = std::exchange(image, std::move(next));
        const auto transform = imageTransform();
        if (transform != paintedTransform || image.size() != previous.size()) {
            update();
            return;
        }
        // Framed's status spans two full-width rows even when only a digit changed.
        const auto changed = render::imageDamage(previous, image).intersected(damage);
        if (!changed.isEmpty())
            update(transform.mapRect(QRectF(changed)).toAlignedRect().intersected(rect()));
    }

    void present(QImage next, Qt::ScreenOrientation nextOrientation)
    {
        if (next.cacheKey() == image.cacheKey() && orientation == nextOrientation)
            return;
        orientation = nextOrientation;
        image = std::move(next);
        update();
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == parentWidget() && event->type() == QEvent::Resize) {
            setGeometry(parentWidget()->rect());
        }
        return false;
    }

    void paintEvent(QPaintEvent *event) override
    {
        QPainter painter(this);
        if (event->rect() == rect())
            platform::prepareImagePaint(this, painter, platform::ImageSurface::SleepFrame);
        paintedTransform = imageTransform();
        painter.setWorldTransform(paintedTransform);
        painter.drawImage(QRectF(image.rect()), image);
        refresh.painted(this);
    }

private:
    QTransform imageTransform() const
    {
        const auto *screen = QGuiApplication::primaryScreen();
        const int angle = screen ? screen->angleBetween(orientation, screen->orientation()) : 0;
        // Nickel's power view can return to portrait after the capture. On
        // Clara Colour and BW the panel turns the opposite way for landscape.
        return platform::sleepFrameTransform(image.size(), size(), bezelOnLeft ? -angle : angle);
    }

    // One opaque screen-sized image, released with the native view or on wake,
    // USB, reader closure or destruction. No file reads or timers during sleep.
    QImage image;
    QTransform paintedTransform;
    Qt::ScreenOrientation orientation;
    platform::SleepRefresh &refresh;
    const bool bezelOnLeft = nativeLandscapeBezelOnLeft();
};

class Presentation final : public QObject, public WindowPresentation
{
public:
    Presentation(QWidget *reader, bool sleepScreenSupported,
                 std::function<void(const sleep::Snapshot &)> save)
        : save(std::move(save)), reader(reader), sleepSupported(sleepScreenSupported)
    {
        qApp->installEventFilter(this);
    }

    void saveSleepScreen(const sleep::Snapshot &snapshot) override
    {
        if (save)
            save(snapshot);
    }

    ~Presentation() override
    {
        dialogs.clear();
        clearSleepScreen();
        resumeBackground();
    }

    bool supportsSleepScreen() const override { return sleepSupported; }

    bool presentSleepScreen(QImage image, Qt::ScreenOrientation orientation, bool clean) override
    {
        if (!sleepSupported || image.isNull()) {
            clearSleepScreen();
            return false;
        }
        QWidget *powerView = nullptr;
        for (auto *widget : QApplication::allWidgets()) {
            // Cover the native power view only. PIN and USB dialogs retain
            // their own windows and input, regardless of the sleep layout.
            if (widget->inherits("AbstractPowerView") && widget->isVisible()
                && widget->window()->inherits("MainWindowView")) {
                if (powerView) {
                    delete sleepFrame.data();
                    return false;
                }
                powerView = widget;
            }
        }
        if (!powerView) {
            delete sleepFrame.data();
            return false;
        }
        if (sleepFrame && sleepFrame->parentWidget() == powerView) {
            sleepFrame->present(std::move(image), orientation);
            return true;
        }
        delete sleepFrame.data();
        if (!presented) {
            sleepRefresh.begin(clean);
            presented = true;
        }
        sleepFrame = new SleepFrame(powerView, std::move(image), orientation, sleepRefresh);
        sleepFrame->show();
        sleepFrame->raise();
        return true;
    }

    void clearSleepScreen() override
    {
        delete sleepFrame.data();
        sleepRefresh.reset();
        presented = false;
    }

    bool updateSleepScreen(QImage image, const QRect &damage) override
    {
        if (!sleepFrame || !sleepFrame->isVisible() || image.isNull()) {
            return false;
        }
        sleepFrame->replaceImage(std::move(image), damage);
        return true;
    }

    void pauseBackground(bool waking) override
    {
        // A reader in a page of Nickel's view stack draws in Nickel's window,
        // and Nickel's own views and dialogs lie over it as over Nickel's
        // reader. There is no background to pause.
        if (!reader || reader->window()->inherits("MainWindowView"))
            return;
        for (auto *window : QApplication::topLevelWidgets()) {
            // During wake only pause the library/sleep backing store. Native
            // PIN and USB windows must remain able to draw and respond.
            if (waking && !window->inherits("MainWindowView"))
                continue;
            // The reader's window: the reader itself, or the Library's window
            // that holds the reader.
            if (!partOf(reader->window(), window) && window->isVisible()
                && window->updatesEnabled()) {
                paused.append(window);
                window->setUpdatesEnabled(false);
            }
        }
    }

    void resumeBackground() override
    {
        for (const auto &window : paused)
            if (window)
                window->setUpdatesEnabled(true);
        paused.clear();
    }

    void resumeAndRepaintBackground() override
    {
        const auto windows = paused;
        resumeBackground();
        for (const auto &window : windows)
            if (window && window->isVisible()) {
                // Complete deferred child paints before exposing Nickel's
                // backing store. After a PIN unlock it can still hold the PIN
                // frame. Do not process unrelated events during the handoff.
                for (auto *child : window->findChildren<QWidget *>())
                    QCoreApplication::sendPostedEvents(child, QEvent::UpdateLater);
                QCoreApplication::sendPostedEvents(window, QEvent::UpdateLater);
                window->repaint();
            }
    }

    // As a page of Nickel's view stack, the reader shows and hides with its
    // page: Nickel's power view covers the page at sleep, and Nickel shows the
    // page again at wake. Hiding the reader itself would leave an empty page
    // on screen at wake.
    void showReader(QWidget *reader, bool fullScreen) override
    {
        if (reader->isWindow())
            WindowPresentation::showReader(reader, fullScreen);
        else
            reader->show();
    }

    void hideReader(QWidget *reader) override
    {
        if (reader->isWindow())
            WindowPresentation::hideReader(reader);
    }

    void acceptHandoff(QDialog &dialog, const std::function<void()> &accept) override
    {
        if (!dialog.parentWidget()) {
            accept();
            return;
        }
        // Nickel closes the dialog before installing its reader. Cover the
        // library's backing store until that synchronous continuation returns.
        QPointer<QWidget> background = dialog.parentWidget();
        QPointer<QLabel> cover = new QLabel(background);
        cover->setObjectName("handoffCover");
        cover->setGeometry(background->rect());
        cover->setPixmap(dialog.grab());
        cover->show();
        cover->raise();
        cover->repaint();
        accept();
        delete cover.data();
        if (background && background->isVisible())
            background->repaint();
    }

private:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        // A Nickel dialog over the reader's page closed.
        if ((event->type() == QEvent::Hide || event->type() == QEvent::Destroy)
            && object->property("kobalt_native_dialog_followed").toBool()) {
            object->setProperty("kobalt_native_dialog_followed", false);
            object->removeEventFilter(this);
            // Nickel cleans the screen once when a dialog over its library
            // closes. Do the same for the reader's page.
            if (reader && reader->isVisible()) {
                platform::requestScreenCleanup(reader);
                reader->update();
            }
            resumeAfterDialog();
            return false;
        }
        // An application-wide filter: check the event type first.
        if (event->type() != QEvent::Polish && event->type() != QEvent::Show)
            return false;
        if (reader && reader->isVisible()) {
            // Nickel's dialogs keep Nickel's Large Print scale over the reader.
            // Over a reader that is a page of Nickel's window, they are child
            // widgets of that window, not windows.
            auto *widget = qobject_cast<QWidget *>(object);
            if (widget && (widget->isWindow() || !reader->isWindow()) && nativeDialog(widget)
                && !ownedByReader(widget))
                allowNativeFontScale(widget, event->type() == QEvent::Polish);
        }
        if (reader && reader->isVisible() && event->type() == QEvent::Show) {
            auto *widget = qobject_cast<QWidget *>(object);
            if (widget && nativeDialog(widget)) {
                QPointer<QWidget> candidate(widget);
                qt::later(0, this, [this, candidate] {
                    if (candidate)
                        presentDialog(candidate);
                });
            }
        }
        return false;
    }

    void resumeAfterDialog()
    {
        // Leave the native dialog's hide or destruction stack before
        // continuing a sync. A new dialog or sleep can still block it.
        qt::later(0, this, [this] {
            if (reader && reader->isVisible() && !NativeDialogOverlay::activeFor(reader)
                && inputResumed) {
                const auto resumed = inputResumed;
                resumed();
            }
        });
    }

    bool ownedByReader(const QWidget *widget) const
    {
        for (auto *parent = widget; parent; parent = parent->parentWidget())
            if (parent == reader)
                return true;
        return false;
    }

    void presentDialog(QWidget *widget)
    {
        if (!reader || !reader->isVisible() || !widget->isVisible())
            return;
        auto *dialog = widget;
        for (auto *parent = widget->parentWidget(); parent; parent = parent->parentWidget())
            if (nativeDialog(parent))
                dialog = parent;
        // The reader can itself be a QDialog owned by Nickel's main window.
        // Never move it, or a dialog that contains it, into itself.
        if (dialog == reader->window() || dialog->isAncestorOf(reader))
            return;
        // The browser retains its existing full-screen handoff and wake guard.
        if (dialog->findChild<QWidget *>(QStringLiteral("N3BrowserView")))
            return;
        // As a page of Nickel's window, the reader lies under Nickel's
        // dialogs already. Follow the dialog only to continue when it closes.
        if (!reader->isWindow()) {
            if (!dialog->property("kobalt_native_dialog_followed").toBool()) {
                dialog->setProperty("kobalt_native_dialog_followed", true);
                dialog->installEventFilter(this);
            }
            return;
        }
        dialogs.erase(std::remove_if(dialogs.begin(), dialogs.end(),
                                     [](const auto &overlay) { return !overlay->active(); }),
                      dialogs.end());
        for (const auto &overlay : dialogs)
            if (overlay->contains(dialog))
                return;
        bool native = false;
        for (auto *parent = dialog->parentWidget(); parent; parent = parent->parentWidget())
            native = native || parent->inherits("MainWindowView");
        for (const auto &overlay : dialogs)
            native = native || overlay->contains(dialog->parentWidget());
        if (!native)
            return;
        auto overlay = std::make_unique<NativeDialogOverlay>([this] { resumeAfterDialog(); });
        overlay->present(dialog, reader->window());
        dialogs.push_back(std::move(overlay));
    }

    std::function<void(const sleep::Snapshot &)> save;
    std::vector<std::unique_ptr<NativeDialogOverlay>> dialogs;
    QPointer<QWidget> reader;
    bool sleepSupported;
    bool presented = false;
    platform::SleepRefresh sleepRefresh;
    QPointer<SleepFrame> sleepFrame;
    QVector<QPointer<QWidget>> paused;
};
} // namespace

std::unique_ptr<WindowPresentation>
makeWindowPresentation(QWidget *reader, bool sleepScreenSupported,
                       std::function<void(const sleep::Snapshot &)> save)
{
    return std::make_unique<Presentation>(reader, sleepScreenSupported, std::move(save));
}
} // namespace kobalt::nickel
