#pragma once
#include "highlight_store.h"
#include <QByteArray>

namespace kobalt {
enum class AnnotationExportFormat { Markdown, Html };
QString annotationExportFileName(const QString &identity, const QString &title,
                                 AnnotationExportFormat format);
// One UTF-8 Markdown or searchable HTML file in a compressed ZIP. Supply rows in book order.
// Markdown can reorder them by creation time, keeping book order for ties.
// Empty on invalid or incomplete payloads. Build before asking for a destination.
QByteArray annotationExportArchive(const QString &title, const QString &author,
                                   const QVector<Highlight> &rows, AnnotationExportFormat format,
                                   const QDateTime &exportedAt = QDateTime::currentDateTimeUtc(),
                                   const QByteArray &font = {}, const QString &markdownOrder = {});
} // namespace kobalt
