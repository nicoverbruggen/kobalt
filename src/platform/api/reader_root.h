#pragma once
#include <QVariant>
#include <QWidget>

namespace kobalt::platform {
// The widget that holds a reader's refresh hints, such as its theme, the
// keyboard bounds and annotation repairs: the reader, whether it is its own
// window or a page inside another window, such as Nickel's. Display adapters
// read the hints there. Outside a reader, the widget's window. The search
// stays inside the widget's window, as window() does.
inline QWidget *readerRoot(const QWidget *widget)
{
    for (const QWidget *candidate = widget; candidate;
         candidate = candidate->isWindow() ? nullptr : candidate->parentWidget())
        if (candidate->property("kobalt_reader_root").toBool())
            return const_cast<QWidget *>(candidate);
    return widget ? widget->window() : nullptr;
}

// Nickel can cover one reader in a shared window. Mark the reader before
// its hide event so it keeps the selected word. Qt notifies the reader on
// the first assignment of false as well as on later changes.
class NativeBrowser final
{
public:
    static bool activeFor(const QWidget *reader)
    {
        return reader && reader->property(key).toBool();
    }

    static void setActive(QWidget *reader, bool active) { reader->setProperty(key, active); }

private:
    static constexpr auto key = "kobalt_native_browser";
};

// Whether a widget of the window that holds `page` lies over it: a dialog
// that the host window shows beside the page, as Nickel shows its own. Only
// direct children of the window count. Popups and dialogs that are windows
// of their own do not.
inline bool coveredInWindow(const QWidget *page)
{
    const QWidget *top = page->window();
    if (top == page)
        return false;
    const QRect area(page->mapTo(top, QPoint()), page->size());
    for (const QObject *object : top->children()) {
        const auto *widget = qobject_cast<const QWidget *>(object);
        if (widget && !widget->isWindow() && widget->isVisible() && !widget->isAncestorOf(page)
            && widget->geometry().intersects(area))
            return true;
    }
    return false;
}

// Marks `widget` as the root that readerRoot() finds.
inline void markReaderRoot(QWidget *widget)
{
    widget->setProperty("kobalt_reader_root", true);
}
} // namespace kobalt::platform
