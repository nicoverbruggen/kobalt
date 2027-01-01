#pragma once
#include "editor_line.h"
#include <QElapsedTimer>
#include <QHash>
#include <QTextEdit>
#include <QTimer>

// The moc of Qt 5.2 does not read `namespace kobalt::ui`.
namespace kobalt {
namespace ui {
// The text box for input of several lines. As in TextField, Qt keeps the
// text, cursor, selection, undo history and input method, and this class
// draws the text. So it also wraps the lines, scrolls to the cursor and
// finds the letter under a tap.
class TextBox : public QTextEdit
{
    Q_OBJECT
public:
    explicit TextBox(QWidget *parent = nullptr);
    // The border and padding sit around the viewport, which a scroll area
    // places by these margins, not by its contents margins.
    using QTextEdit::setViewportMargins;

    // The text as drawn, with the part an input method is still composing.
    QString shownText() const;
    // Finish pending input before reading the submitted value or moving the cursor.
    void finishComposition();
    // Places in shownText(), and positions in the viewport.
    QRect cursorRectAt(int offset) const;
    int offsetAt(const QPoint &position) const;

    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    // Qt calls this one by name, on Android to drag a selection handle.
    Q_INVOKABLE QVariant inputMethodQuery(Qt::InputMethodQuery query,
                                          const QVariant &argument) const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool viewportEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    struct Row
    {
        int start = 0, length = 0;
        Qt::LayoutDirection direction = Qt::LeftToRight;
        // The next row continues the same paragraph.
        bool wrapped = false;
    };

    // What one row on the screen shows, to repaint only the rows that change.
    struct Drawn
    {
        QString text;
        int selectionStart, selectionEnd, underlineStart, underlineLength, cursor;
        bool rightToLeft;

        bool operator==(const Drawn &other) const
        {
            return text == other.text && selectionStart == other.selectionStart
                    && selectionEnd == other.selectionEnd && underlineStart == other.underlineStart
                    && underlineLength == other.underlineLength && cursor == other.cursor
                    && rightToLeft == other.rightToLeft;
        }
    };

    QVector<Row> wrap(const QString &paragraph) const;
    // Wraps the paragraphs that changed.
    void arrange() const;
    // Shows the cursor and repaints what changed since the last call.
    void refresh();
    int pitch() const;
    int rowAt(int offset) const;
    EditorLine rowLine(int row) const;
    int rowLeft(const EditorLine &line) const;
    Drawn drawn(int row) const;
    int offsetInRow(int row, int x) const;
    int shownCursor() const;
    bool cursorShows() const;
    bool moveByRow(QKeyEvent *event);
    bool insideComposition(const QPoint &position) const;
    void placeCursor(int offset, bool select);
    void dragTo(const QPoint &position);

    mutable QString text, layoutKey;
    mutable int layoutWidth = -1;
    mutable QVector<Row> rows;
    mutable QHash<QString, QVector<Row>> paragraphs;
    QVector<Drawn> shown;
    int scroll = 0;
    // The place that Up and Down keep to while they cross shorter rows.
    int column = -1;
    Composition composition;
    bool composing = false, focused = false;
    // Moving the finger after a double or triple tap keeps what it selected.
    bool dragging = false;
    QTimer dragScroll;
    QPoint dragPosition;
    QElapsedTimer doubleClick;
    QPoint doubleClickPosition;
};
} // namespace ui
} // namespace kobalt
