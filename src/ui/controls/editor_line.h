#pragma once
#include "ui/style/private_text.h"
#include <QColor>
#include <QFont>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

class QInputMethodEvent;
class QPainter;
class QWidget;

// The moc of Qt 5.2 does not read `namespace kobalt::ui`.
namespace kobalt {
namespace ui {
// The text that an input method is still composing at the cursor. Qt keeps
// it apart from the editor's text and does not give it to subclasses.
struct Composition
{
    QString text;
    int cursor = 0;
    bool hidesCursor = false;

    void read(const QInputMethodEvent *event);
    void finish(QWidget *editor);
};

// Dragging over the text selects it. On Android Qt instead moves the cursor
// in an editor with suggestions, whose text the system's handles select.
bool dragSelectsText(const QWidget *editor);
int editorCursorWidth(const QWidget *editor);

// One line of editable text, drawn by Kobalt's own text library. It gives the
// cursor and taps the same letter positions as the drawing. Positions in the
// text are UTF-16 offsets, as in Qt's editors; positions on the line are
// pixels from its left edge.
class EditorLine
{
public:
    struct Colors
    {
        QColor ink, selection, selectedInk;
    };

    // Shapes the text when it, its font or its underlined part changed. Without
    // a direction, the first letter with one decides.
    void set(const QString &text, const QFont &font, int underlineStart = 0,
             int underlineLength = 0, Qt::LayoutDirection direction = Qt::LayoutDirectionAuto);

    // Right-to-left text runs from the right edge.
    bool rightToLeft() const { return direction == Qt::RightToLeft; }

    // The width of the whole line.
    qreal width() const { return extent; }

    // Where the cursor stands before the letter at this offset.
    qreal cursorAt(int offset) const;
    // The offset of the cursor position closest to x.
    int offsetAt(qreal x) const;
    // Draws the part of the line inside `clip`. The line is as tall as its own
    // font's lines, also when a fallback face is taller, so that the baseline
    // stays in place while typing in another script.
    void paint(QPainter &painter, const QRect &clip, const QPoint &topLeft, const Colors &colors,
               int selectionStart = 0, int selectionEnd = 0) const;

private:
    QVector<QPair<int, int>> underline() const;

    QString text, layoutKey;
    QFont font;
    int underlineStart = 0, underlineLength = 0;
    Qt::LayoutDirection direction = Qt::LeftToRight;
    qreal extent = 0;
    QVector<PrivateTextCell> cells;
};
} // namespace ui
} // namespace kobalt
