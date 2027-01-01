#include "support/main_thread.h"
#include "engine/engine_worker.h"
#include "stop_point.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "support/diagnostics.h"
#include "engine_document.h"
#include "reader_source.h"
#include "reader_locations.h"
#include "kobo_styles.h"
#include "reader_render_callback.h"
#include "reader_alignment.h"
#include "reader_font_scale.h"
#include "reader_beautifier.h"
#include "reader_page_layout.h"
#include "document_cache.h"
#include "engine/engine_activity.h"
#include "publication/publication.h"
#include "publication/whole_book_memory.h"
#include "publication/zip_resource.h"
#include <QBuffer>
#include <QCryptographicHash>
#include "render/image_damage.h"
#include <atomic>
#include <lvdocview.h>
#include <lvrend.h>
#include "../crengine/qimagescale/qimagescale_p.h"
#include <QElapsedTimer>
#include <QDir>
#include <QWaitCondition>
#include <QThread>
#include <QMutex>
#include <QFileInfo>
#include <textlang.h>
#include <QFile>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QXmlStreamReader>
#include <QUrl>
#include <QXmlStreamWriter>
#include <QtEndian>
#include <climits>
#if __has_include(<koblaze.h>)
#  include <koblaze.h>
#endif

namespace kobalt {
bool OpeningCallback::CanReuseCachedPages(CRPropRef props)
{
    return props->getStringDef("kobalt.rendering.policy", "")
            == Utf8ToUnicode(lString8(KOBALT_RENDERING_POLICY));
}

namespace {
QString qstring(const lString32 &s)
{
    return QString::fromUtf8(UnicodeToUtf8(s).c_str());
}

lString32 cre(const QString &s)
{
    return Utf8ToUnicode(s.toUtf8().constData());
}

constexpr int maxBook = 64 * 1024 * 1024;

// Count only until the shaping threshold. Images and ZIP compression say
// nothing about how much text the formatter will measure.
int shapingText(ldomNode *root, int limit)
{
    QVector<ldomNode *> pending{ root };
    int count = 0;
    while (!pending.isEmpty() && count < limit) {
        stopPoint();
        auto *node = pending.takeLast();
        if (node->isText()) {
            count += qMin(limit - count, node->getText().length());
        } else {
            const auto style = node->getStyle();
            if (!style.isNull() && style->display == css_d_none)
                continue;
            for (int i = node->getChildCount() - 1; i >= 0; --i)
                pending.append(node->getChildNode(i));
        }
    }
    return count;
}

#ifdef KOBLAZE_DOCUMENT_FONT_DATA
quint64 documentFontSource = 0;

void useDocumentFontSource(quint64 source)
{
    if (source != documentFontSource) {
        koblazeForgetDocumentFontData();
        documentFontSource = source;
    }
}
#endif

class ResourceStream : public LVNamedStream
{
public:
    ResourceStream(std::shared_ptr<ResourceCache> resources, QString name, qint64 length,
                   QSize dimensions = {})
        : resources(std::move(resources)),
          name(std::move(name)),
          length(length),
          dimensions(dimensions)
    {
        SetName(cre(this->name).c_str());
    }

    lvopen_mode_t GetMode() override { return LVOM_READ; }

    LVImageSource *CreateImageSource(ldomDocument *doc, ldomNode *node) override;

    lvsize_t GetSize() override
    {
        resolveLength();
        return lvsize_t(qMax(qint64(0), length));
    }

    lverror_t GetSize(lvsize_t *size) override
    {
        if (!resolveLength())
            return LVERR_FAIL;
        *size = lvsize_t(length);
        return LVERR_OK;
    }

    lverror_t Seek(lvoffset_t offset, lvseek_origin_t origin, lvpos_t *result) override
    {
        if (!resolveLength())
            return LVERR_FAIL;
        const qint64 base = origin == LVSEEK_SET ? 0 : origin == LVSEEK_CUR ? position : length;
        const qint64 next = base + offset;
        if ((origin != LVSEEK_SET && origin != LVSEEK_CUR && origin != LVSEEK_END) || next < 0
            || next > length)
            return LVERR_FAIL;
        position = next;
        if (result)
            *result = lvpos_t(next);
        return LVERR_OK;
    }

    lverror_t Read(void *buffer, lvsize_t count, lvsize_t *read) override
    {
        if (read)
            *read = 0;
        if (!resolveLength())
            return LVERR_FAIL;
        const auto result =
                resources->read(name, position, buffer, qMin(qint64(count), length - position));
        if (result < 0)
            return LVERR_FAIL;
        position += result;
        if (read)
            *read = lvsize_t(result);
        return LVERR_OK;
    }

    lverror_t SetSize(lvsize_t) override { return LVERR_FAIL; }

    lverror_t Write(const void *, lvsize_t, lvsize_t *written) override
    {
        if (written)
            *written = 0;
        return LVERR_FAIL;
    }

    bool Eof() override { return !resolveLength() || position == length; }

private:
    std::shared_ptr<ResourceCache> resources;
    QString name;
    qint64 length, position = 0;
    QSize dimensions;

    bool resolveLength()
    {
        if (length < 0)
            length = resources->size(name);
        return length >= 0;
    }
};

// Decodes an image into the rows that the smooth draw path would scale it
// to. The branches match LVImageScaledDrawCallback::OnEndDecode(): the row
// scaler for a taller source, the rows as they are at the drawn size, and
// qSmoothScaleImage() otherwise. A later draw that gets these rows at the
// drawn size takes the path for an image that needs no scaling, so it draws
// the same pixels.
class ScaledCapture : public LVImageDecoderCallback
{
public:
    ScaledCapture(int width, int height) : width(width), height(height) { }

    void OnStartDecode(LVImageSource *image) override
    {
        sourceWidth = image->GetWidth();
        sourceHeight = image->GetHeight();
    }

    void OnStartRasterDecode(LVImageSource *, int w, int h) override
    {
        sourceWidth = w;
        sourceHeight = h;
        if (h > height && height > 1 && w >= width)
            rowScaler.reset(new CRe::SmoothRowScaler(w, h, width, height));
    }

    bool OnLineDecoded(LVImageSource *, int y, lUInt32 *__restrict data) override
    {
        if (rowScaler) {
            rowScaler->addRow(y, data);
            return true;
        }
        if (sourceWidth <= 0 || sourceHeight <= 0 || y < 0 || y >= sourceHeight)
            return false;
        if (rows.empty())
            rows.resize(size_t(sourceWidth) * sourceHeight);
        memcpy(rows.data() + size_t(y) * sourceWidth, data, size_t(sourceWidth) * 4);
        return true;
    }

    void OnEndDecode(LVImageSource *, bool errors) override { failedDecode = errors; }

    bool GetTargetSize(int &w, int &h) const override
    {
        w = width;
        h = height;
        return true;
    }

    bool GetRasterTargetSize(int &w, int &h) const override { return GetTargetSize(w, h); }

    bool failed() const { return failedDecode; }

    // The rows at the drawn size, or nothing when the decode failed.
    ResourceCache::DecodedPixels take()
    {
        if (failedDecode)
            return {};
        const size_t count = size_t(width) * height;
        if (rowScaler) {
            const auto *result = rowScaler->result();
            return result ? std::make_shared<const std::vector<quint32>>(result, result + count)
                          : ResourceCache::DecodedPixels();
        }
        if (rows.empty())
            return {};
        if (sourceWidth == width && sourceHeight == height)
            return std::make_shared<const std::vector<quint32>>(std::move(rows));
        std::unique_ptr<lUInt8, decltype(&free)> scaled(
                CRe::qSmoothScaleImage(reinterpret_cast<lUInt8 *>(rows.data()), sourceWidth,
                                       sourceHeight, false, width, height),
                &free);
        if (!scaled)
            return {};
        const auto *first = reinterpret_cast<const quint32 *>(scaled.get());
        return std::make_shared<const std::vector<quint32>>(first, first + count);
    }

private:
    int width, height;
    int sourceWidth = 0, sourceHeight = 0;
    bool failedDecode = true;
    std::unique_ptr<CRe::SmoothRowScaler> rowScaler;
    std::vector<quint32> rows;
};

// Decoded images may take a quarter of the memory that the device can spare
// above the reserve of a whole-book build, their own bytes counted as spare.
qint64 decodedMemoryLimit(const ResourceCache &resources)
{
    const auto memory = currentMemorySample();
    const auto reserve = wholeBookMemoryBudget(memory.totalKib, memory.availableKib);
    // A desktop without /proc/meminfo keeps a fixed amount.
    if (reserve.minAvailableKib < 0 || memory.availableKib < 0)
        return 24 * 1024 * 1024;
    const qint64 spareBytes = (memory.availableKib - reserve.minAvailableKib) * 1024;
    return qMax(qint64(0), (resources.decodedBytes() + spareBytes) / 4);
}

class DeferredImage : public LVImageSource
{
public:
    DeferredImage(std::shared_ptr<ResourceCache> resources, QString name, QSize size,
                  ldomDocument *doc, ldomNode *node)
        : resources(std::move(resources)), name(std::move(name)), size(size), doc(doc), node(node)
    {
    }

    ldomDocument *GetSourceDocument() override { return doc; }

    ldomNode *GetSourceNode() override { return node; }

    LVStream *GetSourceStream() override { return nullptr; }

    void Compact() override { }

    int GetWidth() const override { return size.width(); }

    int GetHeight() const override { return size.height(); }

    bool Decode(LVImageDecoderCallback *callback) override
    {
        // Layout asks for dimensions with no callback. Only a paint requests
        // the pixels, so images on unread pages remain deferred.
        if (!callback)
            return true;
        // A draw that scales smoothly to a known size can use the pixels of
        // an earlier draw at that size, also before the bytes load again.
        int width = 0, height = 0;
        const bool cacheable = resources->keepsDecodedImages() && !resources->keptPixelsPaused()
                && callback->GetRasterTargetSize(width, height) && width > 0 && height > 0;
        if (cacheable) {
            if (auto pixels = resources->decodedImage(name, QSize(width, height)))
                return replay(*pixels, width, height, callback);
        }
        if (resources->imageReady(name)) {
            const auto raster = resources->nativeRaster(name);
            LVImageSourceRef image;
            if (raster.isNull()) {
                const auto length = resources->size(name);
                if (length < 0) {
                    resources->imageDecodeFailed(name);
                    return false;
                }
                image = LVCreateStreamImageSource(
                        LVStreamRef(new ResourceStream(resources, name, length)), doc, node);
                if (image.isNull() || image->GetWidth() != size.width()
                    || image->GetHeight() != size.height()) {
                    resources->imageDecodeFailed(name);
                    return false;
                }
            }
            auto decode = [&](LVImageDecoderCallback *target) {
                if (raster.isNull())
                    return image->Decode(target);
                return drawRaster(raster, target);
            };
            if (cacheable) {
                ResourceCache::DecodedPixels pixels;
                bool failed = false;
                {
                    // The capture's buffers go before the replay makes its own.
                    ScaledCapture capture(width, height);
                    const bool decoded = decode(&capture);
                    pixels = decoded ? capture.take() : ResourceCache::DecodedPixels();
                    failed = !decoded || capture.failed();
                }
                if (pixels) {
                    resources->imageDecoded(name);
                    resources->setDecodedMemoryLimit(decodedMemoryLimit(*resources));
                    resources->keepDecodedImage(name, QSize(width, height), pixels,
                                                imageSpineItem(node));
                    return replay(*pixels, width, height, callback);
                }
                if (failed) {
                    resources->imageDecodeFailed(name);
                    return false;
                }
            }
            const bool decoded = decode(callback);
            if (!decoded)
                resources->imageDecodeFailed(name);
            else
                resources->imageDecoded(name);
            return decoded;
        }
        // Leave the paper untouched. The reader draws the loading indicator
        // in the clipped image bounds. Use reduced rows so the scaler never
        // allocates a source-sized bitmap for a placeholder.
        width = height = 0;
        if (!callback->GetRasterTargetSize(width, height) || width <= 0 || height <= 0
            || width > size.width() || height > size.height()) {
            width = size.width();
            height = size.height();
        }
        std::vector<lUInt32> row(width, 0xff000000);
        callback->OnStartRasterDecode(this, width, height);
        for (int y = 0; y < height; ++y)
            callback->OnLineDecoded(this, y, row.data());
        callback->OnEndDecode(this, false);
        return true;
    }

private:
    bool drawRaster(const QImage &pixels, LVImageDecoderCallback *callback)
    {
        if (pixels.size() != size)
            return false;
        callback->OnStartRasterDecode(this, pixels.width(), pixels.height());
        std::vector<lUInt32> row(pixels.width());
        for (int y = 0; y < pixels.height(); ++y) {
            // Blaze stores transparency where Qt stores opacity. Give the
            // callback a writable row without detaching the whole bitmap.
            const auto *source = reinterpret_cast<const QRgb *>(pixels.constScanLine(y));
            for (int x = 0; x < pixels.width(); ++x)
                row[x] = source[x] ^ 0xff000000u;
            if (!callback->OnLineDecoded(this, y, row.data())) {
                callback->OnEndDecode(this, true);
                return false;
            }
        }
        callback->OnEndDecode(this, false);
        return true;
    }

    // Hands the callback rows at the drawn size, as a decoder that scaled
    // while decoding would.
    bool replay(const std::vector<quint32> &pixels, int width, int height,
                LVImageDecoderCallback *callback)
    {
        callback->OnStartRasterDecode(this, width, height);
        std::vector<lUInt32> row(width);
        for (int y = 0; y < height; ++y) {
            // The callback may change the row it gets.
            memcpy(row.data(), pixels.data() + size_t(y) * width, size_t(width) * 4);
            if (!callback->OnLineDecoded(this, y, row.data())) {
                callback->OnEndDecode(this, true);
                return false;
            }
        }
        callback->OnEndDecode(this, false);
        return true;
    }

    std::shared_ptr<ResourceCache> resources;
    QString name;
    QSize size;
    ldomDocument *doc;
    ldomNode *node;
};

LVImageSource *ResourceStream::CreateImageSource(ldomDocument *doc, ldomNode *node)
{
    return dimensions.isValid() ? new DeferredImage(resources, name, dimensions, doc, node)
                                : nullptr;
}

class ResourceContainer : public LVNamedContainer
{
public:
    ResourceContainer(std::shared_ptr<ResourceCache> resources, const QMap<QString, qint64> &sizes)
        : resources(std::move(resources)), sizes(sizes)
    {
        if (this->resources->format() == ResourceCache::Format::Epub)
            SetName(U"publication.epub");
        for (const auto &name : this->resources->names()) {
            auto *item = new LVCommonContainerItemInfo;
            item->SetItemInfo(cre(name), lvsize_t(sizes.value(name)), 0);
            Add(item);
        }
    }

    LVContainer *GetParentContainer() override { return nullptr; }

    lverror_t GetSize(lvsize_t *size) override
    {
        *size = GetObjectCount();
        return LVERR_OK;
    }

    LVStreamRef OpenStream(const lChar32 *name, lvopen_mode_t mode) override
    {
#ifdef KOBLAZE_PAUSE_POINT
        // A read from the book can take long on a slow card. The build of
        // the whole book can give the engine to other work before it.
        koblazePausePoint();
#endif
        const auto key = qstring(lString32(name));
        if (mode != LVOM_READ || !resources->contains(key))
            return {};
        const auto dimensions = resources->deferredImageSize(key);
        if (dimensions.isValid())
            return LVStreamRef(new ResourceStream(resources, key, -1, dimensions));
        // Raw font sizes come from the publication. Asking the resource
        // cache loads the bytes even when the font manager can reuse them.
        // Other resources can be transformed by their provider, so their
        // stream size must still come from the returned bytes.
        const auto suffix = QFileInfo(key).suffix().toLower();
        const bool rawFont = suffix == "ttf" || suffix == "otf" || suffix == "woff2";
        const auto length =
                rawFont && sizes.contains(key) ? sizes.value(key) : resources->size(key);
        return length < 0 ? LVStreamRef() : LVStreamRef(new ResourceStream(resources, key, length));
    }

private:
    std::shared_ptr<ResourceCache> resources;
    QMap<QString, qint64> sizes;
};

class ContentContainer : public LVContainer
{
public:
    explicit ContentContainer(LVContainerRef source, QSet<QString> skippedFonts = {})
        : source(source), skippedFonts_(std::move(skippedFonts))
    {
    }

    bool IsContainer() override { return true; }

    const lChar32 *GetName() override { return source->GetName(); }

    LVContainer *GetParentContainer() override { return source->GetParentContainer(); }

    lverror_t GetSize(lvsize_t *size) override { return source->GetSize(size); }

    int GetObjectCount() const override { return source->GetObjectCount(); }

    const LVContainerItemInfo *GetObjectInfo(int index) override
    {
        return source->GetObjectInfo(index);
    }

    const LVContainerItemInfo *GetObjectInfo(lString32 name) override
    {
        return source->GetObjectInfo(name);
    }

    LVStreamRef OpenStream(const lChar32 *name, lvopen_mode_t mode) override
    {
#ifdef KOBLAZE_PAUSE_POINT
        // A read from the book can take long on a slow card. The build of
        // the whole book can give the engine to other work before it.
        koblazePausePoint();
#endif
        const auto path = qstring(lString32(name));
        if (!skippedFonts_.isEmpty()) {
            const auto normalized = QDir::cleanPath(path);
            if (skippedFonts_.contains(normalized.startsWith('/') ? normalized.mid(1) : normalized))
                return {};
        }
        auto stream = source->OpenStream(name, mode);
        const auto suffix = QFileInfo(path).suffix().toLower();
        // Bound the temporary chapter copy; leave large or non-text resources streamed.
        constexpr lvsize_t limit = 2 * 1024 * 1024;
        if (stream.isNull() || mode != LVOM_READ
            || !(suffix.isEmpty() || suffix == "html" || suffix == "xhtml" || suffix == "htm"
                 || suffix == "xml")
            || stream->GetSize() > limit) {
            return stream;
        }
        QByteArray bytes(int(stream->GetSize()), '\0');
        lvsize_t read = 0;
        if (stream->Read(bytes.data(), bytes.size(), &read) != LVERR_OK
            || read != lvsize_t(bytes.size())) {
            stream->SetPos(0);
            return stream;
        }
        auto cleaned = withoutKoboStyleHacks(bytes);
        if (cleaned == bytes) {
            stream->SetPos(0);
            return stream;
        }
        return LVCreateMemoryStream(cleaned.data(), cleaned.size(), true, LVOM_READ);
    }

protected:
    LVContainerRef source;

private:
    QSet<QString> skippedFonts_;
};

class SectionContainer : public ContentContainer
{
public:
    SectionContainer(LVContainerRef source, lString32 packagePath, QByteArray package)
        : ContentContainer(source), packagePath(packagePath), package(std::move(package))
    {
        packageInfo.SetItemInfo(packagePath, this->package.size(), 0);
    }

    const LVContainerItemInfo *GetObjectInfo(int index) override
    {
        const auto *item = source->GetObjectInfo(index);
        return item && lString32(item->GetName()) == packagePath ? &packageInfo : item;
    }

    const LVContainerItemInfo *GetObjectInfo(lString32 name) override
    {
        return name == packagePath ? &packageInfo : source->GetObjectInfo(name);
    }

    LVStreamRef OpenStream(const lChar32 *name, lvopen_mode_t mode) override
    {
#ifdef KOBLAZE_PAUSE_POINT
        // A read from the book can take long on a slow card. The build of
        // the whole book can give the engine to other work before it.
        koblazePausePoint();
#endif
        if (mode != LVOM_READ) {
            return {};
        }
        if (lString32(name) == packagePath) {
            return LVCreateMemoryStream(package.data(), package.size(), true, LVOM_READ);
        }
        return source->OpenStream(name, mode);
    }

private:
    lString32 packagePath;
    QByteArray package;
    LVCommonContainerItemInfo packageInfo;
};

} // namespace

namespace {
// Experiment: chapter mode is on with KOBALT_CHAPTER_MODE=1 in the
// environment or, on a device, with a file named chapter-mode in the Kobalt
// folder. The file is looked for once.
std::atomic_int chapterModeOverride{ -1 };

int chapterMode()
{
    const int override = chapterModeOverride.load();
    if (override >= 0)
        return override;
    const int mode = qgetenv("KOBALT_CHAPTER_MODE").toInt();
    if (mode > 0)
        return mode;
#ifdef KOBALT_CONFIG_DIR
    static const bool marker = QFile::exists(QStringLiteral(KOBALT_CONFIG_DIR "/chapter-mode"));
    return marker;
#else
    return false;
#endif
}

// A number in the chapter-mode file sets the pages of one slice.
int chapterModePages()
{
#ifdef KOBALT_CONFIG_DIR
    static const int pages = [] {
        QFile file(QStringLiteral(KOBALT_CONFIG_DIR "/chapter-mode"));
        return file.open(QIODevice::ReadOnly) ? file.readAll().trimmed().toInt() : 0;
    }();
    return qBound(0, pages, 500);
#else
    return 0;
#endif
}

} // namespace

// KOBALT_CHAPTER_PAGES sets the pages of one layout. The default is 25.
int chapterSlicePages()
{
    const auto pages = qgetenv("KOBALT_CHAPTER_PAGES");
    return !pages.isEmpty()          ? qMax(0, pages.toInt())
            : chapterModePages() > 0 ? chapterModePages()
                                     : 25;
}

int spineItemIndex(const QString &position, bool *atStart)
{
    static const auto fragment = QStringLiteral("/DocFragment");
    const auto start = position.indexOf(fragment);
    if (start < 0) {
        if (atStart)
            *atStart = false;
        return -1;
    }
    auto end = start + fragment.size();
    int index = 0;
    if (end < position.size() && position.at(end) == QLatin1Char('[')) {
        const auto first = end + 1;
        auto digit = first;
        while (digit < position.size() && position.at(digit) >= QLatin1Char('0')
               && position.at(digit) <= QLatin1Char('9'))
            ++digit;
        // Only a complete decimal subscript belongs to the fragment. An
        // omitted or ill-formed subscript keeps the historical first item.
        if (digit > first && digit < position.size() && position.at(digit) == QLatin1Char(']')) {
            index = position.mid(first, digit - first).toInt();
            end = digit + 1;
        }
    }
    if (atStart)
        *atStart = end == position.size()
                || (position.size() - end == 2 && position.endsWith(QLatin1String(".0")));
    return qMax(1, index) - 1;
}

QString ReaderSource::bookPosition(const QString &position) const
{
    if (previewItem < 0)
        return position;
    static const QRegularExpression fragment(QStringLiteral("/DocFragment(?:\\[1\\])?(?=/|\\.|$)"));
    auto key = position;
    return key.replace(fragment, QStringLiteral("/DocFragment[%1]").arg(previewItem + 1));
}

static bool inspectMemoryArchive(const QByteArray &bytes, Publication &publication, QString *error)
{
    auto fail = [error](const QString &message) {
        *error = message;
        return false;
    };
    if (bytes.size() < 22 || bytes.size() > maxBook)
        return fail(strings::get("error.unsupported_publication_size"));
    // Inspect the central directory before giving the archive to the engine.
    if (!publication.inspect(bytes, error))
        return false;
    qint64 expanded = 0;
    for (const auto size : publication.sizes())
        expanded += size;
    if (expanded > 256 * 1024 * 1024)
        return fail(strings::get("error.expanded_publication_is_too_large"));
    return true;
}

bool EngineDocument::supportedArchive(const QByteArray &bytes, QString *error,
                                      QSet<QString> *skippedFonts)
{
    Publication publication;
    const bool valid = inspectMemoryArchive(bytes, publication, error);
    if (skippedFonts)
        *skippedFonts = valid ? publication.skippedFonts() : QSet<QString>{};
    return valid;
}

void setChapterModeOverride(int mode)
{
    chapterModeOverride.store(mode);
}

bool EngineDocument::open(QByteArray bytes, QSize size, const QJsonObject &saved, QString *error,
                          OpeningProgress progress)
{
    Publication publication;
    if (!inspectMemoryArchive(bytes, publication, error))
        return false;
    auto source = std::make_shared<ReaderSource>();
    source->sizes = publication.sizes();
    if (publication.zip64()) {
        // Blaze's memory ZIP reader uses 32-bit offsets. Use the same bounded
        // member reader as file-backed books for ZIP64 input.
        struct MemoryArchive
        {
            QMutex mutex;
            QBuffer buffer;
            ZipResourceIndex index;
        };

        auto archive = std::make_shared<MemoryArchive>();
        archive->buffer.setData(bytes);
        archive->buffer.open(QIODevice::ReadOnly);
        source->resources = std::make_shared<ResourceCache>(
                publication.names(),
                [archive](const QString &name, const ResourceCache::Sink &sink, QString *) {
                    QMutexLocker lock(&archive->mutex);
                    ZipResource member;
                    if (!member.open(archive->buffer, name, archive->index))
                        return false;
                    while (member.valid() && !member.finished()) {
                        const auto block = member.next();
                        if (!block.isEmpty() && !sink(block.constData(), block.size()))
                            return false;
                    }
                    return member.valid();
                },
                std::make_shared<std::atomic_bool>(false));
        source->container = LVContainerRef(new ResourceContainer(source->resources, source->sizes));
    } else {
        source->bytes = std::move(bytes);
        source->container = LVOpenArchieve(
                LVCreateMemoryStream(source->bytes.data(), source->bytes.size(), false, LVOM_READ));
        if (source->container.isNull()) {
            *error = strings::get("error.the_reading_engine_could_not_open_this_epub");
            return false;
        }
    }
    return openSource(std::move(source), size, saved, error, std::move(progress), nullptr, {},
                      publication.skippedFonts());
}

bool EngineDocument::openResources(std::shared_ptr<ResourceCache> resources,
                                   const QMap<QString, qint64> &sizes, QSize size,
                                   const QJsonObject &saved, QString *error,
                                   OpeningProgress progress, OpeningResult *result,
                                   std::function<void()> coverReady,
                                   std::function<void()> cacheReady,
                                   std::function<bool()> cancelled)
{
    auto source = std::make_shared<ReaderSource>();
    source->deferChapterImages = deferOpeningScans;
    source->resources = std::move(resources);
    source->sizes = sizes;
    source->container = LVContainerRef(new ResourceContainer(source->resources, sizes));
    const auto load = [&] {
        if (!openSource(std::move(source), size, saved, error, std::move(progress), result,
                        std::move(coverReady), {}, std::move(cacheReady)))
            return false;
        restoreMainTextHints(saved.value("main_text_hints").toObject());
        return true;
    };
    // Background builds and chapter switches install their own stop checks.
    // A cold opening must also stop after the last resource has been read.
    if (cancelled) {
        try {
            const QScopedValueRollback<decltype(openInterrupt_)> restore(openInterrupt_);
            openInterrupt_ = cancelled;
            const StopCheck check([&] { return !cancelled(); });
            return load();
        } catch (const KoblazeRenderCancelled &) {
            koblazeSetSpineWindow(-1, -1);
            opened_ = false;
            engine_.reset();
            source_.reset();
            if (result)
                *result = OpeningResult::failed(OpeningFailureKind::Cancelled,
                                                strings::key("error.opening_interrupted"));
            if (error)
                *error = strings::get("error.opening_interrupted");
            return false;
        }
    }
    return load();
}

bool EngineDocument::rebindResources(const std::shared_ptr<ResourceCache> &resources,
                                     const QMap<QString, qint64> &sizes)
{
    // A spine item that was opened ahead holds the source too. It reads
    // through the old access, so it goes, with every other side document.
    dropSideDocuments();
    // Previews retain ReaderSource as their parent. Do not change their access
    // underneath them, even if the main reader itself has already closed.
    if (!source_ || source_.use_count() != 1 || !source_->resources || source_->sizes != sizes
        || !resources || !source_->resources->rebind(*resources))
        return false;
    // Rebinding retires all decoded resources. The one complete raster from
    // close is independent of them. Normal page and layout changes still
    // invalidate it, and the opening job has already checked fresh access.
    if (retainedPageKey_ && cache_.size() == 1 && cache_.first().cacheKey() == retainedPageKey_
        && imageReleases_ + 1 == source_->resources->imageReleases()) {
        imageRevision_ = source_->resources->imageRevision();
        imageReleases_ = source_->resources->imageReleases();
    }
    retainedPageKey_ = 0;
    // A whole-book build that stopped when the last session closed may
    // have counted as failed. With new access, try it again, as a cold
    // opening would.
    fullFailed_.clear();
    fullMemoryLimited_ = false;
    return true;
}

QString EngineDocument::resourceError() const
{
    return source_ && source_->resources ? source_->resources->error() : QString();
}

bool EngineDocument::resourcesCancelled() const
{
    return opened_ && engine_ && source_ && source_->resources
            && source_->resources->failure() == ResourceCache::Failure::Cancelled;
}

QJsonObject EngineDocument::resourceStats() const
{
    auto result = source_ && source_->resources ? source_->resources->statistics() : QJsonObject();
    for (auto at = openingTimes_.begin(); at != openingTimes_.end(); ++at)
        result.insert(at.key(), at.value());
    result["fast_shaping"] = fastShaping();
    result["shaping_text_characters"] = shapingText_;
    return result;
}

int EngineDocument::rootFontPixels() const
{
    return normalizeBodyFontSize_ ? kobalt::rootFontPixels(pixels_, bodyFontSize_) : pixels_;
}

int EngineDocument::bodyFontForReplacement() const
{
    return normalizeBodyFontSize_ && bodyFontStable_ && layoutCss_ == userStyleSheet_
                    && layoutPpi_ == readingPpi.load()
            ? bodyFontSize_
            : -1;
}

QString EngineDocument::bodyFontKey() const
{
    // Match the source and parsing policy (including user CSS), independently
    // of the current chapter, viewport and requested reading size.
    const auto key = cacheFingerprint_ + bodyFontProperty
            + QByteArray::number(parsedBookChecksum(parserFormat())) + ':'
            + QByteArray::number(layoutPpi_);
    return QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex());
}

void EngineDocument::applyBodyFont()
{
    // Without a body size the book keeps its own sizes, fixed sizes included.
    engine_->getDocument()->setKoblazeRelativeFontSizes(normalizeBodyFontSize_
                                                        && bodyFontSize_ > 0);
    engine_->setFontSize(rootFontPixels());
}

void EngineDocument::measureBodyFont(bool relativeStylesReady)
{
    bodyFontSize_ = 0;
    bodyFontStable_ = true;
    if (!normalizeBodyFontSize_)
        return;
    // A chapter with too little text leaves the choice to a later chapter.
    // A preview or replacement can inherit an explicit decision not to scale.
    auto *book = source_.get();
    if (book && book->bodyFontSize >= 0) {
        bodyFontSize_ = book->bodyFontSize;
        return;
    }
    auto *document = engine_->getDocument();
    const int parsed = document->getProps()->getIntDef(bodyFontProperty, -1);
    bool stable = true;
    int measured = parsed;
    // A verified checkpoint also saves an uncached background build the
    // style walk. Keep the parsed property for future whole-book cache hits.
    if (measured < 0 && book && windowFirst_ < 0)
        measured = book->wholeBodyFont.value("urem256").toInt(-1);
    if (measured < 0) {
        // Measure styles with relative font sizes. Nested em sizes then keep
        // fractions of a pixel, the same as when the book is laid out.
        // User rules can select attributes added after parsing. Measure
        // their effect only once those markers are on the document.
        if (!relativeStylesReady || userStyleSheet_.contains("data-kobalt-")) {
            document->setKoblazeRelativeFontSizes(true);
            auto *stylesheet = document->getStyleSheet();
            stylesheet->push();
            document->getRootNode()->initNodeStyleRecursive(nullptr);
            stylesheet->pop();
        }
        measured = bodyFontSize(document, stable);
    }
    // A media query can choose different relative sizes after rotation.
    bodyFontStable_ = stable && !document->_media_size_checked;
    if (parsed < 0 && bodyFontStable_) {
        document->getProps()->setInt(bodyFontProperty, measured);
        document->setCacheFileStale(true);
    }
    if (bodyFontStable_ && book && windowFirst_ < 0 && !book->parent && !cacheFingerprint_.isEmpty()
        && validBodyFontSize(measured))
        book->wholeBodyFont = qt::object({ { "key", bodyFontKey() }, { "urem256", measured } });
    if (bodyFontStable_ && book && measured > 0)
        book->bodyFontSize = measured;
    bodyFontSize_ = qMax(0, measured);
}

bool EngineDocument::openSource(std::shared_ptr<ReaderSource> source, QSize size,
                                const QJsonObject &saved, QString *error, OpeningProgress progress,
                                OpeningResult *result, std::function<void()> coverReady,
                                QSet<QString> skippedFonts, std::function<void()> cacheReady,
                                int widened)
{
    DiagnosticOperation opening("engine-open", engineCancellationRequested);
    if (result)
        *result = {};
    const auto fail = [error, result](OpeningFailureKind kind, const char *reason,
                                      const QString &detail = QString()) {
        if (result)
            *result = OpeningResult::failed(kind, reason, detail);
        // Old direct-engine/preview callers still receive their original text.
        if (error)
            *error = detail.isEmpty() ? strings::get(reason) : detail;
        return false;
    };
    // An earlier chapter that could not be read must not keep this one closed.
    if (source->resources)
        source->resources->retryAfterFailure();
#if __has_include(<koblaze.h>)
    // The engine has room for 16 documents. A load makes its own and, one
    // at a time, short-lived ones for the package files. A document made
    // without room would share the nodes of another one.
    if (ldomDocument::koblazeFreeDocumentSlots() < 3)
        return fail(OpeningFailureKind::Io,
                    strings::key("error.the_reading_engine_could_not_open_this_epub"));
#endif
    opened_ = false;
    openingTimes_ = {};
    shapingText_ = 0;
    const auto shaping = qgetenv("KOBALT_FAST_SHAPING");
    shapingOverride_ = shaping == "0" ? 0 : shaping == "1" ? 1 : -1;
    QElapsedTimer phase;
    phase.start();
    LVStreamRef stream;
    if (source->singleDocument()) {
        const auto &names = source->resources->names();
        if (names.size() == 1)
            stream = source->container->OpenStream(cre(names.first()).c_str(), LVOM_READ);
        if (stream.isNull())
            return fail(OpeningFailureKind::Io, strings::key("error.cannot_read_the_publication"));
    } else {
        // Supplying a container skips format detection in the engine. Keep the
        // EPUB media-type check at this boundary for every resource provider. Some
        // tools leave out the file, so only another type is refused.
        const QByteArray expectedType("application/epub+zip");
        auto mime = source->container->OpenStream(U"mimetype", LVOM_READ);
        QByteArray mediaType(expectedType.size(), '\0');
        lvsize_t read = 0;
        const bool otherType = !mime.isNull()
                && (mime->GetSize() != lvsize_t(mediaType.size())
                    || mime->Read(mediaType.data(), mediaType.size(), &read) != LVERR_OK
                    || read != lvsize_t(mediaType.size()) || mediaType != expectedType);
        if (source->resources && !source->resources->error().isEmpty())
            return fail(OpeningFailureKind::Io, "opening.resource-read",
                        source->resources->error());
        if (otherType) {
            return fail(OpeningFailureKind::Unsupported,
                        strings::key("error.the_publication_is_not_an_epub"));
        }
    }
    if (!initializeFonts())
        return fail(OpeningFailureKind::HostUnavailable,
                    strings::key("error.the_reading_font_is_unavailable"));
    setUnpackedStorageLimit();
    if (source_ && source_ != source) {
        dropSideDocuments();
        fullFailed_.clear();
        fullMemoryLimited_ = false;
        fullUncached_.clear();
        cachedCopyKey_.clear();
    }
    configure(size, saved);
    layoutInterrupted_ = false;
    openedFromCache_ = false;
    // Stream loading does not set a filename. CREngine uses its presence to
    // distinguish a loaded document from its internal blank/error document,
    // and suppresses pagination callbacks for the latter. With a fingerprint,
    // the name and checksum also select this book's cache file.
    auto properties = engine_->getDocProps();
    // Runtime only, never saved settings. The document cache holds the whole
    // book, so a window does not use it.
    const auto original = saved.value("position").toString();
    const auto bookmark = source->mapPosition(original);
    int firstSpineItem = saved.value("koblaze_first_spine_item").toInt(-1);
    int lastSpineItem = saved.value("koblaze_last_spine_item").toInt(firstSpineItem);
    const qint64 markupBytes = source->singleDocument() ? qint64(stream->GetSize())
                                                        : uncompressedMarkupBytes(source->sizes);
    const auto openMemory = currentMemorySample();
    const auto openBudget = wholeBookMemoryBudget(openMemory.totalKib, openMemory.availableKib);
    // A retry of a cold opening that already declined the whole book keeps
    // that decision, so the fallback is still reported once it opens.
    bool wholeBookDeclinedOnOpen = saved.value("koblaze_whole_book_declined").toBool();
    const int mode = chapterMode();
    const bool wholeBookAllowed = !wholeBookDeclinedOnOpen
            && wholeBookFitsBudget(markupBytes, openBudget)
            && (!source->resources || markupBytes <= source->resources->wholeBookLimit());
    // Experiment: KOBALT_CHAPTER_MODE=1 opens every book with the text of
    // the spine item of the saved position and its two neighbors only.
    // A book whose markup exceeds the device's whole-book memory budget also
    // opens in chapter mode so it stays responsive and avoids OOM.
    if (source->singleDocument()) {
        // A single stream has no independent chapters to page in on demand.
        if (!wholeBookAllowed || markupBytes > documentByteBudget(openMemory))
            return fail(OpeningFailureKind::HostUnavailable,
                        strings::key("error.publication_exceeds_the_memory_limit"));
        firstSpineItem = lastSpineItem = -1;
    } else if ((mode || !wholeBookAllowed) && !saved.contains("koblaze_first_spine_item")
               && !source->parent) {
        wholeBookDeclinedOnOpen = !mode && !wholeBookAllowed;
        const int item = qMax(0, spineItemIndex(bookmark));
        slicePages_ = chapterSlicePages();
        firstSpineItem = slicePages_ > 0 ? item : qMax(0, item - 1);
        lastSpineItem = slicePages_ > 0 ? item : item + 1;
    }
    EngineSlowdownScope slowdown(firstSpineItem >= 0,
                                 [this] { return openInterrupt_ && openInterrupt_(); });
    QElapsedTimer windowTimer;
    windowTimer.start();
    windowFirst_ = firstSpineItem < 0 ? -1 : firstSpineItem;
    if (windowFirst_ >= 0 && mode == 2 && wholeBookAllowed && source->resources)
        source->resources->retainForPagination();
    windowLast_ = firstSpineItem < 0 ? -1 : lastSpineItem;
    sliceFirst_ = sliceEnd_ = visiblePages_ = sliceForcedEnd_ = sliceExtra_ = 0;
    sliceTarget_ = -1;
    sliceTop_ = sliceEndTop_ = -1;
    sliceKeepsMargin_ = true;
    sliceHistory_.clear();
    slicePlaces_.clear();
    lastTurn_ = 0;
    const bool keyed =
            !cacheDirectory_.isEmpty() && !cacheFingerprint_.isEmpty() && firstSpineItem < 0;
    if (keyed) {
        properties->setString(
                DOC_PROP_FILE_NAME,
                Utf8ToUnicode(lString8(documentCacheName(cacheFingerprint_).toUtf8().constData())));
        // Blaze decides whether to cache a standalone book by its document size.
        // A large FB2 can compress below the minimum cache size.
        const auto bytes = source->singleDocument() ? markupBytes : cacheBytes_;
        properties->setString(DOC_PROP_FILE_SIZE,
                              lString32::itoa(int(qBound(qint64(0), bytes, qint64(INT_MAX)))));
    } else
        properties->setString(DOC_PROP_FILE_NAME,
                              source->singleDocument() ? lString32(stream->GetName())
                                                       : lString32(U"publication.epub"));
    // Once for a source: showSpineItems() opens the same source again.
    if (!source->singleDocument() && !source->parent && !source->contentContainer) {
        source->container =
                LVContainerRef(new ContentContainer(source->container, std::move(skippedFonts)));
        source->contentContainer = true;
    }
    OpeningCallback callback(engine_, progress, openInterrupt_, normalizeBodyFontSize_);
    const bool replacing = bool(openingBook_);
    if (replacing) {
        source->book = std::move(openingBook_);
        source->bodyFontSize = std::exchange(openingBodyFontSize_, -1);
    }
    if (!source->book)
        source->book = std::make_shared<OpenBook>(source->identity);
    source_ = std::move(source);
    const bool hybridOpening = mode == 2 && normalizeBodyFontSize_ && slices() && !source_->parent
            && !saved.contains("koblaze_first_spine_item");
    if (hybridOpening || (replacing && normalizeBodyFontSize_)) {
        const auto record = saved.value("whole_body_font").toObject();
        const int measured = record.value("urem256").toInt(-1);
        if (!cacheFingerprint_.isEmpty() && validBodyFontSize(measured)
            && record.value("key").toString() == bodyFontKey()) {
            if (windowFirst_ >= 0)
                source_->bodyFontSize = measured;
            source_->wholeBodyFont =
                    qt::object({ { "key", record.value("key") }, { "urem256", measured } });
        }
    }
    const bool groupOpening = hybridOpening && wholeBookAllowed && source_->bodyFontSize < 0;
    // Choose the document stylesheet before Blaze checks the cached layout.
    applyStyleSheet();
    openingTimes_["model_prepare_ms"] = double(phase.restart());
    bool loaded;
    bool markdownLimitExceeded = false;
    {
        DocumentCacheScope cache(keyed && !bypassDocumentCache_ ? cacheDirectory_ : QString());
        if (keyed)
            properties->setHex(DOC_PROP_FILE_CRC32, parsedBookChecksum(parserFormat()));
#if __has_include(<koblaze.h>)
#  ifdef KOBLAZE_SKIP_DOCUMENT_FONTS
        // With a reading font, no element uses a font of the book. The
        // engine then lists those fonts and does not read their files.
        fontsSkipped_ = firstSpineItem >= 0 && !face_.isEmpty();
        {
            auto fonts = LVCreatePropsContainer();
            fonts->setBool(PROP_EMBEDDED_FONTS, !fontsSkipped_);
            engine_->propsApply(fonts);
        }
#  endif
#  ifdef KOBLAZE_DOCUMENT_FONT_DATA
        // The fork keeps the data of embedded fonts for the next part of
        // the same book. Another book has other fonts under the same names.
        const auto &book = source_->parent ? source_->parent->book : source_->book;
        useDocumentFontSource(book->identity);
#  endif
        // Experimental, with the koblaze fork only: load the text of a
        // window of spine items. The others stay empty.
        const bool selectChapter = firstSpineItem == 0 && lastSpineItem == 0
                && !saved.contains("koblaze_first_spine_item");
        const auto path =
                selectChapter ? cre(saved.value("initial_chapter_path").toString()) : lString32();
        KoblazeSpineTarget target{ path, firstSpineItem, lastSpineItem,
                                   groupOpening ? unitBudget() : 0 };
        koblazeSetSpineWindow(firstSpineItem, lastSpineItem,
                              groupOpening || !path.empty() ? &target : nullptr);
#endif
        if (source_->singleDocument()) {
            const auto format = source_->resources->format();
            const auto parser = format == ResourceCache::Format::FictionBook ? doc_format_fb2
                    : format == ResourceCache::Format::PlainText             ? doc_format_txt
                                                                             : doc_format_md;
            loaded = engine_->LoadDocument(stream, false, LVContainerRef(), parser,
                                           int(documentByteBudget(openMemory)),
                                           &markdownLimitExceeded);
        } else {
            loaded = engine_->LoadDocument(LVCreateMemoryStream(), false, source_->container);
        }
#if __has_include(<koblaze.h>)
        koblazeSetSpineWindow(-1, -1);
        if (target.index >= 0) {
            windowFirst_ = firstSpineItem = target.index;
            windowLast_ = lastSpineItem = target.last;
        }
#endif
        // A parsed document is rendered only after Render(); one restored
        // from the cache arrives rendered.
        openedFromCache_ = loaded && cache.enabled() && engine_->getDocument()->isRendered();
    }
    // A failed neighbour must not block a readable target. The explicit
    // retry cannot expand the window again or turn cancellation into a retry.
    const auto retryTarget = [&] {
        auto single = saved;
        single["koblaze_first_spine_item"] = firstSpineItem;
        single["koblaze_last_spine_item"] = firstSpineItem;
        source_->bodyFontSize = -1;
        if (error)
            error->clear();
        return openSource(source_, size, single, error, std::move(progress), result,
                          std::move(coverReady), {}, std::move(cacheReady));
    };
    const auto canRetryTarget = [&] {
        return groupOpening && lastSpineItem > firstSpineItem && source_->resources
                && source_->resources->failure() != ResourceCache::Failure::Cancelled
                && (!openInterrupt_ || !openInterrupt_());
    };
    if (!resourceError().isEmpty() && canRetryTarget())
        return retryTarget();
    const auto notes = loaded && firstSpineItem >= 0 && inpageFootnotes_ && wholeBookAllowed
            ? pageNoteLayout()
            : PageNoteLayout::Chapters;
    if (notes == PageNoteLayout::Interrupted)
        return fail(OpeningFailureKind::Cancelled, strings::key("error.opening_interrupted"));
    if (notes == PageNoteLayout::WholeBook) {
        auto whole = saved;
        whole["koblaze_first_spine_item"] = -1;
        whole["koblaze_last_spine_item"] = -1;
        return openSource(source_, size, whole, error, std::move(progress), result,
                          std::move(coverReady), {}, std::move(cacheReady));
    }
    openingTimes_["model_cache_hit"] = openedFromCache_;
    if (openedFromCache_ && cacheReady)
        cacheReady();
    if (!loaded) {
        const auto resourceFailure = resourceError();
        engine_.reset();
        if (markdownLimitExceeded)
            return fail(OpeningFailureKind::HostUnavailable,
                        strings::key("error.publication_exceeds_the_memory_limit"));
        return resourceFailure.isEmpty()
                ? fail(OpeningFailureKind::InvalidContent,
                       source_->singleDocument()
                               ? strings::key("error.cannot_read_the_publication")
                               : strings::key("error.the_reading_engine_could_not_open_this_epub"))
                : fail(OpeningFailureKind::Io, "opening.resource-read", resourceFailure);
    }
    // A saved chapter may have disappeared. Start the first window at the book
    // start and let position restoration report the fallback after layout.
    if (result && firstSpineItem > 0 && firstSpineItem >= spineItems().size()) {
        auto first = saved;
        first["koblaze_first_spine_item"] = 0;
        first["koblaze_last_spine_item"] = 0;
        if (wholeBookDeclinedOnOpen)
            first["koblaze_whole_book_declined"] = true;
        return openSource(source_, size, first, error, std::move(progress), result,
                          std::move(coverReady), {}, std::move(cacheReady));
    }
    // Without a result to report that fallback, a window beyond the spine is refused.
    if (firstSpineItem >= 0 && firstSpineItem >= spineItems().size()) {
        engine_.reset();
        return fail(OpeningFailureKind::InvalidContent,
                    strings::key("error.saved_reading_position_no_longer_exists"));
    }
    if (coverReady)
        std::exchange(coverReady, {})();
    source_->embeddedFonts = source_->parent ? source_->parent->embeddedFonts : embeddedFontCount();
    applyPublisherFontFallbacks();
    auto *document = engine_->getDocument();
    const bool sameRenderingPolicy = callback.CanReuseCachedPages(document->getProps());
    // A compatible engine update keeps the parsed DOM and Kobalt's markers.
    // Rebuild only its layout when shaping or hyphenation rules have changed.
    if (openedFromCache_ && !sameRenderingPolicy) {
        document->forceReinitStyles();
        engine_->requestRender();
        document->setCacheFileStale(true);
    }
    document->getProps()->setString("kobalt.rendering.policy",
                                    Utf8ToUnicode(lString8(KOBALT_RENDERING_POLICY)));
    document->getProps()->setInt("kobalt.bionic.mode", bionic_ == "bold" ? boldReadingLayout : 0);
    openingTimes_["model_parse_ms"] = double(phase.restart());
    // Keep the package dictionary for untagged text. TextLangMan resolves
    // shaping, line breaking and quotation marks from the XHTML language.
    if (const auto language = engine_->getLanguage().trim(); !language.empty()) {
        auto properties = LVCreatePropsContainer();
        properties->setString(PROP_TEXTLANG_MAIN_LANG, language);
        engine_->propsApply(properties);
    }
#ifdef KOBLAZE_CANCEL_CHECK
    koblazeCheckCancel();
#endif
    // These optional markers can be added to older parsed caches without
    // changing source text, IDs or saved positions.
    markPageNotes();
    // A cached book was saved with these markers and its styles. Marking it
    // again would discard the cached pages.
    if (!openedFromCache_) {
        auto *root = document->getRootNode();
        if (root->getStyle().isNull()) {
            // Structural CSS selectors can invalidate styles after parsing.
            // Publisher alignment and leading-image margins need them before
            // Kobalt adds its layout markers, without paginating the document.
            auto *stylesheet = document->getStyleSheet();
            stylesheet->push();
            root->initNodeStyleRecursive(nullptr);
            stylesheet->pop();
        }
        markBodyAlignment(document,
                          source_->resources
                                  && source_->resources->format()
                                          == ResourceCache::Format::FictionBook);
        // Only the beautifier's style rules read its marks. A part of a
        // book loads again quickly when one of those settings is turned on.
        beautifierSkipped_ = firstSpineItem >= 0
                && !(beautifierInitials_ || beautifierSpacing_ || beautifierIndent_);
        if (!beautifierSkipped_)
            markBeautifierContent(document);
        markChapterLeadingImages(engine_.get());
        markKoboLinkDecorations();
        // Use the relative styles from the parser or the structural CSS pass.
        measureBodyFont(document->koblazeRelativeFontSizes());
        // Loading computed styles before the body markers existed, including in previews.
        engine_->getDocument()->forceReinitStyles();
    }
#ifdef KOBLAZE_CANCEL_CHECK
    koblazeCheckCancel();
#endif
#ifdef KOBLAZE_DROP_EMPTY_PAGES
    // Two forced page breaks with nothing between them, at the start of
    // some chapters, give a page without height: the reader saw an empty
    // page before the chapter. Leave such pages out.
    engine_->getDocument()->setKoblazeDropEmptyPages(true);
#endif
#ifdef KOBLAZE_DROP_BLANK_PAGES
    // CSS keeps a page that shows only a margin or padding. The book
    // normalization rule leaves it out.
    engine_->getDocument()->setKoblazeDropBlankPages(normalizeBlankPages_);
#endif
    document->setDocFlag(DOC_FLAG_KEEP_FOOTNOTES_TOGETHER,
                         inpageFootnotes_ && keepFootnotesTogether_);
    if (openedFromCache_)
        measureBodyFont();
    applyBodyFont();
    applyStyleSheet();
    if (shapingOverride_ < 0) {
        // This optional parsed-cache property avoids walking text on a cache hit.
        // Its key includes the cap; older caches count once and retain their DOM.
        constexpr auto countProperty = "kobalt.shaping.text.250000";
        shapingText_ = openedFromCache_ && sameRenderingPolicy
                ? document->getProps()->getIntDef(countProperty, -1)
                : -1;
        if (shapingText_ < 0 || shapingText_ > fastShapingMinimum) {
            shapingText_ = shapingText(document->getRootNode(), fastShapingMinimum);
            document->getProps()->setInt(countProperty, shapingText_);
            document->setCacheFileStale(true);
        }
    }
    // The first layout reaches the saved place in a long spine item. The
    // choice of the shaping depends on how much text that is.
    if (slices())
        sliceTarget_ = textBefore(bookmark);
    activateFastShaping();
    applySlice();
    engine_->Render();
    engine_->groupColumns(hideNonlinearFragments_, chapterStartsSpread_);
    openingTimes_["model_paginate_ms"] = double(phase.restart());
    openingTimes_["model_layout_reused"] = openedFromCache_ && !callback.didPaginate();
    cutSlice();
#if __has_include(<koblaze.h>)
    // The first slice also ends at a page that starts a block.
    if (!extendSlice())
        throw KoblazeRenderCancelled();
#endif
    spineItemCount_ = spineItems().size();
    windowFirst_ = firstSpineItem < 0 ? -1 : firstSpineItem;
    windowLast_ = firstSpineItem < 0 ? -1 : qMin(lastSpineItem, spineItemCount_ - 1);
    // A book that opens for the first time continues its saved page estimate.
    // Later windows of the same book keep the one they have.
    if (windowFirst_ >= 0 && source_->pageEstimate.map.items() != spineItemCount_)
        restorePageEstimate(saved.value("page_estimate"));
    engineSlowdownPause();
    windowLoadMs_ = firstSpineItem < 0 ? -1 : windowTimer.elapsed();
    if (!resourceError().isEmpty()) {
        if (canRetryTarget())
            return retryTarget();
        const auto detail = resourceError();
        engine_.reset();
        return fail(OpeningFailureKind::Io, "opening.resource-read", detail);
    }
    // A window without content still has one page, without height.
    bool noPages = !pages();
    if (!noPages && firstSpineItem >= 0) {
        const auto *list = engine_->getPageList();
        noPages = true;
        for (int i = 0; list && i < list->length() && noPages; ++i)
            noPages = list->get(i)->height <= 0;
    }
    if (noPages && firstSpineItem >= 0 && spineItemCount_ > 0
        && (firstSpineItem > 0 || windowLast_ + 1 < spineItemCount_)) {
        // A spine item can have no page: an empty file, or content that is
        // not shown. As a part of the whole book it adds nothing. Loaded
        // alone it must not end the book: load it with the spine items
        // beside it, on the side that the reader is going to. The first
        // two tries add one item each. Later ones add as many items as
        // were added before, so a long run of empty items takes a few
        // loads and calls, not one for each item.
        const int step = qMax(1, widened);
        auto wider = saved;
        const bool forward = (emptyUnitDirection_ >= 0 && windowLast_ + 1 < spineItemCount_)
                || firstSpineItem == 0;
        wider["koblaze_first_spine_item"] =
                forward ? firstSpineItem : qMax(0, firstSpineItem - step);
        wider["koblaze_last_spine_item"] =
                forward ? qMin(spineItemCount_ - 1, windowLast_ + step) : windowLast_;
        if (wholeBookDeclinedOnOpen)
            wider["koblaze_whole_book_declined"] = true;
        return openSource(source_, size, wider, error, {}, result, {}, {}, {}, widened + step);
    }
    if (!pages()) {
        engine_.reset();
        return fail(OpeningFailureKind::InvalidContent,
                    strings::key("error.the_publication_has_no_pages"));
    }
    // A window leaves unparsed chapters at their manifest paths. Merge only
    // loaded slots so an earlier recovery survives a switch back to another window.
    auto &paths = source_->selectedSpine;
    auto &flags = source_->fallbackSlots;
    if (paths.size() != spineItemCount_) {
        paths = spineItems();
        flags = qstring(document->getProps()->getStringDef("blaze.epub.fallback_slots", ""))
                        .toLatin1();
    } else if (source_->pendingFallbacks()) {
        const auto choices = document->getProps()->getStringDef("blaze.epub.fallback_slots", "");
        const auto items = spineItems();
        const int first = windowFirst_ < 0 ? 0 : windowFirst_;
        const int last = windowFirst_ < 0 ? spineItemCount_ - 1 : windowLast_;
        for (int i = first; i <= last; ++i) {
            if (!source_->pendingFallback(i))
                continue;
            flags[i] = i < choices.length() ? char(choices[i]) : '-';
            if (paths.at(i) != items.at(i)) {
                paths[i] = items.at(i);
                source_->boundaries = {};
            }
        }
    }
    // The first layout gives its pages too, also when the saved position
    // is in another slice. Each later layout observes itself.
    observeLayout();
    engine_->getCurPage();
    anchor_ = qstring(engine_->getBookmark().toString());
    const auto reference = saved.value("note_reference").toString();
    if (!bookmark.isEmpty() && result) {
        *result = restoreSavedPosition(bookmark, reference);
        if (!result->ready()) {
            engine_.reset();
            if (error)
                *error = result->failure()->detail.isEmpty()
                        ? strings::get(result->failure()->reason.constData())
                        : result->failure()->detail;
            return false;
        }
    } else if (!bookmark.isEmpty() && !goTo(bookmark, reference)) {
        engine_.reset();
        return fail(OpeningFailureKind::InvalidContent,
                    strings::key("error.saved_reading_position_no_longer_exists"));
    }
    opened_ = true;
    if (wholeBookDeclinedOnOpen) {
        fullFailed_ = fullDocumentKey(settingsState());
        fullMemoryLimited_ = true;
        diagnostic("whole-book-failed",
                   { { "step", "open" },
                     { "reason", QStringLiteral("memory-limit") },
                     { "spine_bytes", double(markupBytes) },
                     { "max_spine_bytes", double(openBudget.maxSpineBytes) } },
                   DiagnosticSeverity::Warning);
    }
    return true;
}

bool EngineDocument::showSpineItemOf(const QString &position)
{
    if (windowFirst_ < 0)
        return true;
    const int item = spineItemIndex(position);
    if (item < 0 || (item >= windowFirst_ && item <= windowLast_))
        return true;
    if (slicePages_ > 0) {
        const auto unit = unitFrom(item);
        return showSpineItems(unit.first, unit.second);
    }
    return showSpineItems(qMax(0, item - 1), qMin(spineItemCount_ - 1, item + 1));
}

QJsonObject EngineDocument::windowSettings(int first, int last) const
{
    // Without the page estimate: it changes with every page, and the
    // settings decide whether the document prepared ahead can be shown.
    auto saved = settingsState();
    saved["koblaze_first_spine_item"] = first;
    saved["koblaze_last_spine_item"] = last;
    if (first >= 0) {
        // Outside the window a position has no text, so the book opens at
        // the start of the window.
        const int item = spineItemIndex(saved.value("position").toString());
        if (item < first || item > last)
            saved.remove("position");
    }
    return saved;
}

bool EngineDocument::hasPageAt(const QString &position) const
{
    const auto pointer = engine_->getDocument()->createXPointer(cre(position));
    // CREngine maps a hidden node to page zero. Only a laid-out position
    // can carry the reader between layouts.
    return hasLayout(pointer);
}

// Both prepared and freshly opened layouts must prove they can display the
// current passage before taking ownership of the reading document.
bool EngineDocument::adoptLayout(EngineDocument &next, const QString &place,
                                 const std::function<bool()> &current)
{
    if ((current && !current()) || !next.hasPageAt(place)
        || ((next.position() != place || next.noteReference_ != noteReference_)
            && !next.goTo(place, noteReference_))
        || (current && !current()))
        return false;
    next.pageAnchor_ = pageAnchor_ && pixels_ == next.pixels_;
    auto old = std::make_unique<EngineDocument>(fonts_);
    *old = std::move(*this);
    *this = std::move(next);
    // The new layout kept the decoded images of the old one. Only now that
    // it is shown does the old one let go, so a purge frees their memory.
    if (old->source_ && old->source_->resources && source_
        && old->source_->resources != source_->resources)
        old->source_->resources->clearDecoded();
    retire(std::move(old));
    return true;
}

void EngineDocument::carryBoundaries(EngineDocument &next) const
{
    if (!source_ || !next.source_ || source_ == next.source_)
        return;
    const auto &from = *source_;
    auto &to = *next.source_;
    // The scan records source paths, including TOC anchors still awaiting resolution.
    // A new layout of the same spine can use them without rereading its chapters.
    if (from.boundaries.status == ReaderSource::Boundaries::Complete
        && to.boundaries.status == ReaderSource::Boundaries::Unchecked && !from.parent && !to.parent
        && from.book == to.book && !from.pendingFallbacks()
        && from.selectedSpine == to.selectedSpine
        && nonLinearSpineItems() == next.nonLinearSpineItems())
        to.boundaries = from.boundaries;
}

void EngineDocument::carryTextKnowledge(EngineDocument &next) const
{
    // A new layout of the book reads it through new resources. The images
    // that this layout decoded are drawn the same way there.
    if (source_ && next.source_ && source_->resources && next.source_->resources)
        next.source_->resources->keepDecodedImages(*source_->resources);
    if (!source_ || !next.source_ || source_ == next.source_ || spineItemCount_ <= 0
        || next.spineItemCount_ != spineItemCount_)
        return;
    const auto &from = *source_;
    auto &to = *next.source_;
    carryBoundaries(next);
    // Reuse wrapper results in this layout's TOC order and with its own probe limit.
    if (!from.parent && !to.parent && from.book == to.book && !from.chapterImageReadFailed
        && to.chapterImages.isEmpty())
        to.previousChapterImages = from.chapterImages;
    if (from.pageEstimate.map.items() == spineItemCount_) {
        // The weights that this book corrected, and the measured text.
        auto &map = next.pageMap();
        map.setPrior(from.pageEstimate.map.model());
        map.takeMeasurements(from.pageEstimate.map);
    }
    // Chapter ticks come from the whole book: the next document keeps them
    // until it measures its own, so the record that it saves has them.
    if (to.pageEstimate.ticks.isEmpty() && !from.pageEstimate.ticks.isEmpty()) {
        to.pageEstimate.ticks = from.pageEstimate.ticks;
        to.pageEstimate.ticksKey = from.pageEstimate.ticksKey;
        to.pageEstimate.ticksRange = from.pageEstimate.ticksRange;
    }
    // The chapter file that the Nickel position codec parsed belongs to the
    // book, not to this document.
    if (nativePositions_ && !next.nativePositions_)
        next.nativePositions_ = nativePositions_;
    if (!to.selectionEndpoints)
        to.selectionEndpoints = from.selectionEndpoints;
    if (to.linkTargets.isEmpty())
        to.linkTargets = from.linkTargets;
    else {
        for (auto it = from.linkTargets.cbegin();
             it != from.linkTargets.cend() && to.linkTargets.size() < ReaderSource::maxLinkTargets;
             ++it)
            to.linkTargets.insert(it.key(), it.value());
    }
}

void EngineDocument::releaseRetired()
{
    retired_.clear();
    // The next whole-book build can wait indefinitely after a font edit.
    // Release the old layout and parked worker during ordinary idle cleanup.
    if (full_ || building_ || resized_)
        discardStaleBuilds(fullDocumentKey(settingsState()));
}

bool EngineDocument::setChapterMode(bool fast, const appearance::Patch &patch, QSize size,
                                    OpeningProgress progress, const std::function<bool()> &current)
{
    if (!source_ || !engine_ || (current && !current()))
        return false;
    if (source_->singleDocument())
        return applyAppearance(patch, size, std::move(progress));
    // Hybrid rendering prepared the whole book for this appearance: show
    // that document. Nothing is loaded and nothing moves on the page. The
    // appearance compares without the page estimate, which costs more to
    // make.
    bool prepared = false;
    if (!fast && full_ && fullSize_ == (size.isValid() ? size : size_)) {
        const auto before = settingsState();
        prepared = fullKey_ == fullDocumentKey(before);
        for (auto it = patch.fields().begin(); it != patch.fields().end() && prepared; ++it)
            prepared = !before.contains(it.key()) || before.value(it.key()) == it.value();
    }
    if (prepared) {
        auto full = std::move(full_);
        if (externalChapters_) {
            full->setChapters(contents_, graph_);
            full->externalChapters_ = true;
        }
        full->interrupt_ = interrupt_;
        full->nativeLocation_ = nativeLocation_;
        carryTextKnowledge(*full);
        if (adoptLayout(*full, position(), current))
            return true;
        if (!current || current()) {
            fullFailed_ = fullKey_;
            fullMemoryLimited_ = false;
            diagnostic("whole-book-failed", { { "step", "adopt" } }, DiagnosticSeverity::Warning);
        }
        // A whole book can write its cache file as it goes: not in this turn.
        retire(std::move(full));
        return false;
    }
    // Only the page size changes, and the whole book is shown.
    bool resizeOnly = fast && windowFirst_ < 0 && !source_->parent && size.isValid()
            && size != size_ && (!normalizeBodyFontSize_ || bodyFontStable_);
    if (resizeOnly) {
        const auto before = settingsState();
        for (auto it = patch.fields().begin(); it != patch.fields().end() && resizeOnly; ++it)
            resizeOnly = !before.contains(it.key()) || before.value(it.key()) == it.value();
    }
    // The whole book kept the layout of this page size: it stays on screen
    // with that layout. No chapter is opened and nothing is built again.
    // When the kept layout does not fit after all, for example after a
    // change of the reading density, the chapter is shown as usual: a new
    // layout of the whole book would hold up the reader.
    if (resizeOnly && size == alternateViewport_) {
        swapOnly_ = true;
        const bool swapped = applyAppearance(patch, size, progress);
        swapOnly_ = false;
        if (swapped)
            return true;
    }
    // Opening a document repairs invalid saved settings. A live edit must
    // pass the same checks as an edit that keeps the current layout.
    if (!patch.fields().isEmpty() && !updateAppearance(patch, size, {}, AppearanceAction::Validate))
        return false;
    if (!fast && !source_->parent) {
        qint64 totalSpineBytes = 0;
        for (const qint64 bytes : spineBytes())
            totalSpineBytes += bytes;
        WholeBookMemoryBudget budget;
        if (!wholeBookFitsMemory(totalSpineBytes, source_->resources.get(), &budget)) {
            diagnostic("whole-book-failed",
                       { { "step", "switch" },
                         { "reason", QStringLiteral("memory-limit") },
                         { "spine_bytes", double(totalSpineBytes) },
                         { "max_spine_bytes", double(budget.maxSpineBytes) } },
                       DiagnosticSeverity::Warning);
            if (windowFirst_ >= 0) {
                // Apply the edit to the chapters, also a request for notes
                // on their pages, which would otherwise ask for this switch
                // again.
                struct Declined
                {
                    bool &flag;

                    ~Declined() { flag = false; }
                } declined{ wholeBookDeclined_ };

                wholeBookDeclined_ = true;
                const bool updated = applyAppearance(patch, size, std::move(progress));
                if (updated) {
                    fullFailed_ = fullDocumentKey(settingsState());
                    fullMemoryLimited_ = true;
                }
                return updated;
            }
            return false;
        }
    }
    auto saved = state();
    // Apply sends the resolved preview. A percentage gap follows the font
    // size and a new face can clamp its axes. Neither changes the body scale.
    bool keepScale = fast && bodyFontForReplacement() >= 0;
    const bool newFace = patch.fields().value("font_face").toString(face_) != face_;
    for (auto it = patch.fields().begin(); it != patch.fields().end(); ++it) {
        const auto key = it.key();
        if (saved.value(key) != it.value() && key != "font_face" && key != "font_pixels"
            && !(columnSpacingPercent_ && key == "column_spacing")
            && !(newFace && (key == "font_weight" || key == "font_optical_size")))
            keepScale = false;
        saved[key] = it.value();
    }
    saved.remove("page_estimate");
    const auto place = saved.value("font_pixels").toInt(pixels_) != pixels_ ? fontResizePosition()
                                                                            : position();
    saved["position"] = place;
    const int item = fast ? qMax(0, spineItemIndex(place)) : -1;
    saved["koblaze_first_spine_item"] = item;
    saved["koblaze_last_spine_item"] = item;
    EngineDocument next(fonts_);
    next.openingBook_ = source_->book;
    if (!keepScale)
        saved.remove("whole_body_font");
    else if (windowFirst_ < 0)
        next.openingBodyFontSize_ = bodyFontForReplacement();
    // The same slices as an opening, so that the saved page estimate fits.
    next.slicePages_ = fast ? qMax(1, chapterSlicePages()) : 0;
    next.userStyleSheet_ = userStyleSheet_;
    next.cacheDirectory_ = cacheDirectory_;
    next.bypassDocumentCache_ = true;
    next.cacheFingerprint_ = cacheFingerprint_;
    next.cachePolicy_ = cachePolicy_;
    next.cacheBytes_ = cacheBytes_;
    next.interrupt_ = interrupt_;
    next.openInterrupt_ = [current] { return current && !current(); };
    next.nativeLocation_ = nativeLocation_;
    QString error;
    // Keep the displayed document usable until the replacement is complete.
#ifdef KOBLAZE_CANCEL_CHECK
    try {
        const StopCheck check(current);
#endif
        const auto viewport = size.isValid() ? size : size_;
        const bool opened = source_->resources
                ? next.openResources(source_->resources->fresh(), source_->sizes, viewport, saved,
                                     &error, std::move(progress))
                : next.open(source_->bytes, viewport, saved, &error, std::move(progress));
        if (!opened || (current && !current()))
            return false;
        next.openInterrupt_ = nullptr;
        next.bypassDocumentCache_ = false;
        carryTextKnowledge(next);
        if (fast) {
            next.setChapters(contents_, graph_);
            next.externalChapters_ = externalChapters_;
            next.totalWords_ = totalWords_;
        } else {
            next.wordCounts(current);
            if (externalChapters_) {
                next.setChapters(contents_, graph_);
                next.externalChapters_ = true;
            }
        }
#ifdef KOBLAZE_CANCEL_CHECK
    } catch (const KoblazeRenderCancelled &) {
        koblazeSetSpineWindow(-1, -1);
        return false;
    }
#endif
    if (!adoptLayout(next, place, current))
        return false;
    if (resizeOnly && !retired_.empty()) {
        // The whole book of the old page size is laid out for the new one
        // in idle time. See prepareFullDocument().
        resized_ = std::move(retired_.back());
        retired_.pop_back();
        resized_->cache_.clear();
        if (resized_->source_ && resized_->source_->resources
            && resized_->source_->resources != source_->resources)
            resized_->source_->resources->clearDecoded();
        resized_->spareImage_ = {};
        resized_->damage_.clear();
        resizedKey_ = fullDocumentKey(settingsState());
    }
    return true;
}

bool EngineDocument::showSpineItems(int first, int last, QString *error)
{
    DiagnosticOperation turning("chapter-turn", engineCancellationRequested);
    EngineSlowdownScope slowdown;
    if (!source_ || !engine_)
        return false;
    // A position or link can name a spine item that the book does not have.
    // A negative first item loads the whole book.
    if (first >= 0 && (last < first || first >= spineItemCount_)) {
        if (error)
            *error = strings::get("error.saved_reading_position_no_longer_exists");
        return false;
    }
    if (adoptAhead(first, last)) {
        if (diagnosticsActive())
            diagnostic("engine-cache-reuse", { { "first_item", first }, { "last_item", last } },
                       false);
        // An explicit chapter jump starts at its first slice, even when
        // the retained document was left at the end of the chapter.
        return !slices() || sliceFirst_ == 0 || showSliceAt(0);
    }
    if (slicePages_ > 0 && windowFirst_ >= 0) {
        if (!openAhead(first, {}, last, error))
            return false;
        const qint64 loadMs = ahead_->windowLoadMs_;
        if (!adoptAhead(first, last))
            return false;
        windowLoadMs_ = loadMs;
        // A document that was kept in memory can be in a later slice.
        return !slices() || sliceFirst_ == 0 || showSliceAt(0);
    }
    ahead_.reset();
    const auto contents = contents_, graph = graph_;
    const auto externalChapters = externalChapters_;
    const auto words = totalWords_;
    const bool opened = openSource(source_, size_, windowSettings(first, last), error);
    if (opened) {
        setChapters(contents, graph);
        externalChapters_ = externalChapters;
        totalWords_ = words;
    }
    return opened;
}

const QVector<bool> &EngineDocument::nonLinearSpineItems() const
{
    // Even a chapter window has a DocFragment for each omitted spine item.
    // The manifest flag lets us skip entire hidden chapters without laying them out.
    auto &hidden = source_->nonLinearItems;
    if (hidden.isEmpty()) {
        auto *document = engine_->getDocument();
        const auto flag = document->getAttrNameIndex("NonLinear");
        auto *body = document->nodeFromXPath(U"/body");
        for (int i = 0; body && i < body->getChildCount(); ++i) {
            auto *fragment = body->getChildNode(i);
            if (fragment->isElement() && fragment->isNodeName("DocFragment"))
                hidden.append(fragment->hasAttribute(flag));
        }
    }
    return hidden;
}

int EngineDocument::adjacentSpineItem(int direction) const
{
    int item = direction > 0 ? windowLast_ + 1 : windowFirst_ - 1;
    if (item < 0 || item >= spineItemCount_)
        return -1;
    if (!hideNonlinearFragments_)
        return item;
    const auto &hidden = nonLinearSpineItems();
    while (item >= 0 && item < spineItemCount_ && hidden.value(item))
        item += direction;
    return item >= 0 && item < spineItemCount_ ? item : -1;
}

QPair<int, int> EngineDocument::neighbouringUnit(int item, int direction) const
{
    const quint64 identity = source_ ? source_->identity : 0;
    const qint64 budget = unitBudget();
    if (visitedSource_ != identity || visitedBudget_ != budget) {
        visitedUnits_.clear();
        visitedSource_ = identity;
        visitedBudget_ = budget;
    }
    if (windowFirst_ >= 0 && visitedUnits_.value(windowFirst_, -1) != windowLast_) {
        // An explicit jump can start a different group. Its actual range
        // supersedes overlapping ranges from the previous traversal.
        auto it = visitedUnits_.lowerBound(windowFirst_);
        if (it != visitedUnits_.begin() && std::prev(it).value() >= windowFirst_)
            --it;
        while (it != visitedUnits_.end() && it.key() <= windowLast_)
            it = visitedUnits_.erase(it);
        visitedUnits_.insert(windowFirst_, windowLast_);
    }
    if (direction > 0) {
        const auto found = visitedUnits_.constFind(item);
        if (found != visitedUnits_.cend())
            return { item, found.value() };
    } else {
        const auto &units = visitedUnits_;
        auto it = units.upperBound(item);
        if (it != units.cbegin() && (--it).value() == item)
            return { it.key(), item };
    }

    // Forward and backward grouping can choose different ranges of short
    // items. Keep the actual adjacent range when it is already available.
    if (ahead_ && (direction > 0 ? ahead_->windowFirst_ == item : ahead_->windowLast_ == item)
        && matchesAhead(ahead_->windowFirst_, ahead_->windowLast_))
        return { ahead_->windowFirst_, ahead_->windowLast_ };
    return direction > 0 ? unitFrom(item) : unitUntil(item);
}

// The turn into a unit opened ahead shows its place in the contents and in
// the chapter graph. Idle time builds both indexes, with the lists of the
// document on screen, so that the turn finds them.
void EngineDocument::prepareChapterIndexes(const EngineDocument &shown,
                                           const std::function<bool()> &current)
{
    setChapters(shown.contents_, shown.graph_);
    externalChapters_ = shown.externalChapters_;
    chapters();
    if (current && !current())
        return;
    chapterGraph();
}

void EngineDocument::prepareNextItem(const std::function<bool()> &current)
{
    if (slicePages_ <= 0 || windowFirst_ < 0)
        return;
    const int next = adjacentSpineItem(1);
    // In a spine item with slices, only in the last slice: a second
    // document takes memory, and the reader is far from the next unit
    // before that.
    if (next < 0 || (slices() && sliceEnd_ < spineItemText()))
        return;
    const auto unit = neighbouringUnit(next, 1);
    auto *prepared = openAhead(unit.first, current, unit.second);
    if (!prepared)
        return;
    const StopCheck check(current);
    prepared->sliceInterrupt_ = [&current] { return current && !current(); };
    try {
        // A kept unit can have been left in a later slice. The turn must
        // not wait for the layout of its first slice.
        if (prepared->slices() && prepared->sliceFirst_ != 0
            && (!prepared->showSliceAt(0) || (current && !current()))) {
            ahead_.reset();
            return;
        }
        prepared->sliceInterrupt_ = nullptr;
        if (current && !current())
            return;
        // The turn into this unit shows its first page and its place in
        // the contents. Both are made here, in idle time: the image with
        // the glyphs it needs, and the pages of the contents entries.
        prepared->go(0);
        prepared->image(prepared->page());
        prepared->prepareChapterIndexes(*this, current);
    } catch (const KoblazeRenderCancelled &) {
        koblazeSetSpineWindow(-1, -1);
        ahead_.reset();
    }
}

void EngineDocument::preparePreviousItem(const std::function<bool()> &current)
{
    if (slicePages_ <= 0 || windowFirst_ <= 0 || page() != 0 || (slices() && sliceFirst_ > 0)
        || (current && !current()))
        return;
    const int item = adjacentSpineItem(-1);
    if (item < 0)
        return;
    const auto unit = neighbouringUnit(item, -1);
    const int direction = emptyUnitDirection_;
    emptyUnitDirection_ = -1;
    auto *previous = openAhead(unit.first, current, unit.second);
    emptyUnitDirection_ = direction;
    if (!previous)
        return;
    const StopCheck check(current);
    previous->sliceInterrupt_ = [&current] { return current && !current(); };
    try {
        if (previous->slices() && previous->sliceEnd_ < previous->spineItemText()
            && !previous->showSliceAt(qMax(0, previous->spineItemText() - 1))) {
            ahead_.reset();
            return;
        }
        if (current && !current()) {
            ahead_.reset();
            return;
        }
        previous->go(qMax(0, previous->pages() - 1));
        previous->image(previous->page());
        previous->sliceInterrupt_ = nullptr;
        previous->prepareChapterIndexes(*this, current);
    } catch (const KoblazeRenderCancelled &) {
        koblazeSetSpineWindow(-1, -1);
        ahead_.reset();
    }
}

EngineDocument *EngineDocument::openAhead(int item, const std::function<bool()> &current, int last,
                                          QString *error)
{
    if (windowFirst_ < 0 || !source_ || !engine_ || item < 0 || item >= spineItemCount_)
        return nullptr;
    const auto unit = last >= item ? qMakePair(item, last) : unitFrom(item);
    if (matchesAhead(unit.first, unit.second))
        return ahead_.get();
    auto settings = windowSettings(unit.first, unit.second);
    settings.remove("position");
    // The document that was here stays in memory while there is room.
    keepUnit(std::move(ahead_), aheadSettings_, aheadSize_);
    // Following a previewed link can adopt the unit that supplied the preview.
    std::unique_ptr<EngineDocument> ahead;
    if (lookupUnit_.document && lookupUnit_.settings == settings && lookupUnit_.size == size_
        && lookupUnit_.document->userStyleSheet_ == userStyleSheet_
        && lookupUnit_.document->slicePages_ == slicePages_)
        ahead = std::move(lookupUnit_.document);
    lookupUnit_ = {};
    if (!ahead)
        ahead = loadUnit(unit.first, settings, current, error);
    if (!ahead)
        return nullptr;
    ahead_ = std::move(ahead);
    aheadItem_ = item;
    aheadSettings_ = settings;
    aheadSize_ = size_;
    return ahead_.get();
}

EngineDocument *EngineDocument::openLookupUnit(int item, const std::function<bool()> &current,
                                               int last, bool borrowAhead)
{
    if (item < 0 || item >= spineItemCount_ || (current && !current()))
        return nullptr;
    const auto unit = last >= item ? qMakePair(item, last) : unitFrom(item);
    auto settings = windowSettings(unit.first, unit.second);
    settings.remove("position");
    auto &document = lookupUnit_.document;
    if (document && lookupUnit_.settings == settings && lookupUnit_.size == size_
        && document->userStyleSheet_ == userStyleSheet_ && document->slicePages_ == slicePages_)
        return document.get();
    document.reset();
    document = loadUnit(unit.first, settings, current, nullptr);
#if __has_include(<koblaze.h>)
    // A lookup still needs its target when the engine has room for only one spare.
    if (!document && borrowAhead && ahead_ && ldomDocument::koblazeFreeDocumentSlots() < 3
        && (!current || current()) && openAhead(unit.first, current, unit.second))
        document = std::move(ahead_);
#endif
    lookupUnit_.settings = std::move(settings);
    lookupUnit_.size = size_;
    return document.get();
}

std::unique_ptr<EngineDocument> EngineDocument::loadUnit(int first, const QJsonObject &settings,
                                                         const std::function<bool()> &current,
                                                         QString *error)
{
    auto document = takeKept(first, settings);
    if (!document) {
        DiagnosticOperation load("chapter-load", [&current] {
            return (current && !current()) || engineCancellationRequested();
        });
        document = openSide(settings, current, error);
        if (!document && !kept_.empty() && (!current || current())) {
            // The kept documents must never cost the reader a chapter:
            // without them the engine has room for this one.
            kept_.clear();
            if (error)
                error->clear();
            document = openSide(settings, current, error);
        }
    }
    return document;
}

std::unique_ptr<EngineDocument> EngineDocument::openSide(const QJsonObject &settings,
                                                         const std::function<bool()> &current,
                                                         QString *error)
{
    auto side = std::make_unique<EngineDocument>(fonts_);
    // What the host gave this document and a saved state does not hold.
    side->slicePages_ = slicePages_;
    side->userStyleSheet_ = userStyleSheet_;
    side->cacheDirectory_ = cacheDirectory_;
    side->cacheFingerprint_ = cacheFingerprint_;
    side->cachePolicy_ = cachePolicy_;
    side->cacheBytes_ = cacheBytes_;
    side->emptyUnitDirection_ = emptyUnitDirection_;
    // A tap must not wait for this work. The load and the style pass ask
    // the check, the layout asks the interrupt. A stopped document is
    // dropped, and the next call starts again.
    const StopCheck check(current);
    side->openInterrupt_ = [&check] { return check.requested(); };
    try {
        if (!side->openSource(source_, size_, settings, error))
            return nullptr;
    } catch (const KoblazeRenderCancelled &) {
        koblazeSetSpineWindow(-1, -1);
        return nullptr;
    }
    side->openInterrupt_ = nullptr;
    return side;
}

namespace {
constexpr int estimateShare = 15;
} // namespace

void LayoutProgress::setEstimateProgress(int measured, int items)
{
    // Estimate work can resume after the build has passed it: the progress
    // only goes forward until resetLayoutProgress().
    if (items <= 0)
        return;
    if (measured >= items)
        estimateComplete_ = true;
    const int done = estimateShare * qBound(0, measured, items) / items;
    int seen = percent_.load();
    while (done > seen && !percent_.compare_exchange_weak(seen, done)) { }
}

void LayoutProgress::setBuildProgress(int percent)
{
    // The build only goes forward; each slice of pages counts from zero.
    const int done = estimateShare + (100 - estimateShare) * qBound(0, percent, 100) / 100;
    int seen = percent_.load();
    while (done > seen && !percent_.compare_exchange_weak(seen, done)) { }
}

#if __has_include(<koblaze.h>) && defined(KOBLAZE_CANCEL_CHECK)
namespace {
// QThread::create() came with Qt 5.10; Kobo firmware 4 has Qt 5.2.
class BuildThread : public QThread
{
public:
    explicit BuildThread(std::function<void()> body) : body(std::move(body)) { }

protected:
    void run() override { body(); }

private:
    std::function<void()> body;
};
} // namespace

struct EngineDocument::FullBuild
{
    // Who has the engine: the build while Running, the caller of run()
    // otherwise. Done is the end of the build, with or without a document.
    enum class State { Parked, Running, Done };

    QMutex mutex;
    QWaitCondition changed;
    State state = State::Parked;
    std::atomic_bool abandoned{ false };
    std::atomic_bool memoryExceeded{ false };
    WholeBookMemoryBudget memoryBudget;
    qint64 startRssKib = -1;
    QElapsedTimer memoryCheckTimer;
    // A test's memory provider is asked at every check, not every 100 ms.
    bool sampleEveryCheck = false;
    // "Still current" of the job that lets the build run. False parks it.
    std::function<bool()> current;
    std::unique_ptr<EngineDocument> document;
    QString key;
    QSize size;
    QVector<ChapterLink> contents, graph;
    // The build lays out a whole book that was shown before, for another
    // page size.
    bool resize = false;
    int parks = 0;
    QThread *thread = nullptr;
    QString failure;
    std::unique_ptr<ResourceCache::GrowthPause> growthPause;

    // Kobo's Qt 5.2 leaves a default QElapsedTimer uninitialized, and
    // isValid() could then skip the first memory check.
    FullBuild() { memoryCheckTimer.invalidate(); }

    ~FullBuild()
    {
        if (!thread)
            return;
        mainthread::blocking("whole-book-build-end");
        {
            // The build unwinds on its own thread, with the engine.
            QMutexLocker lock(&mutex);
            abandoned = true;
            if (state == State::Parked) {
                state = State::Running;
                changed.wakeAll();
            }
            while (state != State::Done)
                changed.wait(&mutex);
        }
        thread->wait();
        delete thread;
    }

    // Lets the build run until it parks or ends. Called by the thread that
    // owns the engine otherwise; it does not touch the engine meanwhile.
    State run(const std::function<bool()> &stillCurrent)
    {
        mainthread::blocking("whole-book-build");
        QMutexLocker lock(&mutex);
        if (state == State::Done)
            return state;
        current = stillCurrent;
        state = State::Running;
        changed.wakeAll();
        while (state == State::Running)
            changed.wait(&mutex);
        current = nullptr;
        return state;
    }

    // For the places where the engine can wait but cannot stop.
    static void pausePoint(void *context) { static_cast<FullBuild *>(context)->wanted(); }

    // The stop check of the build, on its thread. It parks the build while
    // other work has the engine, and is false only for a build that was
    // given up.
    bool wanted()
    {
        if (abandoned.load(std::memory_order_relaxed))
            return false;
        // A build over its memory budget stops, but it still parks for other
        // work where the engine can wait and cannot stop.
        if (!memoryExceeded.load(std::memory_order_relaxed)
            && (memoryBudget.minAvailableKib >= 0 || memoryBudget.maxGrowthKib >= 0)) {
            if (!memoryCheckTimer.isValid() || memoryCheckTimer.elapsed() >= 100
                || sampleEveryCheck) {
                memoryCheckTimer.start();
                if (wholeBookMemoryExceeded(memoryBudget, currentMemorySample(), startRssKib))
                    memoryExceeded.store(true, std::memory_order_relaxed);
            }
        }
        QMutexLocker lock(&mutex);
        if (abandoned)
            return false;
        if (!current || current())
            return !memoryExceeded.load(std::memory_order_relaxed);
        // What the engine keeps for the document in work, outside that
        // document: the stop check, the quote levels of the languages and
        // the cache of parsed books. A chapter that has the engine meanwhile
        // must not write to that cache.
        const auto mainLanguage = TextLangMan::getMainLang();
        const auto levels = TextLangMan::koblazeQuoteLevels();
        const int fontWeight = LVRendGetBaseFontWeight();
        const float opticalSize = LVRendGetFontOpticalSize();
        const bool pairKerning = koblazePairKerning();
        const bool wordWidths = koblazeWordWidths();
        const bool wordPairs = koblazeWordPairs();
        const bool plainJoiner = koblazePlainJoiner();
#  ifdef KOBLAZE_DOCUMENT_FONT_DATA
        const auto fontSource = documentFontSource;
#  endif
        StopCheck::suspend();
        // The scopes that this build has open say nothing about the work
        // that has the engine meanwhile.
        int noCancel = 0, parserCanStop = 0;
        koblazeSwapCancelScopes(&noCancel, &parserCanStop);
        koblazeSetPausePoint(nullptr, nullptr);
        ldomDocCache::koblazeSuspend(true);
        ++parks;
        state = State::Parked;
        changed.wakeAll();
        while (state != State::Running)
            changed.wait(&mutex);
#  ifdef KOBLAZE_DOCUMENT_FONT_DATA
        // A different book can use the engine while this one is parked.
        // Its font files can have the same names and sizes as this book's.
        useDocumentFontSource(fontSource);
#  endif
        ldomDocCache::koblazeSuspend(false);
        koblazeSwapCancelScopes(&noCancel, &parserCanStop);
        TextLangMan::setMainLang(mainLanguage);
        TextLangMan::koblazeSetQuoteLevels(levels);
        LVRendSetBaseFontWeight(fontWeight);
        LVRendSetFontOpticalSize(opticalSize);
        koblazeSetPairKerning(pairKerning);
        koblazeSetWordWidths(wordWidths);
        koblazeSetWordPairs(wordPairs);
        koblazeSetPlainJoiner(plainJoiner);
        koblazeSetSpineWindow(-1, -1);
        koblazeSetPausePoint(&FullBuild::pausePoint, this);
        StopCheck::resume();
        return !abandoned && !memoryExceeded.load(std::memory_order_relaxed);
    }

    void finish(std::unique_ptr<EngineDocument> result)
    {
        QMutexLocker lock(&mutex);
        document = std::move(result);
        state = State::Done;
        changed.wakeAll();
    }
};
#endif

void EngineDocument::retire(std::unique_ptr<EngineDocument> old)
{
    if (!old)
        return;
    // A parked worker must unwind before the next layout uses the engine.
    // A result waiting for publication can write its cache on destruction.
    // Keep that document with the others until the reader is idle.
    if (old->building_ && old->building_->state == FullBuild::State::Done
        && old->building_->document)
        retired_.push_back(std::move(old->building_->document));
    old->building_.reset();
    for (auto &document : old->retired_)
        retired_.push_back(std::move(document));
    old->retired_.clear();
    retired_.push_back(std::move(old));
}

bool EngineDocument::fullDocumentReady() const
{
    return full_ && fullSize_ == size_ && fullKey_ == fullDocumentKey(settingsState());
}

void EngineDocument::discardStaleBuilds(const QString &key)
{
    if (full_ && (key != fullKey_ || size_ != fullSize_))
        full_.reset();
    if (building_ && (key != building_->key || size_ != building_->size))
        building_.reset();
    // The key includes the viewport following the last resize.
    if (resized_ && key != resizedKey_)
        resized_.reset();
}

bool EngineDocument::makeRoomForBuild(bool starting)
{
    // Package parsing needs temporary documents even after a pause. Each
    // document needs its own slot in the engine's 16-entry node table.
    constexpr int reserve = 3;
    if (starting || ldomDocument::koblazeFreeDocumentSlots() < reserve) {
        lookupUnit_ = {};
        kept_.clear();
    }
    return ldomDocument::koblazeFreeDocumentSlots() >= reserve;
}

bool EngineDocument::prepareMatchingSpread()
{
    if (full_ && normalizeBodyFontSize_ && bodyFontSize_ != full_->bodyFontSize_)
        return false;
    if (columns_ != 2)
        return true;
    if (!full_)
        return false;
    // A decorative column can borrow a nearby bookmark. Check that go()
    // saved a passage on the requested spread's first column.
    const auto place = position();
    const auto anchor = engine_->getDocument()->createXPointer(cre(place));
    const int screen = page();
    if (!hasLayout(anchor)
        || engine_->getPageList()->FindNearestPage(anchor.toPoint().y, 0)
                != engine_->firstColumn(screen)
        || !full_->goTo(place, noteReference_))
        return false;
    auto &whole = *full_->engine_;
    const int spread = full_->page();
    if (whole.getCurPage(true) != whole.firstColumn(spread)
        || whole.columnCount(spread) != engine_->columnCount(screen))
        return false;
    // Publisher CSS can change the rest of the spread even when its first
    // column agrees. Both images are cached for the frame that wins.
    const auto requested = image(screen);
    return !requested.isNull() && requested == full_->image(spread);
}

int EngineDocument::preparedSpreadTurn(int direction, bool *continues) const
{
    if (continues)
        *continues = true;
    if ((direction != 1 && direction != -1) || !full_)
        return -1;
    // A bounded window can miss the dominant text size. Keep its page
    // breaks until the next chapter, whose first page is already indexed.
    if (normalizeBodyFontSize_ && bodyFontSize_ != full_->bodyFontSize_) {
        int target = -1;
        if (direction == 1 && page() == pages() - 1 && (!slices() || sliceEnd_ >= spineItemText())
            && fullDocumentReady()) {
            const int item = adjacentSpineItem(1);
            if (item >= 0)
                target = full_->source_->pageEstimate.wholeStarts.value(item, -1);
            if (target >= full_->pages())
                target = -1;
            // The index gives a screen number. Its first column must not
            // contain the end of the chapter that was just read.
            if (target >= 0 && columns_ == 2) {
                auto &whole = *full_->engine_;
                auto *root = whole.getDocument()->nodeFromXPath(U"/body");
                auto *fragment =
                        root && item < root->getChildCount() ? root->getChildNode(item) : nullptr;
                if (!fragment || !fragment->isNodeName("DocFragment")
                    || whole.placedColumn(ldomXPointer(fragment, 0)) != whole.firstColumn(target))
                    target = -1;
            }
            // The chapter boundary can point to an in-page note. A turn
            // from linear text must land on the next visible screen.
            if (target >= 0 && hideNonlinearFragments_ && engine_->getPageFlow(page()) == 0) {
                while (target < full_->pages() && full_->engine_->getPageFlow(target) != 0)
                    ++target;
                if (target == full_->pages())
                    target = -1;
            }
        }
        if (continues)
            *continues = target >= 0;
        return target;
    }
    if (columns_ != 2 || !fullDocumentReady())
        return -1;
    const int screen = page();
    const int first = engine_->firstColumn(screen);
    const int edge = direction < 0 ? first : first + engine_->columnCount(screen) - 1;
    auto anchor = engine_->getPageBookmark(edge, true, true);
    if (anchor.isNull())
        return -1;
    auto &whole = *full_->engine_;
    const auto pointer = whole.getDocument()->createXPointer(anchor.toString());
    if (!hasLayout(pointer) || !full_->hasPageAt(position()))
        return -1;
    // On a column containing only decoration, the bookmark can point to
    // nearby text. Keep the distance from that text to the displayed column.
    const int offset = edge - engine_->getBookmarkPage(anchor, true);
    const int physical = whole.getBookmarkPage(pointer, true) + offset;
    if (physical < 0 || physical >= whole.getPageList()->length())
        return -1;
    const int spread = whole.screenOfColumn(physical);
    const int firstInSpread = whole.firstColumn(spread);
    // The whole book pairs columns from the start of the book, a chapter
    // from its own start. The turn continues the text exactly only when the
    // column on the edge also ends its whole-book screen.
    const bool exact = direction < 0 ? physical == firstInSpread
                                     : physical + 1 == firstInSpread + whole.columnCount(spread);
    if (continues)
        *continues = exact;
    return exact ? full_->turnTarget(spread, direction) : -1;
}

void EngineDocument::prepareFullDocumentTurn(const std::function<bool()> &current)
{
    const auto stopped = [&current] { return current && !current(); };
    if (!fullDocumentReady() || stopped())
        return;
    auto &whole = *full_;
    // adoptLayout() keeps the place on screen. A document that is there
    // already does not move at the turn.
    const auto place = position();
    if (stopped())
        return;
    if ((whole.position() != place || whole.noteReference_ != noteReference_)
        && (!whole.hasPageAt(place) || !whole.goTo(place, noteReference_)))
        return;
    if (stopped())
        return;
    // The page that the forward turn shows in the whole book. image()
    // keeps it, because it is next to the page of `place`. A turn with
    // shifted column pairs does not switch, and gets nothing.
    bool continues;
    const int spread = preparedSpreadTurn(1, &continues);
    const int target = spread >= 0 ? spread : whole.turnTarget(whole.page(), 1);
    if (continues && target != whole.page()) {
        if (stopped())
            return;
        const auto next = whole.image(target);
        if (stopped())
            return;
        const auto shown = cache_.value(page());
        auto &damage = whole.adoptionDamage_;
        if (!next.isNull() && !shown.isNull() && !stopped()
            && (damage.from != shown.cacheKey() || damage.to != next.cacheKey())) {
            damage.rect = render::imageDamage(shown, next);
            damage.from = shown.cacheKey();
            damage.to = next.cacheKey();
        }
    }
    if (stopped())
        return;
    // The lists that setChapterMode() gives the document, so that the
    // turn finds their pages ready.
    if (externalChapters_) {
        whole.setChapters(contents_, graph_);
        whole.externalChapters_ = true;
    }
    if (stopped())
        return;
#ifdef KOBLAZE_CANCEL_CHECK
    // The chapter lists may have changed while the build was parked.
    const StopCheck check(current);
    try {
#endif
        whole.chapters();
        if (stopped())
            return;
        whole.chapterGraph();
#ifdef KOBLAZE_CANCEL_CHECK
    } catch (const KoblazeRenderCancelled &) {
        // A later turn can use any index that finished.
    }
#endif
}

bool EngineDocument::fullDocumentStarted() const
{
    if (fullDocumentReady())
        return true;
    return building_ && building_->size == size_
            && building_->key == fullDocumentKey(settingsState());
}

bool EngineDocument::hasParsedCopy() const
{
    if (cacheDirectory_.isEmpty() || cacheFingerprint_.isEmpty())
        return false;
    // A parsed cache for another policy cannot supply this layout.
    const QString name = documentCacheName(cacheFingerprint_);
    const auto stem = name.size() > 25 ? name.left(12) + '-' + name.right(12) : name;
    const auto current = stem + '.'
            + QStringLiteral("%1").arg(parsedBookChecksum(parserFormat()), 8, 16, QChar('0'))
            + QStringLiteral(".*.cr3");
    const QStringList filters{ current, current + ".keep" };
    return !QDir(cacheDirectory_).entryList(filters, QDir::Files).isEmpty();
}

bool EngineDocument::wholeBookCached()
{
    if (slicePages_ <= 0 || windowFirst_ < 0 || !source_ || source_->parent || !engine_)
        return false;
    // Each page asks. Look at the folder once per appearance.
    const auto key = fullDocumentKey(settingsState());
    if (key != cachedCopyKey_) {
        cachedCopyKey_ = key;
        cachedCopy_ = hasParsedCopy();
    }
    return cachedCopy_;
}

Engine::FullDocument EngineDocument::prepareFullDocument(const std::function<bool()> &current,
                                                         bool cachedOnly)
{
    return prepareFullDocumentWith(current, cachedOnly, [](QThread *thread) { thread->start(); });
}

Engine::FullDocument EngineDocument::prepareFullDocumentWith(const std::function<bool()> &current,
                                                             bool cachedOnly,
                                                             void (*start)(QThread *))
{
    if (slicePages_ <= 0 || windowFirst_ < 0 || !source_ || source_->parent || !engine_)
        return FullDocument::None;
    const auto key = fullDocumentKey(settingsState());
    discardStaleBuilds(key);
    if (full_)
        return FullDocument::Ready;
    if (key == fullFailed_)
        return FullDocument::None;
    if (current && !current())
        return FullDocument::Stopped;
    // A turn may have interrupted publication after the worker finished.
    // Accepting the matching result needs neither a disk entry nor free slots.
    if (building_ && building_->state == FullBuild::State::Done)
        return finishFullBuild(key);
    if (cachedOnly && !resized_ && (key == fullUncached_ || !hasParsedCopy())) {
        fullUncached_ = key;
        return FullDocument::None;
    }
    if (!building_) {
        if (!startFullBuild(key, start))
            return FullDocument::None;
    } else if (!makeRoomForBuild(false)) {
        return FullDocument::None;
    }
    if (building_->run(current) != FullBuild::State::Done)
        return FullDocument::Stopped;
    if (current && !current()) {
        // The build no longer needs to keep the reader's image cache small.
        building_->growthPause.reset();
        return FullDocument::Stopped;
    }
    return finishFullBuild(key);
}

bool EngineDocument::startFullBuild(const QString &key, void (*start)(QThread *))
{
    // Every new build, also one for a changed appearance, checks first
    // that the whole book fits in memory. A kept layout is checked
    // while it is laid out again.
    if (!resized_) {
        qint64 totalSpineBytes = 0;
        for (const qint64 bytes : spineBytes())
            totalSpineBytes += bytes;
        WholeBookMemoryBudget budget;
        if (!wholeBookFitsMemory(totalSpineBytes, source_->resources.get(), &budget)) {
            fullFailed_ = key;
            fullMemoryLimited_ = true;
            diagnostic("whole-book-failed",
                       { { "step", "build" },
                         { "reason", QStringLiteral("memory-limit") },
                         { "spine_bytes", double(totalSpineBytes) },
                         { "max_spine_bytes", double(budget.maxSpineBytes) } },
                       DiagnosticSeverity::Warning);
            return false;
        }
    }
    if (!makeRoomForBuild(true))
        return false;
    auto saved = state();
    // The page to show is resolved at adoption. The reader can turn
    // several pages while this layout is still being built.
    saved.remove("position");
    saved.remove("page_estimate");
    saved["koblaze_first_spine_item"] = -1;
    saved["koblaze_last_spine_item"] = -1;
    auto build = std::make_shared<FullBuild>();
    build->key = key;
    {
        const auto memory = currentMemorySample();
        build->memoryBudget = wholeBookMemoryBudget(memory.totalKib, memory.availableKib);
        build->startRssKib = memory.rssKib;
        build->sampleEveryCheck = hasCustomMemorySampleProvider();
    }
    // The pages read meanwhile keep no new decoded images.
    if (source_->resources)
        build->growthPause.reset(new ResourceCache::GrowthPause(*source_->resources));
    // A new appearance tries again after a failed build.
    fullFailed_.clear();
    fullMemoryLimited_ = false;
    progress->setBuildProgress(0);
    build->size = size_;
    if (externalChapters_) {
        build->contents = contents_;
        build->graph = graph_;
    }
    // What the build reads is copied here: this document goes on with
    // other work between the runs of the build.
    // The whole book of another page size is laid out again. It is
    // not opened again, and it keeps its old layout as the alternate
    // layout, so that a return to the old page size lays out nothing.
    const bool resize = resized_ != nullptr;
    build->resize = resize;
    auto next = std::make_shared<std::unique_ptr<EngineDocument>>(
            resize ? std::move(resized_) : std::make_unique<EngineDocument>(fonts_));
    if (!resize) {
        (*next)->slicePages_ = 0;
        (*next)->userStyleSheet_ = userStyleSheet_;
        (*next)->cacheDirectory_ = cacheDirectory_;
        (*next)->cacheFingerprint_ = cacheFingerprint_;
        (*next)->cachePolicy_ = cachePolicy_;
        (*next)->cacheBytes_ = cacheBytes_;
    }
    const auto source = source_;
    const auto size = size_;
    auto *state = build.get();
    const auto bookProgress = progress;
    build->thread = new BuildThread([state, next, source, saved, size, bookProgress, resize] {
        {
            // The first run of the build starts it.
            QMutexLocker lock(&state->mutex);
            while (state->state != FullBuild::State::Running)
                state->changed.wait(&state->mutex);
        }
        auto document = std::move(*next);
        bool opened = false;
        QString error;
        if (!state->abandoned) {
            const std::function<bool()> wanted = [state] { return state->wanted(); };
            document->openInterrupt_ = [state] { return !state->wanted(); };
            if (!resize)
                document->openingBook_ = source->book;
            koblazeSetPausePoint(&FullBuild::pausePoint, state);
            try {
                const StopCheck check(wanted);
                const OpeningProgress progress = [bookProgress](OpeningStage stage, int percent) {
                    bookProgress->setBuildProgress(engineProgressPercent(stage, percent) * 99
                                                   / 100);
                };
                if (resize) {
                    // The layout asks this check, as the layout of an
                    // opening asks openInterrupt_: it parks the build
                    // and stops one that was given up. The check of the
                    // reader's jobs is set again when the document is
                    // shown.
                    document->interrupt_ = [state] { return !state->wanted(); };
                    opened = document->applyAppearance(appearance::Patch(QJsonObject{}), size,
                                                       progress);
                    document->interrupt_ = nullptr;
                } else {
                    opened = source->resources
                            ? document->openResources(source->resources->forPagination(),
                                                      source->sizes, size, saved, &error, progress)
                            : document->open(source->bytes, size, saved, &error, progress);
                }
                if (opened && document->pages() > 0) {
                    bookProgress->setBuildProgress(99);
                    document->wordCounts(wanted);
                    // Word counts use the EPUB contents. Resolve native destinations
                    // here too, where a turn can park the build and resume it in place.
                    // The caller supplies the latest lists when the build finishes.
                    if (!state->contents.isEmpty())
                        document->chapterIndex(document->contentsIndex_, state->contents, false);
                    if (!state->graph.isEmpty())
                        document->chapterIndex(document->graphIndex_, state->graph, false);
                    // The record for the next opening needs them. The
                    // page turn that shows this document must not.
                    document->findWholeBookStarts(wanted);
                }
            } catch (const KoblazeRenderCancelled &) {
                koblazeSetSpineWindow(-1, -1);
                opened = false;
            } catch (...) {
                opened = false;
            }
            koblazeSetPausePoint(nullptr, nullptr);
            document->openInterrupt_ = nullptr;
        }
        // The word counts and chapter starts stop early, without an
        // error, when the memory check gives the build up.
        const bool usable =
                opened && !state->abandoned && !state->memoryExceeded && document->pages() > 0;
        // Why a build that was not given up has no book, for the log.
        if (!usable && !state->abandoned)
            state->failure = state->memoryExceeded ? QStringLiteral("memory-limit")
                    : !opened ? (error.isEmpty() ? QStringLiteral("open") : error)
                              : QStringLiteral("no-pages");
        if (!usable) {
            // A build that stopped half-way leaves no half book in the
            // cache file: writing it would hold up the work that gave
            // the build up, and nothing could use it. A book parsed
            // here marks its new cache file dirty. A book opened from
            // the cache keeps the file as it is: its parsed book is
            // whole, and a layout that does not match is made again
            // when the file is next opened. A write that started
            // meanwhile has marked the file dirty already.
            if (document->engine_ && document->engine_->getDocument()) {
                auto *book = document->engine_->getDocument();
                // A whole book that was shown before keeps its file as
                // it is too.
                if (resize || document->openedFromCache())
                    book->setCacheFileStale(false);
                else
                    book->invalidateCacheFile();
            }
            document.reset();
        }
        state->finish(std::move(document));
    });
    build->thread->setStackSize(engineThreadStackBytes);
    start(build->thread);
    // The build waits for run() before it can exit. If Qt could not start
    // it, nobody will signal completion to run() or the destructor.
    if (!build->thread->isRunning()) {
        build->finish(nullptr);
        fullFailed_ = key;
        diagnostic("whole-book-failed", { { "step", "build" }, { "reason", "thread-unavailable" } },
                   DiagnosticSeverity::Warning);
        return false;
    }
    building_ = std::move(build);
    return true;
}

Engine::FullDocument EngineDocument::finishFullBuild(const QString &key)
{
    auto next = std::move(building_->document);
    const int parks = building_->parks;
    const auto failure = building_->failure;
    const bool resize = building_->resize;
    building_.reset();
    // The kept whole book could not be laid out again. The next idle moment
    // builds the whole book from the start, unless memory ran short.
    if (!next && resize && failure != QLatin1String("memory-limit"))
        return FullDocument::Stopped;
    // Decoded images that the reader kept give way: drop them and build once
    // more at the next idle moment.
    if (!next && failure == QLatin1String("memory-limit") && memoryRetried_ != key
        && source_->resources && source_->resources->decodedBytes() > 0) {
        memoryRetried_ = key;
        const qint64 freed = source_->resources->purgeDecoded(-1);
        diagnostic(
                "whole-book-retry",
                { { "reason", QStringLiteral("memory-limit") }, { "freed_bytes", double(freed) } },
                DiagnosticSeverity::Activity);
        return FullDocument::Stopped;
    }
    if (!next) {
        fullFailed_ = key;
        fullMemoryLimited_ = failure == QLatin1String("memory-limit");
        // The chapter path read this book, so a whole book that does not
        // open is a fault to look into.
        diagnostic("whole-book-failed", { { "step", "build" }, { "reason", failure } },
                   DiagnosticSeverity::Warning);
        return FullDocument::None;
    }
    if (diagnosticsActive())
        diagnostic("full-document-ready",
                   { { "pages", next->pages() },
                     { "from_cache", next->openedFromCache() },
                     { "layout_reused",
                       !resize && next->openingTimes_.value("model_layout_reused").toBool() },
                     { "parks", parks } },
                   false);
    if (externalChapters_)
        next->setChapters(contents_, graph_);
    carryBoundaries(*next);
    if (!next->source_->wholeBodyFont.isEmpty())
        source_->wholeBodyFont = next->source_->wholeBodyFont;
    full_ = std::move(next);
    fullKey_ = key;
    fullSize_ = size_;
    // The whole book has the real pages of every spine item. Chapter mode
    // counts with them now, so the page fields show the exact count before
    // the next turn shows the whole book.
    {
        const auto settings = settingsState();
        PageEstimateRecord whole;
        if (PageEstimateRecord::fromJson(full_->wholeBookEstimateRecord(settings), &whole)
            && whole.spineItems == spineItemCount_ && whole.layout == estimateKey(settings))
            pageMap().restore(whole.read, whole.wholeSpreads);
    }
    // Ready: the next turn shows it.
    progress->setBuildProgress(100);
    return FullDocument::Ready;
}

void EngineDocument::keepUnit(std::unique_ptr<EngineDocument> document, const QJsonObject &settings,
                              QSize size)
{
    // About six times this in memory on a 64-bit desktop.
    static constexpr qint64 keptUnitBytes = 6 * 1024 * 1024;
    // The engine has room for 16 documents at a time
    // (MAX_DOCUMENT_INSTANCE_COUNT). The document on screen, the one
    // opened ahead, a preview and the short-lived documents of a load
    // need theirs.
    static constexpr int keptUnitCount = 4;
    if (!document || !source_ || document->windowFirst_ < 0)
        return;
    const int first = document->windowFirst_, last = document->windowLast_;
    // Only a document for the page of this one can be shown later.
    auto current = windowSettings(first, last);
    current.remove("position");
    if (settings != current || size != size_ || document->userStyleSheet_ != userStyleSheet_
        || document->slicePages_ != slicePages_)
        return;
    const auto &bytes = spineBytes();
    KeptUnit unit;
    unit.first = first;
    unit.settings = settings;
    unit.size = size;
    for (int item = first; item <= last && item < bytes.size(); ++item)
        unit.bytes += bytes[item];
    document->cache_.clear();
    document->spareImage_ = {};
    document->damage_.clear();
    unit.document = std::move(document);
    for (auto it = kept_.begin(); it != kept_.end();) {
        if (it->first == first)
            it = kept_.erase(it);
        else
            ++it;
    }
    kept_.push_back(std::move(unit));
    qint64 total = 0;
    for (const auto &entry : kept_)
        total += entry.bytes;
    while ((total > keptUnitBytes || int(kept_.size()) > keptUnitCount) && !kept_.empty()) {
        auto farthest = kept_.begin();
        for (auto it = kept_.begin(); it != kept_.end(); ++it) {
            if (qAbs(it->first - windowFirst_) > qAbs(farthest->first - windowFirst_))
                farthest = it;
        }
        total -= farthest->bytes;
        kept_.erase(farthest);
    }
}

std::unique_ptr<EngineDocument> EngineDocument::takeKept(int first, const QJsonObject &settings)
{
    for (auto it = kept_.begin(); it != kept_.end(); ++it) {
        if (it->first != first)
            continue;
        auto document = std::move(it->document);
        const bool usable = it->settings == settings && it->size == size_
                && document->userStyleSheet_ == userStyleSheet_
                && document->slicePages_ == slicePages_;
        kept_.erase(it);
        return usable ? std::move(document) : nullptr;
    }
    return nullptr;
}

void EngineDocument::dropSideDocuments()
{
    lookupUnit_ = {};
    building_.reset();
    full_.reset();
    resized_.reset();
    ahead_.reset();
    kept_.clear();
}

bool EngineDocument::matchesAhead(int first, int last) const
{
    if (!ahead_ || aheadItem_ != first || size_ != aheadSize_
        || ahead_->userStyleSheet_ != userStyleSheet_ || ahead_->slicePages_ != slicePages_)
        return false;
    // The settings hold the unit: another range does not match.
    auto settings = windowSettings(first, last);
    settings.remove("position");
    return settings == aheadSettings_;
}

bool EngineDocument::adoptAhead(int first, int last)
{
    if (!matchesAhead(first, last))
        return false;
    lookupUnit_ = {};
    auto next = std::move(ahead_);
    next->setChapters(contents_, graph_);
    next->externalChapters_ = externalChapters_;
    next->totalWords_ = totalWords_;
    next->interrupt_ = interrupt_;
    next->nativeLocation_ = nativeLocation_;
    next->emptyUnitDirection_ = emptyUnitDirection_;
    next->lastTurn_ = 0;
    // The reader did not wait for this spine item.
    next->windowLoadMs_ = 0;
    // Move the departed unit into the same spare slot. Neither document
    // owns another neighbour, so repeated crossings cannot grow a chain.
    const int oldItem = windowFirst_;
    auto oldSettings = windowSettings(windowFirst_, windowLast_);
    oldSettings.remove("position");
    const auto oldSize = size_;
    auto old = std::make_unique<EngineDocument>(fonts_);
    *old = std::move(*this);
    *this = std::move(*next);
    // The whole-book build follows the document that is shown.
    building_ = std::move(old->building_);
    full_ = std::move(old->full_);
    fullKey_ = std::move(old->fullKey_);
    fullFailed_ = std::move(old->fullFailed_);
    fullMemoryLimited_ = old->fullMemoryLimited_;
    memoryRetried_ = std::move(old->memoryRetried_);
    fullUncached_ = std::move(old->fullUncached_);
    cachedCopyKey_ = std::move(old->cachedCopyKey_);
    cachedCopy_ = old->cachedCopy_;
    fullSize_ = old->fullSize_;
    resized_ = std::move(old->resized_);
    resizedKey_ = std::move(old->resizedKey_);
    // Idle cleanup runs on the displayed document after a chapter turn.
    retired_ = std::move(old->retired_);
    kept_ = std::move(old->kept_);
    visitedUnits_ = std::move(old->visitedUnits_);
    visitedSource_ = old->visitedSource_;
    visitedBudget_ = old->visitedBudget_;
    ahead_ = std::move(old);
    aheadItem_ = oldItem;
    aheadSettings_ = std::move(oldSettings);
    aheadSize_ = oldSize;
    return true;
}

bool EngineDocument::showNextUnit()
{
    DiagnosticOperation turning("chapter-turn", engineCancellationRequested);
    EngineSlowdownScope slowdown;
    const int last = windowLast_;
    const int item = adjacentSpineItem(1);
    if (item < 0)
        return false;
    const auto unit = neighbouringUnit(item, 1);
    if (!showSpineItems(unit.first, unit.second))
        return false;
    // The rest of the book has no pages. The window then holds the spine
    // item that was shown too: stay on its last page.
    if (windowFirst_ <= last) {
        go(pages() - 1);
        return false;
    }
    // A retained unit can have been left in a later slice.
    return !slices() || sliceFirst_ == 0 || showSliceAt(0);
}

bool EngineDocument::showPreviousUnit()
{
    DiagnosticOperation turning("chapter-turn", engineCancellationRequested);
    EngineSlowdownScope slowdown;
    const int first = windowFirst_;
    const int item = adjacentSpineItem(-1);
    if (item < 0)
        return false;
    const auto unit = neighbouringUnit(item, -1);
    emptyUnitDirection_ = -1;
    // A backward page turn can use the retained last slice directly.
    const bool shown =
            adoptAhead(unit.first, unit.second) || showSpineItems(unit.first, unit.second);
    emptyUnitDirection_ = 1;
    if (!shown)
        return false;
    // The book has no pages before this unit. The window then holds the
    // spine item that was shown too: stay on its first page.
    if (windowLast_ >= first) {
        if (!slices() || sliceFirst_ == 0 || showSliceAt(0))
            go(0);
        return false;
    }
    // A spine item with slices opens with its first slice. Its last page
    // is in its last slice.
    if (slices()) {
        const int text = spineItemText();
        if (sliceEnd_ < text && !showSliceAt(qMax(0, text - 1)))
            return false;
    }
    return true;
}

bool EngineDocument::turnInWindow(int delta)
{
    if (!engine_ || !delta)
        return false;
    // The moves of the turn itself forget the direction. It comes back at the
    // end of the turn.
    lastTurn_ = delta;
    const QScopedValueRollback<int> turned(lastTurn_);
    // On the extra pages after the end of a slice, the next slice is due.
    // prepareAhead() usually did this already.
    if (delta > 0
        && (pastSliceEnd()
            || (slices() && !sliceCut_ && visiblePages_ > 0 && page() + 1 == visiblePages_))
        && !enterNextSlice())
        return false;
    // The last page that has a layout stops where the layout stops, so it
    // is not a whole page while the slice continues. A turn can land there
    // with one extra page only, or when it passes hidden pages: lay out the
    // next slice first.
    const int target = turnTarget(page(), delta);
    const bool nextSlice = delta > 0 && slices() && visiblePages_ > 0 && sliceEnd_ < spineItemText()
            && target >= visiblePages_ && target + 1 >= pages();
    if (!nextSlice && target != page())
        return go(target);
    if (windowFirst_ < 0)
        return false;
    if (slicePages_ > 0) {
        const int direction = delta > 0 ? 1 : -1;
        const bool linear = hideNonlinearFragments_ && engine_->getPageFlow(page()) == 0;
        const QString original = linear ? position() : QString();
        bool passedHiddenPages = false;
        for (;;) {
            bool moved = false;
            int edge = -1;
            if (direction > 0) {
                if (slices() && sliceEnd_ < spineItemText()) {
                    moved = advanceSlice();
                } else
                    moved = showNextUnit();
            } else if (slices() && sliceFirst_ > 0) {
                // A recorded start gives the same pages as before. Without
                // one, the slice before must stop where this one starts.
                const auto first = roughPlace(0);
                const auto stopHere = [this, start = sliceFirst_] {
                    return layoutSlice(qMax(0, start - sliceSize()), start);
                };
                // The last page of a longer slice can come after the page that
                // the reader leaves, so that page has to be in it.
                moved = sliceHistory_.isEmpty()
                        ? stopHere()
                        : layoutSliceBefore(0, &edge) && (edge > 0 || stopHere());
                if (moved && edge > 0)
                    movePlace(first, edge);
            } else
                moved = showPreviousUnit();
            if (!moved) {
                if (passedHiddenPages)
                    goTo(original);
                return false;
            }
            // Look-ahead pages after the cut will occur in the following slice.
            // The first or last physical page can itself be a footnote.
            const int end = edge > 0 ? edge : visiblePages_ > 0 ? visiblePages_ : pages();
            for (int p = direction > 0 ? 0 : end - 1; p >= 0 && p < end; p += direction)
                if (!linear || engine_->getPageFlow(p) == 0)
                    return go(p);
            passedHiddenPages |= linear;
        }
    }
    const auto items = spineLocationNames();
    const int count = items.size();
    const int item = adjacentSpineItem(delta > 0 ? 1 : -1);
    if (item < 0)
        return false;
    if (!showSpineItems(qMax(0, item - 1), qMin(count - 1, item + 1)))
        return false;
    if (delta > 0)
        return goTo(positionOf(spineStart(item)));
    // The last page of the spine item before the one that was first.
    const auto start = spineStart(item + 1);
    const int next = pagesOf({ positionOf(start) }).value(0, -1);
    return next > 0 && go(next - 1);
}

bool EngineDocument::canPreviewAhead(int direction) const
{
    // Hidden sections can make a turn skip the edge page or an entire unit.
    if (!ahead_ || slicePages_ <= 0 || hideNonlinearFragments_)
        return false;
    // Both documents must already show the two sides of the same boundary.
    // A turn within a long spine item needs another slice of that item.
    const auto &other = *ahead_;
    const auto &before = direction > 0 ? *this : other;
    const auto &after = direction > 0 ? other : *this;
    if (before.windowLast_ + 1 != after.windowFirst_ || after.page() != 0
        || before.page() != before.pages() - 1 || (after.slices() && after.sliceFirst_ != 0)
        || (before.slices() && before.sliceEnd_ < before.spineItemText()))
        return false;
    // A previous visit may have grouped the same short chapters differently.
    const auto unit = neighbouringUnit(adjacentSpineItem(direction), direction);
    return matchesAhead(unit.first, unit.second);
}

PagePreview EngineDocument::previewTurn(int direction,
                                        const QVector<QPair<QString, QString>> &ranges,
                                        const std::function<bool()> &current,
                                        const QStringList &bookmarkPositions,
                                        bool adoptingFullDocument)
{
    if (!engine_ || direction < -1 || direction > 1 || (current && !current()))
        return {};
    const int spread = adoptingFullDocument ? preparedSpreadTurn(direction) : -1;
    const int target = spread >= 0 ? spread : turnTarget(page(), direction);
    const bool tail = direction > 0 && slices() && visiblePages_ > 0 && target >= visiblePages_;
    const auto capture = [&](EngineDocument &document, int page) {
        PagePreview result;
        result.image = document.image(page);
        result.position = document.pageStart(page);
        result.ranges = document.pageRangeRects(page, ranges);
        result.bookmarked =
                !bookmarkPositions.isEmpty() && document.pagesOf(bookmarkPositions).contains(page);
        return current && !current() ? PagePreview{} : result;
    };
    if (spread >= 0 || ((!direction || target != page()) && !tail))
        return capture(spread >= 0 ? *full_ : *this, target);
    if (windowFirst_ < 0 || !source_)
        return {};
    if (!tail && canPreviewAhead(direction))
        return capture(*ahead_, ahead_->page());
    auto preview = std::make_unique<EngineDocument>(fonts_);
    preview->slicePages_ = slicePages_;
    preview->visitedUnits_ = visitedUnits_;
    preview->visitedSource_ = visitedSource_;
    preview->visitedBudget_ = visitedBudget_;
    preview->userStyleSheet_ = userStyleSheet_;
    preview->cacheDirectory_ = cacheDirectory_;
    preview->cacheFingerprint_ = cacheFingerprint_;
    preview->cachePolicy_ = cachePolicy_;
    preview->cacheBytes_ = cacheBytes_;
    auto settings = windowSettings(windowFirst_, windowLast_);
    settings["position"] = position();
    QString error;
#ifdef KOBLAZE_CANCEL_CHECK
    const StopCheck check(current);
    preview->openInterrupt_ = [&current] { return current && !current(); };
    preview->sliceInterrupt_ = preview->openInterrupt_;
    try {
#endif
        if (!preview->openSource(source_, size_, settings, &error) || (current && !current())
            || !preview->turnInWindow(direction))
            return {};
        return capture(*preview, preview->page());
#ifdef KOBLAZE_CANCEL_CHECK
    } catch (const KoblazeRenderCancelled &) {
        koblazeSetSpineWindow(-1, -1);
        return {};
    }
#endif
}

bool EngineDocument::openPreview(Engine &other, QSize size, QString *error,
                                 const appearance::Patch &fontEdit)
{
    auto fail = [error](const QString &message) {
        *error = message;
        return false;
    };
    // A preview shares the parsed book of its source, so both are CREngine.
    if (qstrcmp(other.name(), name()) != 0)
        return fail(strings::get("error.no_section_to_preview"));
    auto &source = static_cast<EngineDocument &>(other);
    if (!source.engine_)
        return fail(strings::get("error.no_section_to_preview"));
    const auto &fields = fontEdit.fields();
    if (!fields.isEmpty()
        && (fields.size() != 1
            || (!fields.contains("font_pixels") && fields.value("font_face").toString().isEmpty())
            // Opening migrates this legacy saved name. Apply a live selection after opening.
            || fields.value("font_face").toString() == "KF Libron"
            || !source.updateAppearance(fontEdit, size, {}, AppearanceAction::Validate)))
        return fail(strings::get("error.could_not_update_text"));
    // Previews retain the source resources but lay out a separate document.
    auto container = source.source_ ? source.source_->container : LVContainerRef();
    if (container.isNull())
        return fail(strings::get("error.the_section_resources_are_unavailable"));
    auto preview = std::make_shared<ReaderSource>();
    preview->parent = source.source_;
    preview->bodyFontSize = source.bodyFontForReplacement();
    preview->resources = source.source_->resources;
    auto settings = source.state();
    auto anchor = source.fontResizePosition();
    settings["position"] = anchor;
    if (!fields.isEmpty())
        settings.insert(fields.begin().key(), fields.begin().value());
    userStyleSheet_ = source.userStyleSheet_;
    if (preview->singleDocument()) {
        // A standalone document has one stream. Its position already
        // refers to that fragment and there is no EPUB spine to shorten.
        preview->book = source.source_->book;
        preview->container = container;
        return openSource(std::move(preview), size, settings, error);
    }
    auto *document = source.engine_->getDocument();
    auto pointer = document->createXPointer(cre(anchor));
    auto *fragment = pointer.isNull() ? nullptr : pointer.getNode();
    while (fragment && !fragment->isNodeName("DocFragment"))
        fragment = fragment->getParentNode();
    if (!fragment)
        return fail(strings::get("error.could_not_locate_the_current_section"));
    // A fallback supplies the text, but only the original item is in the spine.
    const auto spineHref = enginelocation::spineHref(fragment);
    const auto section = qstring(fragment->getAttributeValue("Source"));
    const int item = spineItemIndex(anchor);
    if (item >= 0 && !section.isEmpty() && source.spineItems().value(item) == section) {
        preview->previewItem = source.source_->bookItem(item);
        preview->book = source.source_->book;
    }
    // The document container already decodes obfuscated fonts. Loading it as
    // another EPUB would apply that transformation twice. Previews must start
    // from the original resource container, like the main document.
    bool resourceError = false;
    auto read = [&](const QString &name) -> QByteArray {
        auto stream = container->OpenStream(cre(name).c_str(), LVOM_READ);
        if (stream.isNull() || stream->GetSize() > Publication::maxResource) {
            resourceError = true;
            return {};
        }
        QByteArray data(int(stream->GetSize()), '\0');
        lvsize_t count = 0;
        if (stream->Read(data.data(), data.size(), &count) != LVERR_OK
            || count != lvsize_t(data.size())) {
            resourceError = true;
            return {};
        }
        return data;
    };
    const auto packagePath = Publication::packagePath(read("META-INF/container.xml"));
    if (packagePath.isEmpty())
        return fail(strings::get("error.the_publication_package_is_unavailable"));
    const auto package = read(packagePath);
    QXmlStreamReader manifest(package);
    QString sectionId;
    while (!manifest.atEnd()) {
        manifest.readNext();
        if (manifest.isStartElement() && manifest.name() == QStringLiteral("item")) {
            const auto href =
                    QUrl::fromPercentEncoding(manifest.attributes().value("href").toUtf8());
            if (QDir::cleanPath(QFileInfo(packagePath).path() + '/' + href) == spineHref)
                sectionId = manifest.attributes().value("id").toString();
        }
    }
    if (manifest.hasError() || sectionId.isEmpty())
        return fail(strings::get("error.the_current_section_is_not_in_the_manifest"));
    QByteArray previewPackage;
    QXmlStreamReader input(package);
    QXmlStreamWriter output(&previewPackage);
    bool selected = false, inSpine = false;
    while (!input.atEnd()) {
        input.readNext();
        if (input.isStartElement() && input.name() == QStringLiteral("spine"))
            inSpine = true;
        if (inSpine && input.isStartElement() && input.name() == QStringLiteral("itemref")) {
            if (selected || input.attributes().value("idref") != sectionId) {
                input.skipCurrentElement();
                continue;
            }
            selected = true;
        }
        const bool spine = input.isStartElement() && input.name() == QStringLiteral("spine");
        const bool navigation = input.isStartElement() && input.name() == QStringLiteral("item")
                && input.attributes()
                           .value("properties")
                           .toString()
                           .split(QRegularExpression("\\s+"), qt::skipEmptyParts)
                           .contains("nav");
        if (spine || navigation) {
            // This package has one section. Whole-book navigation otherwise
            // points at absent fragments and adds warnings to every preview.
            output.writeStartElement(input.qualifiedName().toString());
            for (const auto &declaration : input.namespaceDeclarations())
                output.writeNamespace(declaration.namespaceUri().toString(),
                                      declaration.prefix().toString());
            for (const auto &attribute : input.attributes()) {
                if (spine
                    && (attribute.name() == QStringLiteral("toc")
                        || attribute.name() == QStringLiteral("page-map")))
                    continue;
                auto value = attribute.value().toString();
                if (navigation && attribute.name() == QStringLiteral("properties")) {
                    auto properties = value.split(QRegularExpression("\\s+"), qt::skipEmptyParts);
                    properties.removeAll("nav");
                    value = properties.join(' ');
                }
                output.writeAttribute(attribute.qualifiedName().toString(), value);
            }
            continue;
        }
        output.writeCurrentToken(input);
        if (input.isEndElement() && input.name() == QStringLiteral("spine"))
            inSpine = false;
    }
    if (input.hasError() || !selected)
        return fail(strings::get("error.could_not_isolate_the_current_section"));
    if (resourceError)
        return fail(strings::get("error.could_not_read_the_section_metadata"));
    // Change only the package metadata. Every other stream comes from the original
    // container, so opening a preview never copies the book's assets.
    preview->container = LVContainerRef(
            new SectionContainer(container, cre(packagePath), std::move(previewPackage)));
    anchor.replace(QRegularExpression("/DocFragment(?:\\[\\d+\\])?"), "/DocFragment[1]");
    settings["position"] = anchor;
    return openSource(std::move(preview), size, settings, error);
}
} // namespace kobalt
