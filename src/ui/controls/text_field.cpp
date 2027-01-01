#include "text_field.h"
#include "ui/input/input.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QGraphicsProxyWidget>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QStyle>
#include <QtMath>

namespace kobalt::ui {
namespace {
// The space that QLineEdit keeps beside its text.
constexpr int sideMargin = 2;
constexpr ushort passwordBullet = 0x2022;
} // namespace

TextField::TextField(QWidget *parent) : QLineEdit(parent)
{
    // Qt would insert dropped text at a place it finds with its own fonts.
    setAcceptDrops(false);
    const auto changed = [this] {
        // Any change that the input method did not make ends its composition.
        if (!composing)
            composition = {};
    };
    connect(this, &QLineEdit::textChanged, this, changed);
    connect(this, &QLineEdit::cursorPositionChanged, this, changed);
    // The selection can also change while the cursor stays in place.
    connect(this, &QLineEdit::selectionChanged, this, [this] { update(); });
}

QString TextField::shownText() const
{
    auto text = displayText();
    auto pending = composition.text;
    if (echoMode() == Password) {
        // A style can leave the last typed character visible for a while.
        text.fill(QChar(passwordBullet));
        pending.fill(QChar(passwordBullet));
    } else if (echoMode() == NoEcho) {
        return {};
    }
    return text.insert(qMin(cursorPosition(), int(text.size())), pending);
}

int TextField::shownCursor() const
{
    return cursorPosition() + (composition.text.isEmpty() ? 0 : composition.cursor);
}

QRect TextField::lineBox() const
{
    const auto margins = textMargins();
    const auto area = contentsRect().adjusted(margins.left() + sideMargin, margins.top(),
                                              -margins.right() - sideMargin, -margins.bottom());
    const int height = interfaceLineHeight(font());
    const int top = alignment().testFlag(Qt::AlignTop) ? area.top()
            : alignment().testFlag(Qt::AlignBottom)    ? area.bottom() + 1 - height
                                                    : area.top() + (area.height() - height + 1) / 2;
    return QRect(area.left(), top, qMax(1, area.width()), height);
}

void TextField::arrange() const
{
    const auto box = lineBox();
    line.set(shownText(), font(), cursorPosition(), composition.text.size());
    // The cursor needs room after the last letter.
    const int used = qCeil(line.width()) + editorCursorWidth(this);
    const auto place = QStyle::visualAlignment(
            line.rightToLeft() ? Qt::RightToLeft : Qt::LeftToRight, alignment());
    lineLeft = box.left();
    if (used <= box.width()) {
        scroll = 0;
        if (place.testFlag(Qt::AlignRight))
            lineLeft += box.width() - used;
        else if (place.testFlag(Qt::AlignHCenter))
            lineLeft += (box.width() - used) / 2;
        return;
    }
    // Scroll only when the cursor would leave the box, or when deleting left
    // unused room after the text.
    const int cursor = qRound(line.cursorAt(shownCursor()));
    if (cursor - scroll + editorCursorWidth(this) > box.width())
        scroll = cursor + editorCursorWidth(this) - box.width();
    else if (cursor < scroll)
        scroll = cursor;
    scroll = qBound(0, scroll, used - box.width());
}

QRect TextField::cursorRectAt(int offset) const
{
    arrange();
    const auto box = lineBox();
    return QRect(lineLeft - scroll + qRound(line.cursorAt(offset)), box.top(),
                 editorCursorWidth(this), box.height());
}

int TextField::offsetAt(const QPoint &position) const
{
    arrange();
    return line.offsetAt(position.x() - lineLeft + scroll);
}

void TextField::paintEvent(QPaintEvent *event)
{
    if (!needsPrivateText(QStringLiteral(" "), font())) {
        // Before the bundled fonts are ready only Qt can draw.
        QLineEdit::paintEvent(event);
        return;
    }
    arrange();
    QPainter painter(this);
    const auto box = lineBox();
    // Letters of a taller script can pass the line, but not the field.
    const auto border = contentsRect();
    const QRect clip(box.left() - sideMargin, border.top(), box.width() + 2 * sideMargin,
                     border.height());
    // The cursor of a centered field would stand on the placeholder, so as in
    // QLineEdit the focus hides it.
    const bool underCursor = focused && alignment().testFlag(Qt::AlignHCenter);
    if (shownText().isEmpty() && !placeholderText().isEmpty() && !underCursor) {
        const auto hint = elideInterfaceText(placeholderText(), font(), box.width());
        const auto place = QStyle::visualAlignment(
                hint.isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight, alignment());
        EditorLine placeholder;
        placeholder.set(hint, font());
        const int spare = box.width() - qCeil(placeholder.width());
        const int left = box.left()
                + (place.testFlag(Qt::AlignRight)             ? spare
                           : place.testFlag(Qt::AlignHCenter) ? spare / 2
                                                              : 0);
        placeholder.paint(painter, clip, { left, box.top() },
                          { toneColor(this, Tone::Note), {}, {} });
    }
    const auto colors = palette();
    const bool selected = hasSelectedText();
    const int start = selected ? selectionStart() : 0;
    line.paint(painter, clip, { lineLeft - scroll, box.top() },
               { colors.color(QPalette::Text), colors.color(QPalette::Highlight),
                 colors.color(QPalette::HighlightedText) },
               start, start + int(selectedText().size()));
    const bool cursorShows = focused && !isReadOnly() && !composition.hidesCursor
            && (!selected || style()->styleHint(QStyle::SH_BlinkCursorWhenTextSelected));
    // The cursor does not blink: on e-ink every blink refreshes the screen.
    if (cursorShows)
        painter.fillRect(cursorRectAt(shownCursor()), colors.color(QPalette::Text));
}

int TextField::anchor() const
{
    if (!hasSelectedText())
        return cursorPosition();
    const int start = selectionStart(), end = start + int(selectedText().size());
    return cursorPosition() == start ? end : start;
}

void TextField::placeCursor(int offset, bool select)
{
    if (select)
        setSelection(anchor(), offset - anchor());
    else
        setCursorPosition(offset);
}

bool TextField::insideComposition(const QPoint &position) const
{
    if (composition.text.isEmpty())
        return false;
    const int offset = offsetAt(position);
    return offset >= cursorPosition() && offset <= cursorPosition() + composition.text.size();
}

void TextField::finishComposition()
{
    composition.finish(this);
}

void TextField::discardComposition()
{
    if (composition.text.isEmpty())
        return;
    const QPointer<TextField> guard(this);
    if (hasFocus())
        QGuiApplication::inputMethod()->reset();
    if (!guard || composition.text.isEmpty())
        return;

    // A keyboard can leave the preedit in the editor even after a reset.
    QInputMethodEvent cancel;
    inputMethodEvent(&cancel);
}

void TextField::mousePressEvent(QMouseEvent *event)
{
    const auto position = mousePosition(event).toPoint();
    dragging = false;
    if (event->button() == Qt::RightButton || insideComposition(position))
        return;
    const bool triple = doubleClick.isValid()
            && doubleClick.elapsed() < QApplication::doubleClickInterval()
            && (position - doubleClickPosition).manhattanLength()
                    < QApplication::startDragDistance();
    doubleClick.invalidate();
    if (triple) {
        selectAll();
        return;
    }
    const QPointer<TextField> guard(this);
    finishComposition();
    if (!guard)
        return;
    dragging = true;
    placeCursor(offsetAt(position), event->modifiers().testFlag(Qt::ShiftModifier));
}

void TextField::mouseMoveEvent(QMouseEvent *event)
{
    const auto position = mousePosition(event).toPoint();
    if (!dragging || !event->buttons().testFlag(Qt::LeftButton) || insideComposition(position))
        return;
    const int offset = offsetAt(position);
    if (offset != cursorPosition())
        placeCursor(offset, dragSelectsText(this));
}

void TextField::mouseReleaseEvent(QMouseEvent *event)
{
    const auto position = mousePosition(event).toPoint();
    if (insideComposition(position)) {
        QGuiApplication::inputMethod()->invokeAction(QInputMethod::Click,
                                                     offsetAt(position) - cursorPosition());
        return;
    }
    // Qt asks for the host's keyboard here. It does not move the cursor.
    QLineEdit::mouseReleaseEvent(event);
}

void TextField::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    dragging = false;
    const QPointer<TextField> guard(this);
    finishComposition();
    if (!guard)
        return;
    const auto position = mousePosition(event).toPoint();
    doubleClickPosition = position;
    doubleClick.start();
    // Step past the letter first, so that a tap on the first letter of a word
    // does not go back to the word before it.
    setCursorPosition(qMin(offsetAt(position) + 1, int(text().size())));
    cursorWordBackward(false);
    const int start = cursorPosition();
    cursorWordForward(true);
    int end = cursorPosition();
    while (end > start && text()[end - 1].isSpace())
        --end;
    setSelection(start, end - start);
}

void TextField::keyReleaseEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        // Android can queue a keyboard show on release after submission
        // has already hidden it.
        QWidget::keyReleaseEvent(event);
        return;
    }
    QLineEdit::keyReleaseEvent(event);
}

void TextField::inputMethodEvent(QInputMethodEvent *event)
{
    const auto previous = composition.text;
    if (!isReadOnly())
        composition.read(event);
    const QPointer<TextField> guard(this);
    composing = true;
    QLineEdit::inputMethodEvent(event);
    if (!guard)
        return;
    composing = false;
    if (composition.text != previous)
        emit compositionChanged();
}

void TextField::focusInEvent(QFocusEvent *event)
{
    focused = true;
    QLineEdit::focusInEvent(event);
}

void TextField::focusOutEvent(QFocusEvent *event)
{
    focused = false;
    // Qt repaints only the place where it would have drawn the cursor.
    update();
    QLineEdit::focusOutEvent(event);
}

QVariant TextField::inputMethodQuery(Qt::InputMethodQuery query) const
{
    return inputMethodQuery(query, QVariant());
}

QVariant TextField::inputMethodQuery(Qt::InputMethodQuery query, const QVariant &argument) const
{
    if (query == Qt::ImCursorRectangle)
        return cursorRectAt(shownCursor());
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (query == Qt::ImAnchorRectangle)
        return cursorRectAt(anchor());
    // The input method can ask about the text around a point on the screen.
    // Qt answers such a question itself once the point is a cursor position.
    const auto point = argument.toPointF();
    if (!point.isNull()) {
        const int offset = qMin(offsetAt(point.toPoint()), int(text().size()));
        if (query == Qt::ImCursorPosition || query == Qt::ImAbsolutePosition)
            return offset;
        if (query == Qt::ImTextBeforeCursor)
            return text().left(offset);
        if (query == Qt::ImTextAfterCursor)
            return text().mid(offset);
    }
#else
    Q_UNUSED(argument);
#endif
    return QLineEdit::inputMethodQuery(query);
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

// Older versions of CMake leave the generated file out of the objects that
// kobalt_ui gives to the Kobo library, so compile it here.
#include "moc_text_field.cpp"
