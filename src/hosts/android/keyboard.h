#pragma once
#include "platform/api/keyboard_controller.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include <QGuiApplication>
#include <QInputMethod>
#include <QPointer>
#include <QGraphicsProxyWidget>
#include <QGraphicsView>

namespace kobalt::android {
// Android reports keyboard pixels. The viewport origin and the proxy transform
// use logical window coordinates, even when the reader draws in physical pixels.
inline QRect keyboardBounds(QWidget *window, const QRectF &pixels, qreal ratio)
{
    const QRectF bounds(pixels.topLeft() / ratio, pixels.size() / ratio);
    auto *proxy = window->graphicsProxyWidget();
    if (bounds.isEmpty() || !proxy || !proxy->scene())
        return bounds.toAlignedRect();
    const auto views = proxy->scene()->views();
    if (views.isEmpty())
        return bounds.toAlignedRect();
    auto *view = views.first();
    auto *viewport = view->viewport();
    const auto origin = viewport->mapTo(view->window(), QPoint());
    const auto transform = proxy->deviceTransform(view->viewportTransform());
    return transform.inverted().mapRect(bounds.translated(-origin)).toAlignedRect();
}

class Keyboard final : public QObject, public KeyboardController
{
public:
    explicit Keyboard(QWidget *editor) : editor(editor)
    {
        // The editor lives until deleteLater(). Queue updates on the controller
        // so its destruction also drops bounds changes already in the queue.
        connection =
                connect(QGuiApplication::inputMethod(), &QInputMethod::keyboardRectangleChanged,
                        this, &Keyboard::publishBounds);
    }

    ~Keyboard() override
    {
        disconnect(connection);
        if (editor)
            platform::clearWidgetKeyboard(platform::readerRoot(editor), editor);
    }

    bool show() override
    {
        if (!editor)
            return false;
        // Android can keep the same panel open across editors without a
        // rectangle change. Read it after focus settles, outside dialog layout.
        QMetaObject::invokeMethod(this, &Keyboard::publishBounds, Qt::QueuedConnection);
        editor->setFocus();
        QGuiApplication::inputMethod()->show();
        return true;
    }

    void hide() override { QGuiApplication::inputMethod()->hide(); }

    void place() override { }

private:
    // Dialogs move their card above the keyboard that Android shows.
    void publishBounds()
    {
        if (!editor)
            return;
        auto *window = platform::readerRoot(editor);
        const auto bounds =
                keyboardBounds(window, QGuiApplication::inputMethod()->keyboardRectangle(),
                               window->devicePixelRatioF());
        if (bounds.isEmpty() || !editor->hasFocus())
            platform::clearWidgetKeyboard(window, editor);
        else
            platform::publishWidgetKeyboard(window, editor, {}, bounds);
    }

    QPointer<QWidget> editor;
    QMetaObject::Connection connection;
};
} // namespace kobalt::android
