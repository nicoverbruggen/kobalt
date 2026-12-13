#include "query_edit.h"

namespace kobalt::ui {
QueryEdit::QueryEdit(QWidget *parent) : QLineEdit(parent)
{
    prepareNativeEditor(this);
}

void QueryEdit::keyReleaseEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        // Android can queue a keyboard show on release after submission
        // has already hidden it.
        QWidget::keyReleaseEvent(event);
        return;
    }
    QLineEdit::keyReleaseEvent(event);
}

void clearQueryFocus(QLineEdit *query)
{
    if (query->hasFocus()) {
        // Clear the proxy first so Qt delivers FocusOut to its embedded editor
        // and stops the cursor timer.
        for (auto *widget = static_cast<QWidget *>(query); widget;
             widget = widget->parentWidget()) {
            if (auto *proxy = widget->graphicsProxyWidget()) {
                proxy->clearFocus();
                break;
            }
        }
    }
    query->clearFocus();
}
} // namespace kobalt::ui
