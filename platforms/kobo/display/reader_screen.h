#pragma once
#include <QApplication>
#include <QWidget>
#include <QWindow>
#include "platform/api/reader_root.h"

namespace kobalt::platform {
// The reader that the refresh hooks serve is its own window over Nickel, or
// a page of Nickel's view stack inside Nickel's window. See
// doc/nickel-views.md.

// The native window that holds the reader.
inline QWindow *readerHandle(const QWidget *reader)
{
    return reader ? reader->window()->windowHandle() : nullptr;
}

namespace detail {
// Whether `widget` belongs to the reader, also as a popup or dialog window
// that the reader owns.
inline bool partOf(const QWidget *reader, const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget())
        if (widget == reader)
            return true;
    return false;
}
} // namespace detail

// Whether a dialog or view of Nickel's lies over a reader that is a page of
// Nickel's window. Nickel's dialogs are children of its window, beside the
// page, not windows of their own.
inline bool nickelOverPage(const QWidget *reader)
{
    return coveredInWindow(reader);
}

// The last paint under the opening dialog belongs to the reader it reveals.
// Other modal dialogs still block the page's refresh policy.
inline void revealReader(QWidget *opening, QWidget *reader)
{
    opening->setProperty("kobalt_revealing_reader", QVariant::fromValue(reader));
}

// Whether the reader's refresh rules apply to the screen now.
// As its own window: while it is the active modal window.
// As a page of Nickel's window: while Nickel shows the page, and no window
// or dialog of Nickel's lies over it. Nickel hides the page when one of its
// views covers it, and its dialogs are children of its window, beside the
// page. Nickel uses no modal or popup windows of its own over a page.
inline bool readerOwnsScreen(const QWidget *reader)
{
    if (!qApp || !reader || !reader->isVisible())
        return false;
    const auto *modal = QApplication::activeModalWidget();
    if (reader->isWindow())
        return modal == reader;
    if (modal && !detail::partOf(reader, modal)
        && modal->property("kobalt_revealing_reader").value<QWidget *>() != reader)
        return false;
    if (const auto *popup = QApplication::activePopupWidget();
        popup && !detail::partOf(reader, popup))
        return false;
    return !nickelOverPage(reader);
}

// Whether a flush of `window` shows Nickel's screen rather than the reader's.
inline bool nickelsFlush(const QWidget *reader, const QWindow *window)
{
    if (!reader || window != readerHandle(reader))
        return true;
    return !reader->isWindow() && !readerOwnsScreen(reader);
}
} // namespace kobalt::platform
