#pragma once
#include "reader_refresh.h"
#include <QPointer>
#include <QTextEdit>

namespace kobalt::platform {
// Only one note can be open. Its hidden predecessor can await deleteLater().
inline void setNoteEditor(QWidget *window, QTextEdit *editor)
{
    detail::WindowRefreshState::ensure(window).noteEditor = editor;
}

inline QTextEdit *noteEditor(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state ? state->noteEditor.data() : nullptr;
}

inline QRect keyboardBounds(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state ? state->keyboardBounds.value : QRect();
}

inline QRect keyboardEditorBounds(const QWidget *window)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state ? state->keyboardEditorBounds.value : QRect();
}

inline void setKeyboardBounds(QWidget *window, const QRect &bounds)
{
    detail::WindowRefreshState::ensure(window).keyboardBounds.replace(window, bounds);
}

inline void setKeyboardEditorBounds(QWidget *window, const QRect &bounds)
{
    detail::WindowRefreshState::ensure(window).keyboardEditorBounds.replace(window, bounds);
}

inline bool ownsKeyboardBounds(const QWidget *window, const QObject *owner)
{
    const auto *state = detail::WindowRefreshState::find(window);
    return state && owner && state->keyboardOwner.value == owner;
}

namespace detail {
// Nickel edits plain QLineEdit and QTextEdit instances as well as Kobalt fields.
class NativeEditorState final : public QObject
{
public:
    explicit NativeEditorState(QWidget *editor) : QObject(editor) { }

    static NativeEditorState *find(const QWidget *editor)
    {
        for (auto *child : editor->children())
            if (auto *state = dynamic_cast<NativeEditorState *>(child))
                return state;
        return nullptr;
    }

    const QObject *owner = nullptr;
    PendingHint<bool, RefreshHint::NativeKeyboardEditor> active;
};

// Every notification may synchronously close, replace or even reopen the
// keyboard. A nested publication supersedes the rest of the outer one.
class KeyboardUpdate
{
public:
    explicit KeyboardUpdate(QWidget *target)
        : window(target),
          state(&WindowRefreshState::ensure(target)),
          revision(++state->keyboardRevision)
    {
    }

    bool current() const { return window && state && state->keyboardRevision == revision; }

    QPointer<QWidget> window;
    QPointer<WindowRefreshState> state;
    const quint64 revision;
};
} // namespace detail

inline bool nativeKeyboardEditor(const QWidget *editor)
{
    const auto *state = detail::NativeEditorState::find(editor);
    return state && state->active.value;
}

inline void setNativeKeyboardEditor(QWidget *editor, const QObject *owner, bool active)
{
    auto *state = detail::NativeEditorState::find(editor);
    if (!state)
        state = new detail::NativeEditorState(editor);
    if (!active && state->owner && state->owner != owner)
        return;
    state->owner = active ? owner : nullptr;
    state->active.replace(editor, active);
}

// The widget keyboard publishes the editor first. Its controller may be
// destroyed from the editor notification while the panel awaits deleteLater.
inline void publishWidgetKeyboard(QWidget *window, QWidget *panel, const QRect &editor,
                                  const QRect &bounds)
{
    const QPointer<QWidget> owner(panel);
    detail::KeyboardUpdate update(window);
    const auto previous = update.state->keyboardEditorBounds.replace(window, editor);
    if (!update.current())
        return;
    if (!owner || !owner->isVisible()) {
        setKeyboardEditorBounds(window, previous);
        return;
    }
    update.state->keyboardOwner.replace(window, panel);
    if (update.current() && owner)
        setKeyboardBounds(window, bounds);
}

inline void clearWidgetKeyboard(QWidget *window, const QObject *owner)
{
    if (!window || !ownsKeyboardBounds(window, owner))
        return;
    detail::KeyboardUpdate update(window);
    setKeyboardEditorBounds(window, {});
    if (update.current())
        update.state->keyboardOwner.replace(window, nullptr);
    if (update.current())
        setKeyboardBounds(window, {});
}

// Nickel publishes the frame first. Only the widget keyboard uses the
// editor rectangle. Nickel marks the field itself for partial text refresh.
inline void publishNativeKeyboard(QWidget *window, QWidget *frame, QWidget *editor,
                                  const QRect &bounds)
{
    const QPointer<QWidget> owner(frame), field(editor);
    detail::KeyboardUpdate update(window);
    update.state->keyboardOwner.replace(window, frame);
    if (!update.current() || !owner)
        return;
    setKeyboardEditorBounds(window, {});
    if (update.current() && owner && field)
        setNativeKeyboardEditor(field, frame, true);
    if (update.current() && owner)
        setKeyboardBounds(window, bounds);
}

inline void clearNativeKeyboard(QWidget *window, const QObject *owner, QWidget *editor)
{
    if (!window || !ownsKeyboardBounds(window, owner)) {
        if (editor)
            setNativeKeyboardEditor(editor, owner, false);
        return;
    }
    detail::KeyboardUpdate update(window);
    if (editor)
        setNativeKeyboardEditor(editor, owner, false);
    if (update.current())
        update.state->keyboardOwner.replace(window, nullptr);
    if (update.current())
        setKeyboardEditorBounds(window, {});
    if (update.current())
        setKeyboardBounds(window, {});
}
} // namespace kobalt::platform
