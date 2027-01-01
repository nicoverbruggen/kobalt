#pragma once
#include <QApplication>
#include <QInputMethodEvent>
#include <QWidget>

namespace desktop_tests {
// The keyboard has shown these letters but hasn't sent a commit string yet.
inline void composeText(QWidget *editor, const QString &pending)
{
    QInputMethodEvent event(pending, {});
    QApplication::sendEvent(editor, &event);
}
} // namespace desktop_tests
