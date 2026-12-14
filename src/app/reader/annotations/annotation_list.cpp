#include "annotation_controller.h"
#include "bookmark_list.h"
#include "reading/highlight_session.h"
#include "storage/annotation_export.h"
#include <QFile>

namespace kobalt::reader {
namespace {
QByteArray exportFont(const EngineFontInputs &fonts)
{
    for (const auto &path : fonts.sources.bundled) {
        if (!path.endsWith("/Libron-Regular.ttf"))
            continue;
        QFile font(path);
        if (!font.open(QIODevice::ReadOnly))
            return {};
        return font.readAll();
    }
    return {};
}
} // namespace

QVector<BookmarkRow> AnnotationController::rows(bool publisherPages) const
{
    QVector<BookmarkRow> rows;
    const auto &items = highlights.highlights();
    const auto locations = highlights.locations();
    const auto state = session.state();
    const bool pagePending =
            state.contains("book_fraction") && state.value("rough_pages").toInt() <= 0;
    rows.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const auto &item = items[i];
        BookmarkRow row{
            item.id, {}, {}, item.created, locations.bookPages.value(i * 2, -1), false
        };
        if (publisherPages) {
            row.printedPage = locations.printedPages.value(i * 2);
            row.printedEnd = locations.printedPages.value(i * 2 + 1);
        }
        row.endPage = locations.bookPages.value(i * 2 + 1, -1);
        row.pagePending = pagePending;
        row.style = item.style;
        row.color = item.color;
        row.sourceOrder = locations.order.value(i * 2, -1);
        row.hasNote = hasHighlightNote(item);
        rows.append(row);
    }
    return rows;
}

void AnnotationController::showList(BookmarkList &list, bool publisherPages)
{
    const bool ready = highlights.resolved() || highlights.sync();
    list.showAnnotations(ready ? rows(publisherPages) : QVector<BookmarkRow>(), !ready);
}

bool AnnotationController::loadRows(const QStringList &ids, QVector<BookmarkRow> *rows)
{
    QVector<HighlightExcerpt> excerpts;
    if (!highlights.excerpts(ids, &excerpts))
        return false;
    rows->clear();
    rows->reserve(excerpts.size());
    const auto locations = this->rows(false);
    for (const auto &excerpt : excerpts) {
        auto chapter = excerpt.chapter;
        if (chapter.isEmpty()) {
            for (const auto &row : locations) {
                if (row.position != excerpt.id)
                    continue;
                for (const auto &link : session.chapters())
                    if (link.page >= 0 && row.page >= link.page)
                        chapter = link.title;
                break;
            }
        }
        rows->append({ excerpt.id, chapter, excerpt.text, {}, -1, false });
        rows->last().note = excerpt.note;
    }
    return true;
}

bool AnnotationController::canExport() const
{
    return highlights.writable() && highlights.resolved() && !highlights.highlights().isEmpty();
}

QByteArray AnnotationController::exportArchive(AnnotationExportFormat format, const QString &order)
{
    QVector<Highlight> items;
    if (!highlights.exportDetails(&items))
        return {};
    return annotationExportArchive(
            session.title(), session.author(), items, format, QDateTime::currentDateTimeUtc(),
            format == AnnotationExportFormat::Html ? exportFont(session.fontInputs())
                                                   : QByteArray(),
            order);
}
} // namespace kobalt::reader
