#include "support/qt_compat.h"
#include "platform/api/reader_root.h"
#include "hosts/kobo/common/native_symbol.h"
#include "hosts/kobo/common/native_keyboard.h"
#include "platform/api/display_refresh.h"
#include "support/diagnostics.h"
#include "support/strings.h"
#include <QApplication>
#include <QGraphicsEffect>
#include <QLineEdit>
#include <QTextEdit>
#include <QLocale>
#include <QMetaType>
#include <QEvent>
#include <QTimer>
#include <QVariant>
#include <dlfcn.h>

namespace kobalt {
namespace {
struct Api
{
    void (*frame)(void *, QWidget *) = symbol<decltype(frame)>("_ZN13KeyboardFrameC1EP7QWidget");
    void (*destroyFrame)(QWidget *) = symbol<decltype(destroyFrame)>("_ZN13KeyboardFrameD0Ev");
    QObject *(*create)(QWidget *, int, const QLocale &) = symbol<decltype(create)>(
            "_ZN13KeyboardFrame14createKeyboardE14KeyboardScriptRK7QLocale");
    void (*receiver)(void *, QLineEdit *,
                     bool) = symbol<decltype(receiver)>("_ZN16KeyboardReceiverC1EP9QLineEditb");
    // The same receiver class for a text box of several lines.
    void (*textReceiver)(void *, QTextEdit *, bool) =
            symbol<decltype(textReceiver)>("_ZN16KeyboardReceiverC1EP9QTextEditb");
    void (*attach)(QObject *, QObject *, bool) = symbol<decltype(attach)>(
            "_ZN24SearchKeyboardController11setReceiverEP16KeyboardReceiverb");
    void (*goText)(QObject *, const QString &) =
            symbol<decltype(goText)>("_ZN24SearchKeyboardController9setGoTextERK7QString");
    QMetaType frameType{ symbol<const QtPrivate::QMetaTypeInterface *>(
            "_ZN9QtPrivate25QMetaTypeInterfaceWrapperI13KeyboardFrameE8metaTypeE") };
    QMetaType receiverType{ symbol<const QtPrivate::QMetaTypeInterface *>(
            "_ZN9QtPrivate25QMetaTypeInterfaceWrapperI16KeyboardReceiverE8metaTypeE") };

    bool valid() const
    {
        return frame && destroyFrame && create && receiver && attach && goText
                && frameType.sizeOf() == 40 && receiverType.sizeOf() == 36;
    }
};

const Api &api()
{
    static const Api value;
    return value;
}
} // namespace

NativeKeyboard::NativeKeyboard(QWidget *parent, QWidget *editor)
    : QObject(parent),
      editor(editor),
      host(parent),
      window(platform::readerRoot(parent)),
      submitText(strings::get("search_panel.search"))
{
    editor->installEventFilter(this);
    // A text box receives taps on its viewport.
    if (auto *text = qobject_cast<QTextEdit *>(editor))
        text->viewport()->installEventFilter(this);
}

NativeKeyboard::~NativeKeyboard()
{
    clearBounds();
    if (frame)
        api().destroyFrame(frame);
}

bool NativeKeyboard::create()
{
    auto *line = qobject_cast<QLineEdit *>(editor);
    auto *text = qobject_cast<QTextEdit *>(editor);
    if (!api().valid() || !editor || !host || (!line && !(text && api().textReceiver)))
        return false;
    if (!frame) {
        // 5.18 exports both allocation sizes in its Qt metatypes. The native
        // deleting destructor releases the frame and its QObject children.
        void *storage = ::operator new(size_t(api().frameType.sizeOf()));
        try {
            api().frame(storage, host);
        } catch (...) {
            ::operator delete(storage);
            return false;
        }
        frame = static_cast<QWidget *>(storage);
        frame->setObjectName("searchKeyboard");
        frame->installEventFilter(this);
        frame->setPalette(QApplication::palette());
        frame->setStyleSheet("QWidget{background:white;color:black;}");
        styleNativeKeyboard(frame);
    }
    auto *controller = api().create(frame, script, QLocale());
    if (!controller)
        return false;
    // AbstractController reparents itself to the VirtualKeyboard view when
    // loading it. That view remains a child of our KeyboardFrame.
    auto *owner = qobject_cast<QWidget *>(controller->parent());
    if (!owner || (owner != frame && !frame->isAncestorOf(owner)))
        return false;
    void *storage = ::operator new(size_t(api().receiverType.sizeOf()));
    try {
        if (line)
            api().receiver(storage, line, false);
        else
            api().textReceiver(storage, text, false);
    } catch (...) {
        ::operator delete(storage);
        return false;
    }
    // LibraryFinderController uses this same sequence. The receiver constructor
    // parents it to the editor; setReceiver retains a guarded QObject pointer.
    api().attach(controller, static_cast<QObject *>(storage), true);
    api().goText(controller, submitText);
    connect(controller, SIGNAL(commitRequested()), this, SLOT(commit()));
    connect(controller, SIGNAL(returnPressed()), this, SLOT(commit()));
    connect(controller, SIGNAL(languageChanged(KeyboardScript)), this,
            SLOT(changeScript(KeyboardScript)));
    for (auto *widget : frame->findChildren<QWidget *>())
        platform::textRefresh(widget);
    platform::textRefresh(frame);
    ready = true;
    return true;
}

bool NativeKeyboard::show()
{
    if (!host || !editor)
        return false;
    if (!ready && !create()) {
        diagnostic("search-keyboard-unavailable");
        return false;
    }
    QPointer<NativeKeyboard> guard(this);
    const bool opening = !frame->isVisible();
    place();
    if (!guard || !frame || !host || !editor)
        return false;
    if (opening) {
        frame->show();
        if (!guard || !frame)
            return false;
        frame->raise();
    }
    if (!guard || !frame || !editor)
        return false;
    // Redraw the theme only when opening, not for queued focus events.
    if (opening && frame->graphicsEffect())
        frame->graphicsEffect()->update();
    // A focus event leads here again, so do not repeat it.
    if (!editor->hasFocus())
        editor->setFocus();
    return bool(guard);
}

void NativeKeyboard::place()
{
    if (!frame || !host)
        return;
    frame->resize(host->width(), qMax(1, frame->sizeHint().height()));
    const int height = qMax(1, frame->sizeHint().height());
    frame->setGeometry(0, host->height() - height, host->width(), height);
    if (frame->isVisible())
        publishBounds();
}

void NativeKeyboard::hide()
{
    const auto visibleFrame = frame;
    clearBounds();
    if (visibleFrame)
        visibleFrame->hide();
}

void NativeKeyboard::commit()
{
    // Search hides the keyboard after submission. Ignore the follow-up signal.
    if (frame && frame->isVisible() && host && host->isVisible()) {
        const auto callback = submitted;
        if (callback)
            callback();
    }
}

void NativeKeyboard::changeScript(KeyboardScript value)
{
    script = int(value);
    ready = false;
    kobalt::qt::later(0, this, [this] {
        // Dismissing the editor cancels this opening, but keeps its chosen script.
        if (host && host->isVisible() && frame && frame->isVisible())
            show();
    });
}

bool NativeKeyboard::eventFilter(QObject *object, QEvent *event)
{
    QPointer<NativeKeyboard> guard(this);
    if (object == frame && event->type() == QEvent::Hide)
        clearBounds();
    else if (object == frame && event->type() == QEvent::Show)
        publishBounds(); // Waking can show the frame without refocusing the editor.
    if (!guard)
        return false;
    const bool viewport = qobject_cast<QTextEdit *>(editor)
            && object == static_cast<QTextEdit *>(editor.data())->viewport();
    // A tap asks for the keyboard even when Qt has lost track of the editor's focus.
    const bool tapped =
            (object == editor || viewport) && event->type() == QEvent::MouseButtonRelease;
    if (tapped || (object == editor && event->type() == QEvent::FocusIn))
        kobalt::qt::later(0, this, [this, tapped] {
            if (host && host->isVisible() && editor && (tapped || editor->hasFocus()))
                show();
        });
    return QObject::eventFilter(object, event);
}
} // namespace kobalt
