#pragma once
#include "editor_line.h"
#include <QElapsedTimer>
#include <QLineEdit>

// The moc of Qt 5.2 does not read `namespace kobalt::ui`.
namespace kobalt {
namespace ui {
// The text field for every line of input. QLineEdit keeps the text, cursor,
// selection, undo history and input method, so Nickel's keyboard and all
// QLineEdit signals work with it. This class draws the text with Kobalt's
// own library and its fallback fonts, and so also places the cursor, scrolls
// a long line and finds the letter under a tap: Qt would use the widths of
// its own fonts for these.
class TextField : public QLineEdit
{
    Q_OBJECT
public:
    explicit TextField(QWidget *parent = nullptr);

    // The text as drawn: bullets for a password, and the text that an input
    // method is still composing.
    QString shownText() const;
    // Finish pending input before reading the submitted value or moving the cursor.
    void finishComposition();
    // Drop pending input without inserting it into the field.
    void discardComposition();
    // The cursor at this place in shownText(), in the field's coordinates.
    QRect cursorRectAt(int offset) const;
    // The offset in shownText() closest to a point in the field.
    int offsetAt(const QPoint &position) const;

    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    // Qt calls this one by name, on Android to drag a selection handle.
    Q_INVOKABLE QVariant inputMethodQuery(Qt::InputMethodQuery query,
                                          const QVariant &argument) const;

signals:
    void compositionChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    // The box of the line inside the field's margins.
    QRect lineBox() const;
    // Lays out the current text and scrolls it so that the cursor shows.
    void arrange() const;
    int shownCursor() const;
    // The end of the selection that stays in place.
    int anchor() const;
    bool insideComposition(const QPoint &position) const;
    void placeCursor(int offset, bool select);

    mutable EditorLine line;
    // The left edge of the line, in the field's coordinates, before scrolling.
    mutable int lineLeft = 0;
    mutable int scroll = 0;
    Composition composition;
    bool composing = false;
    bool focused = false;
    // Moving the finger after a double or triple tap keeps what it selected.
    bool dragging = false;
    QElapsedTimer doubleClick;
    QPoint doubleClickPosition;
};

void clearQueryFocus(QLineEdit *query);
} // namespace ui
} // namespace kobalt
