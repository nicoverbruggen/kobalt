#include "text_box.h"
#include "ui/input/input.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QTextBlock>
#include <QTextBoundaryFinder>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>

namespace kobalt::ui {
TextBox::TextBox(QWidget *parent) : QTextEdit(parent)
{
    // Qt would insert dropped text at a place it finds with its own fonts.
    viewport()->setAcceptDrops(false);
    dragScroll.setInterval(120);
    connect(&dragScroll, &QTimer::timeout, this, [this] { dragTo(dragPosition); });
    const auto changed = [this] {
        if (composing)
            return;
        // Any change that the input method did not make ends its composition.
        composition = {};
        refresh();
    };
    connect(this, &QTextEdit::textChanged, this, changed);
    connect(this, &QTextEdit::cursorPositionChanged, this, changed);
    connect(this, &QTextEdit::selectionChanged, this, changed);
}

QString TextBox::shownText() const
{
    auto value = toPlainText();
    return value.insert(qMin(textCursor().position(), int(value.size())), composition.text);
}

int TextBox::shownCursor() const
{
    return textCursor().position() + (composition.text.isEmpty() ? 0 : composition.cursor);
}

int TextBox::pitch() const
{
    return qMax(1, interfaceLineHeight(font()));
}

QVector<TextBox::Row> TextBox::wrap(const QString &paragraph) const
{
    const auto direction = paragraph.isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight;
    const int width = qMax(1, layoutWidth - editorCursorWidth(this));
    QVector<int> ends;
    QTextBoundaryFinder letters(QTextBoundaryFinder::Grapheme, paragraph);
    for (int end = letters.toNextBoundary(); end >= 0; end = letters.toNextBoundary())
        ends.append(end);
    QTextBoundaryFinder breaks(QTextBoundaryFinder::Line, paragraph);
    QVector<Row> result;
    qreal unitAdvance = 0;
    const int limit = paragraph.size();
    int start = 0;
    do {
        int end = fittingTextEnd(
                ends, start, limit, width,
                [&](int candidate) {
                    return measurePrivateText(paragraph.mid(start, candidate - start), font(), {},
                                              PrivateTextEmphasis::Synthetic, direction);
                },
                unitAdvance);
        // A letter wider than the box still takes a row.
        if (end == start && start < limit)
            end = *std::upper_bound(ends.cbegin(), ends.cend(), start);
        // Spaces that do not fit stay at the end of the row.
        int spaces = end;
        while (spaces < limit && paragraph[spaces].isSpace())
            ++spaces;
        if (spaces > end) {
            end = spaces;
        } else if (end < limit) {
            breaks.setPosition(end);
            const int wordEnd = breaks.isAtBoundary() ? end : breaks.toPreviousBoundary();
            if (wordEnd > start)
                end = wordEnd;
        }
        result.append({ start, end - start, direction, end < limit });
        start = end;
    } while (start < limit);
    return result;
}

void TextBox::arrange() const
{
    const auto value = shownText();
    const auto key = privateLayoutKey(font());
    const int width = viewport()->width();
    if (!rows.isEmpty() && value == text && key == layoutKey && width == layoutWidth)
        return;
    if (key != layoutKey || width != layoutWidth)
        paragraphs.clear();
    text = value;
    layoutKey = key;
    layoutWidth = width;
    rows.clear();
    QHash<QString, QVector<Row>> used;
    int start = 0;
    while (true) {
        const int separator = text.indexOf('\n', start);
        const auto paragraph = text.mid(start, separator < 0 ? -1 : separator - start);
        auto known = used.constFind(paragraph);
        if (known == used.cend()) {
            const auto before = paragraphs.constFind(paragraph);
            known = used.insert(paragraph,
                                before == paragraphs.cend() ? wrap(paragraph) : before.value());
        }
        for (auto row : known.value()) {
            row.start += start;
            rows.append(row);
        }
        if (separator < 0)
            break;
        start = separator + 1;
    }
    paragraphs = used;
}

int TextBox::rowAt(int offset) const
{
    const auto after =
            std::upper_bound(rows.cbegin(), rows.cend(), offset,
                             [](int value, const Row &row) { return value < row.start; });
    return qMax(0, int(after - rows.cbegin()) - 1);
}

TextBox::Drawn TextBox::drawn(int index) const
{
    const auto &row = rows[index];
    const int end = row.start + row.length;
    const auto cursor = textCursor();
    const auto inRow = [&](int offset) { return qBound(row.start, offset, end) - row.start; };
    const int composed = cursor.position(), composedEnd = composed + composition.text.size();
    const int underlineStart = inRow(composed);
    // A selected line break has no letter to mark.
    return { text.mid(row.start, row.length),
             inRow(cursor.selectionStart()),
             inRow(cursor.selectionEnd()),
             underlineStart,
             inRow(composedEnd) - underlineStart,
             cursorShows() && rowAt(shownCursor()) == index ? shownCursor() - row.start : -1,
             row.direction == Qt::RightToLeft };
}

EditorLine TextBox::rowLine(int index) const
{
    const auto row = drawn(index);
    EditorLine line;
    line.set(row.text, font(), row.underlineStart, row.underlineLength,
             row.rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
    return line;
}

int TextBox::rowLeft(const EditorLine &line) const
{
    // Spaces at the end of a full row hang past its edge.
    return line.rightToLeft() ? layoutWidth - editorCursorWidth(this) - qCeil(line.width()) : 0;
}

QRect TextBox::cursorRectAt(int offset) const
{
    arrange();
    const int index = rowAt(offset), width = editorCursorWidth(this);
    const auto line = rowLine(index);
    const int x = rowLeft(line) + qRound(line.cursorAt(offset - rows[index].start));
    return QRect(qBound(0, x, qMax(0, layoutWidth - width)), index * pitch() - scroll, width,
                 pitch());
}

int TextBox::offsetInRow(int index, int x) const
{
    const auto &row = rows[index];
    const auto line = rowLine(index);
    int offset = line.offsetAt(x - rowLeft(line));
    // The cursor after the last letter of a wrapped row would show on the row
    // below, so stay before that letter, which is mostly a space.
    if (row.wrapped && offset == row.length && row.length > 0) {
        QTextBoundaryFinder letters(QTextBoundaryFinder::Grapheme, text);
        letters.setPosition(row.start + offset);
        offset = qMax(0, int(letters.toPreviousBoundary()) - row.start);
    }
    return row.start + offset;
}

int TextBox::offsetAt(const QPoint &position) const
{
    arrange();
    return offsetInRow(
            qBound(0, qFloor(qreal(position.y() + scroll) / pitch()), int(rows.size()) - 1),
            position.x());
}

bool TextBox::cursorShows() const
{
    return focused && !isReadOnly() && !composition.hidesCursor;
}

void TextBox::refresh()
{
    arrange();
    const int height = viewport()->height(), row = rowAt(shownCursor());
    const int before = scroll;
    // A box lower than one row shows the top of the cursor's row.
    const int top = row * pitch();
    scroll = qBound(qBound(0, top + pitch() - height, top), scroll, top);
    scroll = qBound(0, scroll, qMax(0, int(rows.size()) * pitch() - height));
    QVector<Drawn> next;
    for (int index = scroll / pitch(); index < rows.size() && index * pitch() < scroll + height;
         ++index)
        next.append(drawn(index));
    // Letters of a taller script can reach into the rows beside theirs.
    const int reach = pitch() / 4;
    for (int i = 0; i < qMax(next.size(), shown.size()); ++i)
        if (i >= next.size() || i >= shown.size() || !(next[i] == shown[i])) {
            const int top = (scroll / pitch() + i) * pitch() - scroll;
            viewport()->update(0, top - reach, viewport()->width(), pitch() + 2 * reach);
        }
    if (scroll % pitch() != before % pitch() || text.isEmpty())
        viewport()->update();
    shown = next;
}

void TextBox::paintEvent(QPaintEvent *event)
{
    if (!needsPrivateText(QStringLiteral(" "), font())) {
        // Before the bundled fonts are ready only Qt can draw.
        QTextEdit::paintEvent(event);
        return;
    }
    arrange();
    QPainter painter(viewport());
    const auto area = viewport()->rect();
    if (text.isEmpty() && !placeholderText().isEmpty()) {
        EditorLine hint;
        hint.set(elideInterfaceText(placeholderText(), font(), area.width()), font());
        hint.paint(painter, area, { rowLeft(hint), 0 }, { toneColor(this, Tone::Note), {}, {} });
    }
    const auto colors = palette();
    const EditorLine::Colors inks{ colors.color(QPalette::Text), colors.color(QPalette::Highlight),
                                   colors.color(QPalette::HighlightedText) };
    for (int index = scroll / pitch();
         index < rows.size() && index * pitch() < scroll + area.height(); ++index) {
        const auto row = drawn(index);
        const auto line = rowLine(index);
        line.paint(painter, area, { rowLeft(line), index * pitch() - scroll }, inks,
                   row.selectionStart, row.selectionEnd);
        // The cursor does not blink: on e-ink every blink refreshes the screen.
        if (row.cursor >= 0)
            painter.fillRect(cursorRectAt(shownCursor()), inks.ink);
    }
}

void TextBox::resizeEvent(QResizeEvent *event)
{
    QTextEdit::resizeEvent(event);
    refresh();
    viewport()->update();
}

void TextBox::changeEvent(QEvent *event)
{
    QTextEdit::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        refresh();
        viewport()->update();
    }
}

void TextBox::scrollContentsBy(int, int)
{
    // Qt scrolls by its own wrapping of the text. refresh() scrolls instead.
}

void TextBox::wheelEvent(QWheelEvent *event)
{
    arrange();
    const int end = qMax(0, int(rows.size()) * pitch() - viewport()->height());
    // One notch is 120 units and moves three rows.
    scroll = qBound(0, scroll - event->angleDelta().y() * 3 * pitch() / 120, end);
    // refresh() compares with rows that no longer show.
    shown.clear();
    viewport()->update();
    event->accept();
}

void TextBox::placeCursor(int offset, bool select)
{
    auto cursor = textCursor();
    cursor.setPosition(qBound(0, offset, int(toPlainText().size())),
                       select ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
    setTextCursor(cursor);
}

bool TextBox::moveByRow(QKeyEvent *event)
{
    enum Move { Up, Down, PageUp, PageDown, Start, End };

    static constexpr struct
    {
        QKeySequence::StandardKey key;
        Move move;
        bool select;
    } moves[] = {
        { QKeySequence::MoveToPreviousLine, Up, false },
        { QKeySequence::SelectPreviousLine, Up, true },
        { QKeySequence::MoveToNextLine, Down, false },
        { QKeySequence::SelectNextLine, Down, true },
        { QKeySequence::MoveToPreviousPage, PageUp, false },
        { QKeySequence::SelectPreviousPage, PageUp, true },
        { QKeySequence::MoveToNextPage, PageDown, false },
        { QKeySequence::SelectNextPage, PageDown, true },
        { QKeySequence::MoveToStartOfLine, Start, false },
        { QKeySequence::SelectStartOfLine, Start, true },
        { QKeySequence::MoveToEndOfLine, End, false },
        { QKeySequence::SelectEndOfLine, End, true },
    };

    const auto found = std::find_if(std::begin(moves), std::end(moves),
                                    [&](const auto &entry) { return event->matches(entry.key); });
    if (found == std::end(moves))
        return false;
    const QPointer<TextBox> guard(this);
    finishComposition();
    if (!guard)
        return true;
    arrange();
    const int position = textCursor().position(), row = rowAt(position);
    if (found->move == Start || found->move == End) {
        column = -1;
        // A caret stays on this row. A selection must reach the next row's
        // start to include the last letter, unless the row ends in a space.
        const auto &line = rows[row];
        const int end = line.start + line.length;
        if (found->move == End && found->select && line.wrapped && line.length > 0
            && !text.at(end - 1).isSpace()) {
            placeCursor(end, true);
            return true;
        }
        const bool toLeft = (found->move == Start) == (line.direction == Qt::LeftToRight);
        placeCursor(offsetInRow(row, toLeft ? -1 : layoutWidth + 1), found->select);
        return true;
    }
    const int page = qMax(1, viewport()->height() / pitch());
    const int step = found->move == Up ? -1
            : found->move == Down      ? 1
            : found->move == PageUp    ? -page
                                       : page;
    const int target = qBound(0, row + step, int(rows.size()) - 1);
    const int kept = column >= 0 ? column : cursorRectAt(position).x();
    if (target != row)
        placeCursor(offsetInRow(target, kept), found->select);
    if (guard)
        column = kept;
    return true;
}

void TextBox::keyPressEvent(QKeyEvent *event)
{
    if (moveByRow(event)) {
        event->accept();
        return;
    }
    column = -1;
    QTextEdit::keyPressEvent(event);
}

bool TextBox::insideComposition(const QPoint &position) const
{
    if (composition.text.isEmpty())
        return false;
    const int start = textCursor().position(), offset = offsetAt(position);
    return offset >= start && offset <= start + composition.text.size();
}

void TextBox::finishComposition()
{
    if (composition.text.isEmpty())
        return;
    // The composed text stays where it is, so a tap finds the same letter.
    QGuiApplication::inputMethod()->commit();
    composition = {};
}

bool TextBox::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::TouchCancel || event->type() == QEvent::UngrabMouse
        || event->type() == QEvent::Hide) {
        dragging = false;
        dragScroll.stop();
    }
    return QTextEdit::viewportEvent(event);
}

void TextBox::mousePressEvent(QMouseEvent *event)
{
    dragScroll.stop();
    const auto position = mousePosition(event).toPoint();
    column = -1;
    dragging = false;
    if (event->button() == Qt::RightButton || insideComposition(position))
        return;
    const bool triple = doubleClick.isValid()
            && doubleClick.elapsed() < QApplication::doubleClickInterval()
            && (position - doubleClickPosition).manhattanLength()
                    < QApplication::startDragDistance();
    doubleClick.invalidate();
    if (triple) {
        auto cursor = textCursor();
        // Selecting the block would also take the line break before it.
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        setTextCursor(cursor);
        return;
    }
    const QPointer<TextBox> guard(this);
    finishComposition();
    if (!guard)
        return;
    dragging = true;
    placeCursor(offsetAt(position), event->modifiers().testFlag(Qt::ShiftModifier));
}

void TextBox::mouseMoveEvent(QMouseEvent *event)
{
    const auto position = mousePosition(event).toPoint();
    dragScroll.stop();
    if (!dragging || !event->buttons().testFlag(Qt::LeftButton) || insideComposition(position))
        return;
    dragTo(position);
}

void TextBox::dragTo(const QPoint &position)
{
    const int offset = offsetAt(position);
    if (offset == textCursor().position()) {
        dragScroll.stop();
        return;
    }
    // Moving the cursor scrolls the next row into reach. Keep extending a
    // selection even when the pointer rests just beyond the viewport.
    const bool select = dragSelectsText(this);
    if (select && (position.y() < 0 || position.y() >= viewport()->height())) {
        dragPosition = position;
        dragScroll.start();
    }
    placeCursor(offset, select);
}

void TextBox::mouseReleaseEvent(QMouseEvent *event)
{
    dragging = false;
    dragScroll.stop();
    const auto position = mousePosition(event).toPoint();
    if (insideComposition(position)) {
        QGuiApplication::inputMethod()->invokeAction(QInputMethod::Click,
                                                     offsetAt(position) - textCursor().position());
        return;
    }
    // Qt asks for the host's keyboard here. It does not move the cursor.
    QTextEdit::mouseReleaseEvent(event);
}

void TextBox::mouseDoubleClickEvent(QMouseEvent *event)
{
    dragScroll.stop();
    if (event->button() != Qt::LeftButton)
        return;
    dragging = false;
    const QPointer<TextBox> guard(this);
    finishComposition();
    if (!guard)
        return;
    doubleClickPosition = mousePosition(event).toPoint();
    doubleClick.start();
    auto cursor = textCursor();
    cursor.setPosition(qMin(offsetAt(doubleClickPosition), int(toPlainText().size())));
    cursor.select(QTextCursor::WordUnderCursor);
    setTextCursor(cursor);
}

void TextBox::inputMethodEvent(QInputMethodEvent *event)
{
    if (!isReadOnly())
        composition.read(event);
    const QPointer<TextBox> guard(this);
    composing = true;
    QTextEdit::inputMethodEvent(event);
    if (!guard)
        return;
    composing = false;
    refresh();
}

void TextBox::focusInEvent(QFocusEvent *event)
{
    focused = true;
    QTextEdit::focusInEvent(event);
    refresh();
}

void TextBox::focusOutEvent(QFocusEvent *event)
{
    dragging = false;
    dragScroll.stop();
    focused = false;
    QTextEdit::focusOutEvent(event);
    refresh();
}

QVariant TextBox::inputMethodQuery(Qt::InputMethodQuery query) const
{
    return inputMethodQuery(query, QVariant());
}

QVariant TextBox::inputMethodQuery(Qt::InputMethodQuery query, const QVariant &argument) const
{
    const auto origin = viewport()->pos();
    if (query == Qt::ImCursorRectangle)
        return cursorRectAt(shownCursor()).translated(origin);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (query == Qt::ImAnchorRectangle)
        return cursorRectAt(textCursor().anchor()).translated(origin);
    const auto point = argument.toPointF();
    if (!point.isNull()) {
        const auto value = toPlainText();
        const int offset = qMin(offsetAt(point.toPoint() - origin), int(value.size()));
        if (query == Qt::ImCursorPosition)
            return offset - textCursor().block().position();
        if (query == Qt::ImAbsolutePosition)
            return offset;
        if (query == Qt::ImTextBeforeCursor)
            return value.left(offset);
        if (query == Qt::ImTextAfterCursor)
            return value.mid(offset);
    }
#else
    Q_UNUSED(argument);
#endif
    return QTextEdit::inputMethodQuery(query);
}
} // namespace kobalt::ui

// Older versions of CMake leave the generated file out of the objects that
// kobalt_ui gives to the Kobo library, so compile it here.
#include "moc_text_box.cpp"
