#pragma once
#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QVariant>
#include <QWidget>
#include <functional>

namespace kobalt {
// Tracks Nickel's browser over the reader, from the moment it shows until the
// full-screen view or its modal container closes. A reader that is its own
// window hides meanwhile and shows again after. A reader in a page of Nickel's
// view stack stays in its page: Nickel lays the browser over the page, or
// covers the page, as for its own views.
class BrowserHandoff : public QObject
{
public:
    explicit BrowserHandoff(QObject *parent = nullptr) : QObject(parent)
    {
        qApp->installEventFilter(this);
    }

    static bool activeFor(const QWidget *reader)
    {
        return reader && reader->property("kobalt_native_browser").toBool();
    }

    void begin(QWidget *anchor, std::function<bool()> restore, bool modal = true)
    {
        reader = anchor;
        canRestore = std::move(restore);
        this->modal = modal;
        waiting = true;
    }

    void check()
    {
        if (!waiting)
            return;
        for (auto *widget : QApplication::allWidgets()) {
            if (widget->isVisible() && watchBrowser(widget))
                return;
        }
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Close && object == reader) {
            reader->setProperty("kobalt_native_browser", false);
            reader.clear();
            canRestore = {};
            waiting = false;
        }
        // Nickel hides the page that holds the reader before it shows the
        // browser. Mark the reader on that hide, so it keeps its lookup for
        // when the browser closes. A reader that shows again before any
        // browser appeared was not covered by one.
        if (waiting && object == reader && canRestore && canRestore()) {
            if (event->type() == QEvent::Hide)
                reader->setProperty("kobalt_native_browser", true);
            else if (event->type() == QEvent::Show)
                reader->setProperty("kobalt_native_browser", false);
        }
        auto *widget = waiting && event->type() == QEvent::Show ? qobject_cast<QWidget *>(object)
                                                                : nullptr;
        if (widget)
            watchBrowser(widget);
        if ((event->type() == QEvent::Hide || event->type() == QEvent::Destroy)
            && object == surface) {
            // Sleep hides Nickel's whole page stack without closing its
            // browser. Retain the handoff until the browser really closes.
            if (event->type() == QEvent::Hide && canRestore && !canRestore())
                return false;
            surface.clear();
            if (reader)
                reader->setProperty("kobalt_native_browser", false);
            if (reader && reader->isWindow() && canRestore && canRestore()) {
                reader->show();
                reader->raise();
                reader->activateWindow();
            }
            reader.clear();
            canRestore = {};
        }
        return false;
    }

private:
    bool watchBrowser(QWidget *widget)
    {
        const bool view =
                widget->objectName() == "N3BrowserView" || widget->inherits("N3BrowserView");
        QWidget *browser = nullptr;
        if (!modal) {
            if (view)
                browser = widget;
        } else if (widget->objectName() == "N3Dialog"
                   && widget->findChild<QWidget *>("N3BrowserView")) {
            browser = widget;
        } else if (view) {
            browser = widget->parentWidget();
            while (browser && browser->objectName() != "N3Dialog")
                browser = browser->parentWidget();
        }
        if (!browser)
            return false;
        surface = browser;
        waiting = false;
        hideReader();
        return true;
    }

    void hideReader()
    {
        if (!reader)
            return;
        // The coordinator also restores readers hidden for sleep. Keep that
        // visibility check from raising the reader over the native browser.
        reader->setProperty("kobalt_native_browser", true);
        if (reader->isWindow())
            reader->hide();
    }

    QPointer<QWidget> reader, surface;
    std::function<bool()> canRestore;
    bool waiting = false;
    bool modal = true;
};
} // namespace kobalt
