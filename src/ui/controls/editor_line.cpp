#include "editor_line.h"
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QPointer>
#include <QPainter>
#include <QRegion>
#include <QStyle>
#include <QWidget>
#include <QtMath>
#include <algorithm>

namespace kobalt::ui {
void Composition::read(const QInputMethodEvent *event)
{
    text = event->preeditString();
    cursor = text.size();
    hidesCursor = false;
    for (const auto &attribute : event->attributes())
        if (attribute.type == QInputMethodEvent::Cursor) {
            cursor = qBound(0, attribute.start, int(text.size()));
            hidesCursor = !attribute.length && !text.isEmpty();
        }
}

void Composition::finish(QWidget *editor)
{
    if (text.isEmpty())
        return;
    const QPointer<QWidget> guard(editor);
    if (editor->hasFocus())
        QGuiApplication::inputMethod()->commit();
    if (!guard || text.isEmpty())
        return;

    // Some keyboards leave the preedit visible. Pass it through the editor so
    // Qt applies the cursor, length limit and masking just as for a native commit.
    QInputMethodEvent commit;
    commit.setCommitString(text);
    QCoreApplication::sendEvent(editor, &commit);
}

bool dragSelectsText(const QWidget *editor)
{
#ifdef Q_OS_ANDROID
    return editor->inputMethodHints().testFlag(Qt::ImhNoPredictiveText);
#else
    Q_UNUSED(editor);
    return true;
#endif
}

int editorCursorWidth(const QWidget *editor)
{
    return qMax(1, editor->style()->pixelMetric(QStyle::PM_TextCursorWidth, nullptr, editor));
}

QVector<QPair<int, int>> EditorLine::underline() const
{
    if (underlineLength <= 0)
        return {};
    return { { underlineStart, underlineLength } };
}

void EditorLine::set(const QString &value, const QFont &face, int start, int length,
                     Qt::LayoutDirection side)
{
    if (side == Qt::LayoutDirectionAuto)
        side = value.isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight;
    // The key also covers faces that were added or replaced since.
    const auto key = privateLayoutKey(face);
    if (value == text && key == layoutKey && face == font && start == underlineStart
        && length == underlineLength && side == direction)
        return;
    text = value;
    layoutKey = key;
    font = face;
    underlineStart = start;
    underlineLength = length;
    direction = side;
    cells = text.isEmpty() ? QVector<PrivateTextCell>()
                           : privateTextCells(text, font, underline(), direction);
    extent = 0;
    for (const auto &cell : cells)
        extent = qMax(extent, cell.right);
}

qreal EditorLine::cursorAt(int offset) const
{
    const auto cell = std::upper_bound(
            cells.begin(), cells.end(), offset,
            [](int value, const PrivateTextCell &entry) { return value < entry.end; });
    // The next letter of the line's own direction goes at its far edge.
    if (cell == cells.end())
        return rightToLeft() ? 0 : extent;
    return cell->rightToLeft ? cell->right : cell->left;
}

int EditorLine::offsetAt(qreal x) const
{
    // Beyond either edge of the line is its start or its end, also when the
    // letter at that edge runs the other way.
    if (x <= 0 || x >= extent)
        return (x <= 0) == rightToLeft() ? int(text.size()) : 0;
    const PrivateTextCell *closest = nullptr;
    qreal distance = 0;
    for (const auto &cell : cells) {
        const qreal away = x < cell.left ? cell.left - x : x > cell.right ? x - cell.right : 0;
        if (!closest || away < distance) {
            closest = &cell;
            distance = away;
        }
    }
    if (!closest)
        return 0;
    const bool rightHalf = x >= (closest->left + closest->right) / 2;
    return rightHalf == closest->rightToLeft ? closest->start : closest->end;
}

void EditorLine::paint(QPainter &painter, const QRect &clip, const QPoint &topLeft,
                       const Colors &colors, int selectionStart, int selectionEnd) const
{
    const int x = topLeft.x();
    const auto rendered = renderPrivateTextPart(text, font, clip.left() - x, clip.right() + 1 - x,
                                                underline(), direction);
    const QPoint place = QPoint(x, topLeft.y() + interfaceLineAscent(font)) + rendered.origin;
    const int height = interfaceLineHeight(font);
    QRegion selected;
    for (const auto &cell : cells)
        if (cell.start < selectionEnd && cell.end > selectionStart) {
            const int left = x + qFloor(cell.left);
            const QRect box(left, topLeft.y(), x + qCeil(cell.right) - left, height);
            // A field can hold far more text than it shows.
            if (box.intersects(clip))
                selected += box & clip;
        }
    painter.save();
    painter.setClipRect(clip, Qt::IntersectClip);
    if (!rendered.image.isNull())
        painter.drawImage(place, tintedPrivateText(rendered.image, colors.ink));
    if (!selected.isEmpty()) {
        painter.setClipRegion(selected, Qt::IntersectClip);
        painter.fillRect(clip, colors.selection);
        if (!rendered.image.isNull())
            painter.drawImage(place, tintedPrivateText(rendered.image, colors.selectedInk));
    }
    painter.restore();
}
} // namespace kobalt::ui
