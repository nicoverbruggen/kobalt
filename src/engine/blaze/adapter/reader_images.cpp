#include "engine_document.h"
#include "reader_source.h"
#include "render/page_content.h"
#include "column_view.h"
#include "publication/image_policy.h"
#include <lvdrawbuf.h>
#include <lvimg.h>
#include <QCryptographicHash>

namespace kobalt {
QSet<QString> EngineDocument::imagesOnPages(const QVector<int> &pages)
{
    QSet<QString> names;
    if (!engine_ || !engine_->getDocument())
        return names;

    class Images : public ldomNodeCallback
    {
    public:
        explicit Images(QSet<QString> &names) : names(names) { }

        bool onElement(ldomXPointerEx *pointer) override
        {
            auto *node = pointer->getNode();
            if (node && (node->isNodeName("img") || node->isNodeName("image"))) {
                const auto name = node->getObjectImageRefName();
                if (!name.empty())
                    names.insert(QString::fromUtf8(UnicodeToUtf8(name).c_str()));
            }
            return true;
        }

        void onText(ldomXRange *) override { }

    private:
        QSet<QString> &names;
    } collect(names);

    auto *doc = engine_->getDocument();
    const auto *list = engine_->getPageList();
    QVector<int> columns;
    for (const int screen : pages) {
        const int first = engine_->firstColumn(screen);
        for (int column = 0; first >= 0 && column < engine_->columnCount(screen); ++column)
            columns.append(first + column);
    }
    for (const int column : columns) {
        if (!list || column < 0 || column >= list->length())
            continue;
        const auto &info = *list->get(column);
        ldomXPointerEx start(
                doc->createXPointer(lvPoint(0, info.start), PT_DIR_SCAN_FORWARD_LOGICAL_FIRST));
        ldomXPointerEx end(
                doc->createXPointer(lvPoint(engine_->columnWidth(), info.start + info.height - 1),
                                    PT_DIR_SCAN_BACKWARD_LOGICAL_LAST));
        if (start.isNull() || end.isNull())
            continue;
        if (end.isText())
            end.setOffset(end.getNode()->getText().length());
        // An image that fills the page is where the range starts.
        if (!start.isText())
            collect.onElement(&start);
        ldomXRange range(start, end);
        range.forEach(&collect);
    }
    return names;
}

void EngineDocument::keepImagesAt(const QStringList &positions)
{
    if (!source_ || !source_->resources)
        return;
    const auto pages = positions.isEmpty() ? QVector<int>() : pagesOf(positions);
    auto names = imagesOnPages(pages);
    // A bookmark outside the loaded chapters has no page here. Its images
    // stay preferred from an earlier answer.
    if (pages.size() != positions.size() || pages.contains(-1))
        names += source_->resources->preferredDecodedImages();
    source_->resources->setPreferredDecodedImages(std::move(names));
}

QImage EngineDocument::imageAt(QPoint point, const QString &resource)
{
    if (!engine_ || (resource.isEmpty() && !QRect(QPoint(), size_).contains(point)))
        return {};
    LVImageSourceRef source;
    if (!resource.isEmpty()) {
        // A preview is an explicit pixel request, including for artwork only used in the TOC.
        if (source_ && source_->resources && !source_->resources->loadImage(resource))
            return {};
        source = engine_->getDocument()->getObjectImageSource(
                Utf8ToUnicode(lString8(resource.toUtf8().constData())));
    } else {
        const auto pointer = engine_->getNodeByPoint(lvPoint(point.x(), point.y()), true);
        auto *node = pointer.isNull() ? nullptr : pointer.getNode();
        source = node ? node->getObjectImageSource() : LVImageSourceRef();
        // CREngine's synthetic cover has no DOM node.
        const int current = engine_->getCurPage(true);
        const auto *pages = engine_->getPageList();
        if (source.isNull() && current >= 0 && current < pages->length()
            && (pages->get(current)->flags & RN_PAGE_TYPE_COVER))
            source = engine_->getCoverPageImage();
    }
    if (source.isNull() || source->GetWidth() <= 0 || source->GetHeight() <= 0
        || quint64(source->GetWidth()) * source->GetHeight() > imagePixelLimit)
        return {};
    QImage image(source->GetWidth(), source->GetHeight(), QImage::Format_RGB32);
    if (image.isNull())
        return {};
    LVColorDrawBuf buffer(image.width(), image.height(), image.bits(), 32);
    // Blaze stores transparency in the high byte. Qt's white (0xffffffff)
    // would leave translucent pixels unblended when we restore opacity below.
    buffer.Clear(0x00ffffff);
    buffer.setSmoothScalingImages(true);
    const auto draw = [&] { buffer.Draw(source, 0, 0, image.width(), image.height(), false); };
    if (source_ && source_->resources) {
        if (!source_->resources->drawPreview(draw))
            return {};
    } else {
        draw();
    }
    // Content identity survives reflow, repeated references and DOM boxing.
    QCryptographicHash identity(QCryptographicHash::Sha256);
    identity.addData(QByteArray("image-v1:") + QByteArray::number(image.width()) + ':'
                     + QByteArray::number(image.height()) + ':');
    for (int y = 0; y < image.height(); ++y) {
        auto *pixels = reinterpret_cast<quint32 *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            pixels[x] |= 0xff000000U;
        identity.addData(
                QByteArray::fromRawData(reinterpret_cast<const char *>(pixels), image.width() * 4));
    }
    setImageContentId(image, QString::fromLatin1(identity.result().toHex()));
    return image;
}
} // namespace kobalt
