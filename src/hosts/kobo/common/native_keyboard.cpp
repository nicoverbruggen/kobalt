#include "native_keyboard.h"
#include "platform/api/keyboard_state.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QApplication>
#include <QGraphicsEffect>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QVariant>

namespace kobalt {
void (*nativeKeyboardRepaint)(QWidget *, bool) = nullptr;

namespace {
class KeyboardTheme final : public QGraphicsEffect
{
public:
    explicit KeyboardTheme(QWidget *frame) : QGraphicsEffect(frame), frame(frame) { }

protected:
    void draw(QPainter *painter) override
    {
        const bool dark = ui::darkTheme(frame);
        if (!dark) {
            drawSource(painter);
            return;
        }
        QPoint offset;
        const auto source = sourcePixmap(Qt::DeviceCoordinates, &offset, NoPad);
        auto image = source.toImage().convertToFormat(QImage::Format_ARGB32);
        image.invertPixels(QImage::InvertRgb);
        painter->save();
        painter->setWorldTransform(QTransform());
        painter->drawImage(offset, image);
        painter->restore();
    }

private:
    QWidget *frame;
};
} // namespace

void NativeKeyboard::publishBounds()
{
    const auto target = window;
    const auto owner = frame;
    if (!target || !owner || !owner->isVisible())
        return;
    const QRect bounds(owner->mapTo(target, QPoint()), owner->size());
    boundsOwner = owner;
    platform::publishNativeKeyboard(target, owner, editor, bounds);
}

void NativeKeyboard::clearBounds()
{
    const auto target = window;
    const auto owner = boundsOwner;
    boundsOwner = nullptr;
    platform::clearNativeKeyboard(target, owner, editor);
}

void styleNativeKeyboard(QWidget *frame)
{
    ui::WidgetTheme::useNativeColors(frame);
    auto palette = ui::readerPalette(QApplication::palette(), false);
    // Resolve every role so native icons cannot inherit the reader's dark ink.
    for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
        for (int role = 0; role < QPalette::NColorRoles; ++role)
            palette.setBrush(group, static_cast<QPalette::ColorRole>(role),
                             palette.brush(group, static_cast<QPalette::ColorRole>(role)));
    frame->setPalette(palette);
    // Nickel paints literal black and white instead of using its palette.
    // Invert its complete output so labels, icons and press feedback agree.
    if (nativeKeyboardRepaint)
        frame->setGraphicsEffect(new KeyboardTheme(frame));
}
} // namespace kobalt

extern "C" __attribute__((visibility("default"))) void kobalt_keyboard_repaint(QWidget *widget,
                                                                               bool fast)
{
    for (auto *parent = widget; parent; parent = parent->parentWidget()) {
        if (parent->objectName() == "searchKeyboard") {
            // Nickel's immediate key repaint bypasses widget effects. Let Qt
            // repaint the keyboard through its theme effect instead.
            widget->update();
            return;
        }
    }
    kobalt::nativeKeyboardRepaint(widget, fast);
}

#include "moc_native_keyboard.cpp"
