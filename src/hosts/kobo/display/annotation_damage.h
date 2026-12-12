#pragma once
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_refresh.h"
#include <QPointer>
#include <QRegion>
#include <QTextEdit>
#include <QWidget>

namespace kobalt {
class AnnotationRepair
{
public:
    QRegion damage(const QWidget *window, const QRegion &painted, bool turning)
    {
        const auto refresh = platform::annotationRefresh(window);
        const auto &highlights = refresh.annotationRegions;
        const auto required =
                refresh.annotationRepairs | refresh.paletteRepairs | refresh.paletteRegions;
        const auto candidates = highlights | required;
        if (turning || candidates.isEmpty()) {
            *this = {};
            return painted & candidates;
        }
        if (!noteEditor && (painted & candidates).isEmpty())
            return {};

        // The note viewport and its keyboard hide the page. Leave pending
        // repairs there until those parts of the page are exposed again.
        QRegion covered;
        QTextEdit *editing = nullptr;
        auto *editor = platform::noteEditor(window);
        if (editor && editor->viewport()->isVisible()) {
            const auto *viewport = editor->viewport();
            covered += QRect(viewport->mapTo(window, QPoint()), viewport->size());
            if (platform::nativeKeyboardEditor(editor)) {
                editing = editor;
                covered += platform::keyboardBounds(window);
            }
        }

        // A key can repaint the whole window. Once the dimmed page has been
        // repaired, keep its highlight colours until they change or the note
        // moves. Changes to the highlights still arrive as pending repairs.
        if (!editing || editing != noteEditor || covered != noteCoverage)
            restoredHighlights = {};
        noteEditor = editing;
        noteCoverage = covered;
        const QRegion repairs =
                (painted & (required | (highlights - restoredHighlights))) - covered;
        if (editing)
            restoredHighlights += repairs & highlights;
        return repairs;
    }

private:
    QPointer<QTextEdit> noteEditor;
    QRegion noteCoverage;
    QRegion restoredHighlights;
};
} // namespace kobalt
