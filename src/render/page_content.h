#pragma once

#include <QImage>
#include <QRect>
#include <QVector>

namespace kobalt {
// Missing or malformed regions are unknown. Known regions can be empty:
// the renderer inspected the page and found none of this kind.
// Coordinates returned by pageContent are clipped to the image bounds.
struct PageRegions
{
    bool known = false;
    QVector<QRect> rectangles;
};

struct ImagePlaceholder
{
    QRect bounds;
    // Index in the publication's resource list. No filenames in the page metadata.
    int failedResource = -1;

    bool operator==(const ImagePlaceholder &other) const
    {
        return bounds == other.bounds && failedResource == other.failedResource;
    }
};

struct PageContent
{
    PageRegions images, colours;
    bool textOnly = false, imageOnly = false, formattingWarning = false, sampleText = false;
    QVector<ImagePlaceholder> placeholders;
    bool placeholderAt(QPoint point) const;
};

PageContent pageContent(const QImage &image);
void setPageContent(QImage &image, const PageContent &content);
QVector<ImagePlaceholder> pagePlaceholders(const QImage &image);
// Cheap predicates for animation and display policy, without parsing regions.
bool pageTextOnly(const QImage &image);
bool pageFormattingWarning(const QImage &image);
bool pageNeedsTextSample(const QImage &image);
bool pageHasColour(const QImage &image);

// Stable identity of an extracted illustration, independent of page layout.
QString imageContentId(const QImage &image);
void setImageContentId(QImage &image, const QString &identity);
} // namespace kobalt
