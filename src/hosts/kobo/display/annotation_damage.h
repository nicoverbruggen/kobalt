#pragma once
#include <QPointer>
#include <QRegion>
#include <QTextEdit>
#include <QVariant>
#include <QWidget>

namespace kobalt {
class AnnotationRepair
{
public:
    QRegion damage(const QWidget *window, const QRegion &painted, bool turning)
    {
        const auto highlights = window->property("reader_annotation_regions").value<QRegion>();
        const auto required = window->property("reader_annotation_repairs").value<QRegion>()
                | window->property("reader_palette_repairs").value<QRegion>()
                | window->property("reader_palette_regions").value<QRegion>();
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
        for (auto *editor : window->findChildren<QTextEdit *>(QStringLiteral("noteText"))) {
            const auto *viewport = editor->viewport();
            if (!viewport->isVisible())
                continue;
            covered += QRect(viewport->mapTo(window, QPoint()), viewport->size());
            if (editor->property("reader_native_keyboard_editor").toBool()) {
                editing = editor;
                covered += window->property("reader_keyboard_bounds").toRect();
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

// Active color remains eligible for later damage. Outgoing color is repaired once.
inline void consumeAnnotationRepairs(QWidget *window, const QRegion &submitted)
{
    for (const auto *key : { "reader_annotation_repairs", "reader_palette_repairs" }) {
        window->setProperty(
                key, QVariant::fromValue(window->property(key).value<QRegion>() - submitted));
    }
}
} // namespace kobalt
