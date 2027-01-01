#include "column_view.h"
#include "assets/bundled_fonts.h"
#include "assets/font_discovery.h"
#include <cmath>
#include "render/image_damage.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "engine_document.h"
#include "reader_locations.h"
#include <QDir>
#include <QScopedValueRollback>
#include "engine/engine_worker.h"
#include "engine/chapter_cache.h"
#include "engine/interface_fonts.h"
#include "reader_source.h"
#include "stop_point.h"
#include "publication/font_limits.h"
#include "publication/image_policy.h"
#include "publication/resource_cache.h"
#include "reader_render_callback.h"
#include "engine/engine_activity.h"
#include "reader_styles.h"
#include "reader_hyphenation.h"
#include "reader_alignment.h"
#include "document_cache.h"
#include "font_weight.h"
#include "render/blue_noise.h"
#include "render/highlight_paint.h"
#include "render/page_refresh_regions.h"
#include "render/page_content.h"
#include "render/ruled_lines.h"
#include "page_pixels.h"
#include <QBitArray>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QRegion>
#include <QUrl>
#include <QXmlStreamReader>
#include "xml_entities.h"
#include <QPainter>
#include <QSet>
#include <QtMath>
#include <lvdocview.h>
#if __has_include(<koblaze.h>)
#  include <koblaze.h>
#endif
#include <lvfntman.h>
#include <lvfontmetadata.h>
#include <fb2def.h>
#include <lvrend.h>
#include <hyphman.h>
#include <textlang.h>
#include <algorithm>
#include <functional>
#include <limits>
#include <atomic>
#include <zlib.h>

namespace kobalt {
namespace {
// The session limits margins by screen size. Here the page can be shorter
// than the screen, e.g. in landscape with a footer. Keep the old allowance
// for narrow engine previews and let ColumnView fit their columns.
int pageMarginBound(int width)
{
    return qMax(readingPixels(120), qRound(width / 4.0));
}

std::atomic<unsigned> liveDocuments{ 0 };
bool fontsReady = false;
EngineFontInputs activeFonts;
QString registeredFontDigest;
QVector<ReadingFont> readingFonts;
QStringList readingFontFaces;
QVector<ReadingFont> readingFontCatalog;
bool fontFacesReady = false, fontCatalogReady = false;

// The last discovery outlives the font manager. Its metadata holds no open
// file, so storage can still be released for USB, and the next start with
// unchanged font files does not open every file again.
struct FontDiscovery
{
    QByteArray stamp;
    QMap<QString, QByteArray> digests;
    QVector<ReadingFont> fonts;
    QMap<QString, std::shared_ptr<const LVFontFace>> metadata;
};

FontDiscovery lastDiscovery;

struct BundledFace
{
    const char *digest;
    const char *family;
    FontWeightAxis weight;
    FontOpticalSizeAxis optical;
    LVFontMetadata metadata;

    FontDescription description() const { return { QString::fromUtf8(family), weight, optical }; }
};

const BundledFace *bundledFace(const QByteArray &digest)
{
    if (digest.size() != 64)
        return nullptr;
    static constexpr BundledFace faces[] = {
#include "bundled_font_data.inc"
    };
    const auto found = std::lower_bound(std::begin(faces), std::end(faces), digest,
                                        [](const BundledFace &face, const QByteArray &value) {
                                            return qstrcmp(face.digest, value.constData()) < 0;
                                        });
    return found != std::end(faces) && digest == found->digest ? found : nullptr;
}

QString qstring(const lString32 &s)
{
    return QString::fromUtf8(UnicodeToUtf8(s).c_str());
}

lString32 cre(const QString &s)
{
    return Utf8ToUnicode(s.toUtf8().constData());
}

bool equationImage(const LVImageSourceRef &image)
{
    for (auto *node = image->GetSourceNode(); node; node = node->getParentNode()) {
        if (!node->isElement())
            continue;
        if (!node->getAttributeValue("data-tex").empty()
            || node->getAttributeValue("role") == U"math")
            return true;
    }
    return false;
}

// Transform neutral ink before alpha compositing, so transparent pixels keep
// the actual page background. Delegate vector sizing to avoid an extra raster scale.
class EquationImage : public LVImageSource, private LVImageDecoderCallback
{
public:
    explicit EquationImage(LVImageSourceRef source) : source(source) { }

    ldomDocument *GetSourceDocument() override { return source->GetSourceDocument(); }

    ldomNode *GetSourceNode() override { return source->GetSourceNode(); }

    LVStream *GetSourceStream() override { return source->GetSourceStream(); }

    void Compact() override { source->Compact(); }

    int GetWidth() const override { return source->GetWidth(); }

    int GetHeight() const override { return source->GetHeight(); }

    bool IsScalable() const override { return source->IsScalable(); }

    bool Decode(LVImageDecoderCallback *target) override
    {
        if (!target)
            return source->Decode(nullptr);
        callback = target;
        int width = GetWidth(), height = GetHeight();
        if (IsScalable())
            target->GetTargetSize(width, height);
        row.resize(width);
        return source->Decode(this);
    }

private:
    bool GetTargetSize(int &width, int &height) const override
    {
        return callback->GetTargetSize(width, height);
    }

    // Rows that arrive at the drawn size, from a reduced decode or from kept
    // decoded pixels, are inverted at that size.
    bool GetRasterTargetSize(int &width, int &height) const override
    {
        return callback->GetRasterTargetSize(width, height);
    }

    void OnStartRasterDecode(LVImageSource *, int width, int height) override
    {
        row.resize(width);
        callback->OnStartRasterDecode(this, width, height);
    }

    void OnStartDecode(LVImageSource *) override { callback->OnStartDecode(this); }

    bool OnLineDecoded(LVImageSource *, int y, lUInt32 *pixels) override
    {
        for (size_t x = 0; x < row.size(); ++x) {
            const auto pixel = pixels[x];
            const bool neutral = qRed(pixel) == qGreen(pixel) && qRed(pixel) == qBlue(pixel);
            row[x] = neutral ? pixel ^ 0x00ffffffU : pixel;
        }
        return callback->OnLineDecoded(this, y, row.data());
    }

    void OnEndDecode(LVImageSource *, bool errors) override { callback->OnEndDecode(this, errors); }

    LVImageSourceRef source;
    LVImageDecoderCallback *callback = nullptr;
    std::vector<lUInt32> row;
};

// A white border and mostly white paper distinguish illustrations from dark artwork.
// Even a single visible colour accent prevents inversion.
class IllustrationProbe : public LVImageDecoderCallback
{
public:
    IllustrationProbe(int width, int height) : width(width), height(height) { }

    bool eligible(LVImageSourceRef source)
    {
        decoded = source->Decode(this) && !failed && lines == height;
        return decoded && neutral && total && white * 2 >= total && border
                && whiteBorder * 10 >= border * 8;
    }

    // Whether the verdict comes from all the rows of the image.
    bool decoded = false;

private:
    bool GetTargetSize(int &w, int &h) const override
    {
        w = width;
        h = height;
        return true;
    }

    void OnStartDecode(LVImageSource *) override { }

    bool OnLineDecoded(LVImageSource *, int y, lUInt32 *pixels) override
    {
        ++lines;
        if (!neutral)
            return true;
        for (int x = 0; x < width; ++x) {
            const auto pixel = pixels[x];
            // CREngine uses an inverted alpha channel. Invisible RGB is irrelevant.
            const int transparency = pixel >> 24;
            if (transparency != 255
                && (qRed(pixel) != qGreen(pixel) || qRed(pixel) != qBlue(pixel))) {
                neutral = false;
                return true;
            }
            const bool paper = transparency == 255
                    || (qRed(pixel) >= 245 && qGreen(pixel) >= 245 && qBlue(pixel) >= 245);
            ++total;
            white += paper;
            if (x == 0 || y == 0 || x == width - 1 || y == height - 1) {
                ++border;
                whiteBorder += paper;
            }
        }
        return true;
    }

    void OnEndDecode(LVImageSource *, bool errors) override { failed = errors; }

    int width, height, lines = 0;
    quint64 total = 0, white = 0, border = 0, whiteBorder = 0;
    bool neutral = true, failed = false;
};

class PageDrawBuffer : public LVColorDrawBuf
{
public:
    PageDrawBuffer(QImage &image, bool dark, bool smooth, bool normalizeTextColors,
                   QMap<std::tuple<quintptr, int, int>, bool> *inversion = nullptr, int x = 0,
                   int width = -1)
        : LVColorDrawBuf(width < 0 ? image.width() : width, image.height(), image.bits() + 4 * x,
                         32),
          pageSize(GetWidth(), image.height()),
          dark(dark),
          normalizeTextColors(normalizeTextColors),
          inversion(inversion)
    {
        // A column starts partway into each scanline of the full page.
        _rowsize = image.bytesPerLine();
        setInvertColors(dark);
        setSmoothScalingImages(smooth);
    }

    // Only a single, full-width page can draw directly in Qt's format.
    // Other surfaces include clipped columns and previews used by the engine.
    bool tryTextPage = false;
    mutable bool untouched = false;
    lUInt32 clearedTo = 0;

    bool textPageReady() const { return opaqueGray; }

    void Clear(lUInt32 color) override
    {
        opaqueGray = false;
        if (tryTextPage && color == 0xffffff && _rowsize == _dx * 4) {
            std::fill_n(reinterpret_cast<QRgb *>(_data), size_t(_dx) * _dy,
                        dark ? 0xff000000U : 0xffffffffU);
            opaqueGray = true;
        } else {
            LVColorDrawBuf::Clear(color);
        }
        clearedTo = color;
        untouched = true;
    }

    // Painting the paper color on an untouched page changes nothing.
    void FillRect(int x0, int y0, int x1, int y1, lUInt32 color) override
    {
        if (untouched && color == clearedTo)
            return;
        LVColorDrawBuf::FillRect(x0, y0, x1, y1, color);
    }

    // Every other drawing operation gets its pixels through GetScanLine.
    // Return the entire page to CREngine's format before exposing even one
    // row. Image blending treats Qt's opaque alpha as transparent.
    lUInt8 *GetScanLine(int y) const override
    {
        untouched = false;
        if (opaqueGray) {
            opaqueGray = false;
            const quint32 mask = dark ? 0xffffffffU : 0xff000000U;
            auto *pixels = reinterpret_cast<QRgb *>(_data);
            const size_t count = size_t(_dx) * _dy;
            for (size_t i = 0; i < count; ++i)
                pixels[i] ^= mask;
        }
        return LVColorDrawBuf::GetScanLine(y);
    }

    void SetTextColor(lUInt32 color) override
    {
        LVColorDrawBuf::SetTextColor(normalizeTextColors ? 0 : color);
    }

    void SetUnsupportedFormatting(bool unsupported) override { unsupportedSource = unsupported; }

    void OnImageDrawn(bool visiblePixels, int rows) override
    {
        imageHasVisiblePixels = visiblePixels;
        imageRows = rows;
    }

    void OnImageAlphaRow(int x, int y, int count, const lUInt32 *pixels, const int *map) override
    {
        if (pendingImage.isEmpty() || count <= 0)
            return;
        // CREngine uses inverted alpha. Partly transparent ink is already
        // blended and should be shaded along with the opaque pixels.
        const int offset =
                (y - pendingImage.top()) * pendingImage.width() + x - pendingImage.left();
        for (int i = 0; i < count; ++i) {
            if ((pixels[map ? map[i] : i] >> 24) != 255)
                continue;
            if (paperPixels.isEmpty())
                paperPixels.resize(pendingImage.width() * pendingImage.height());
            paperPixels.setBit(offset + i);
        }
    }

    void OnTableDrawn() override { hasTable = true; }

    // `column` is the text column on this buffer. `area` is where page-wide
    // rules may go. It can extend past the sides of a column's buffer, into the
    // outer margins of the page that the buffer is a part of.
    void setRuledLines(const render::RuledLines &lines, const QRect &column, const QRect &area)
    {
        ruledLines = lines;
        textColumn = column;
        ruledArea = area;
    }

    bool WantsTextLines() const override { return ruledLines.visible(); }

    void OnTextLine(const lvTextLine &line) override
    {
        if (line.block != ruledBlock) {
            ruledBlock = line.block;
            ruleExtent = blockRuleExtent(line.block);
            // Rule where the font draws an underline, so a link covers the
            // rule instead of adding a second line next to it. Keep fonts
            // with unusual metrics close to the letters.
            const auto font = line.block->getFont();
            const int size = font.isNull() ? 0 : font->getSize();
            ruleGap = font.isNull()
                    ? 1
                    : qBound(qMax(1, size / 24), font->getUnderlineOffset(), qMax(1, size / 5));
        }
        if (ruleExtent == RuleExtent::None)
            return;
        using Width = render::RuledLines::Width;
        lvRect clip;
        GetClipRect(&clip);
        QRect bounds = QRect(clip.left, clip.top, clip.width(), clip.height())
                               .intersected(QRect(0, 0, _dx, _dy));
        int start = line.start, end = line.end;
        if (ruledLines.width == Width::Text) {
            start = line.textStart;
            end = line.textEnd;
        } else if (ruleExtent == RuleExtent::Column) {
            const bool wide = ruledLines.width == Width::Page;
            const auto &span = wide ? ruledArea : textColumn;
            if (!line.startAtFloat)
                start = line.vertical ? span.top() : span.left();
            if (!line.endAtFloat)
                end = line.vertical ? span.bottom() + 1 : span.right() + 1;
            // The engine clips to the text. Only the ends of a rule may leave it.
            if (wide && line.vertical)
                bounds = QRect(bounds.left(), span.top(), bounds.width(), span.height());
            else if (wide)
                bounds = QRect(span.left(), bounds.top(), span.width(), bounds.height());
        }
        const int thickness = ruledLines.thickness;
        // Move toward the next line or column.
        const int edge = line.verticalLR ? line.edge + ruledLines.offset - thickness
                : line.vertical          ? line.edge - ruledLines.offset
                                         : line.edge + ruleGap + ruledLines.offset;
        const QRect rule = (line.vertical ? QRect(edge, start, thickness, end - start)
                                          : QRect(start, edge, end - start, thickness))
                                   .intersected(bounds);
        if (rule.isEmpty())
            return;
        untouched = false;
        const QRgb gray = ruledLines.ink();
        // A text page is in Qt's format already. Other pages are converted at the end.
        const QRgb ink = opaqueGray ? 0xff000000U | (dark ? gray ^ 0x00ffffffU : gray) : gray;
        const int left = qMin(0, ruledArea.left());
        render::paintRule(_data + 4 * left, _rowsize, rule.translated(-left, 0), line.vertical,
                          ruledLines, ink);
    }

    // The source of deferred images, to tell a placeholder from the picture.
    void setResources(ResourceCache *source) { resources = source; }

    void setImageDithering(ImageDithering mode, QSize screen, int columnX = 0)
    {
        setDitherImages(mode != ImageDithering::Off);
        _ditherColor = mode == ImageDithering::Color;
        screenSize = screen;
        columnOffset = columnX;
    }

    // Columns do not overlap. The next one can turn a single illustration
    // into a mixed page, even after its draw buffer is gone.
    void collectColumnImage(PageDrawBuffer &part, int x)
    {
        if (part.hasText || part.visibleImages)
            ditherPendingImage();
        if (hasText || visibleImages)
            part.ditherPendingImage();
        if (!part.pendingImage.isEmpty()) {
            pendingImage = part.pendingImage.translated(x, 0);
            paperPixels.swap(part.paperPixels);
        }
    }

    bool hasTable = false;
    int visibleImages = 0;
    bool hasImages = false, hasText = false, hasUnsupportedFormatting = false;
    QVector<QRect> imageRegions;
    QVector<ImagePlaceholder> placeholders;
    using LVColorDrawBuf::Draw;

    void Draw(int x, int y, const lUInt8 *bitmap, int width, int height,
              const lUInt32 *palette) override
    {
        lvRect clip;
        GetClipRect(&clip);
        if (width > 0 && height > 0 && qint64(x) + width > clip.left && x < clip.right
            && qint64(y) + height > clip.top && y < clip.bottom) {
            if (!hasText)
                ditherPendingImage();
            hasText = true;
            hasUnsupportedFormatting |= unsupportedSource;
        }
        const auto color = palette ? palette[0] : GetTextColor();
        const auto background = GetBackgroundColor();
        const bool neutral = qRed(color) == qGreen(color) && qRed(color) == qBlue(color);
        const bool coloredPaper =
                qRed(background) != qGreen(background) || qRed(background) != qBlue(background);
        const bool preserveContrast = coloredPaper && (background >> 24) != 255;
        // CREngine pre-inverts every non-gray text color. Undo that for faint
        // tints on neutral paper so near-black text becomes light in dark mode.
        // On preserved colored paper, keep the publisher's original contrast.
        const bool invertInk =
                dark && (preserveContrast ? neutral : !neutral && !hasVisibleColor(color));
        const lUInt32 ink = normalizeTextColors ? 0 : invertInk ? color ^ 0x00ffffffU : color;
        // Let CREngine handle clipping and its partial glyph policy.
        if (opaqueGray && ink == 0 && width > 0 && height > 0 && x >= clip.left && y >= clip.top
            && qint64(x) + width <= clip.right && qint64(y) + height <= clip.bottom) {
            untouched = false;
            for (int row = 0; row < height; ++row) {
                auto *pixels = reinterpret_cast<QRgb *>(_data + size_t(y + row) * _rowsize);
                pagePixels::drawBlack(pixels + x, bitmap + size_t(row) * width, width, dark);
            }
            return;
        }
        LVColorDrawBuf::Draw(x, y, bitmap, width, height, &ink);
    }

    void Draw(LVImageSourceRef image, int x, int y, int width, int height, bool dither) override
    {
        hasImages = true;
        lvRect clip;
        GetClipRect(&clip);
        const qint64 left = qMax<qint64>(0, qMax<qint64>(x, clip.left));
        const qint64 top = qMax<qint64>(0, qMax<qint64>(y, clip.top));
        const qint64 right =
                qMin<qint64>(pageSize.width(), qMin<qint64>(qint64(x) + width, clip.right));
        const qint64 bottom =
                qMin<qint64>(pageSize.height(), qMin<qint64>(qint64(y) + height, clip.bottom));
        auto *node = image->GetSourceNode();
        const auto style = node ? node->getStyle() : css_style_ref_t();
        const bool unsupportedImage =
                !style.isNull() && style->writing_mode_warning == css_wmw_unsupported;
        const QRect bounds = right > left && bottom > top
                ? QRect(int(left), int(top), int(right - left), int(bottom - top))
                : QRect();
        if (!bounds.isEmpty()) {
            ditherPendingImage();
            ++visibleImages;
        }
        if (!imageRegionsFull && !bounds.isEmpty()) {
            if (imageRegions.size() < 128)
                imageRegions.append(bounds);
            else {
                imageRegions.clear();
                imageRegions.append(QRect(QPoint(0, 0), pageSize));
                imageRegionsFull = true;
            }
        }
        const bool equation = (dark || _ditherImages) && equationImage(image);
        const bool shade = _ditherImages && dither && !equation && !bounds.isEmpty();
        // A leading large image could be the whole page. Leave it at full
        // precision until a glyph or second picture rules that out.
        const auto onScreen =
                bounds.translated(columnOffset, 0).intersected(QRect(QPoint(), screenSize));
        const bool standalone = shade && !hasText && visibleImages == 1
                && coversHalfPage(onScreen.size(), screenSize);
        // JPEG noise in a gray ornament can round to a full color step. Check
        // the blended pixels first when color alone could force a full update.
        const bool checkColor =
                shade && _ditherColor && !needsImageCleanup(onScreen.size(), screenSize);
        const bool defer = standalone || checkColor;
        bool invertIllustration = false;
        bool skipKeptPixels = false;
        if (dark && inversion && !equation) {
            const auto node = reinterpret_cast<quintptr>(image->GetSourceNode());
            // Vector details can appear at a larger size. Do not reuse a smaller raster verdict.
            const auto key = std::make_tuple(node, image->IsScalable() ? width : 0,
                                             image->IsScalable() ? height : 0);
            // A raster image keeps its verdict by name too, so a new layout
            // of the book knows it without decoding the image again.
            const auto *sourceNode = image->GetSourceNode();
            const QString name = resources && sourceNode && !image->IsScalable()
                    ? QString::fromUtf8(
                              UnicodeToUtf8(
                                      const_cast<ldomNode *>(sourceNode)->getObjectImageRefName())
                                      .c_str())
                    : QString();
            auto found = inversion->constFind(key);
            const int kept = name.isEmpty() ? -1 : resources->inversionVerdict(name);
            if (node && found != inversion->constEnd()) {
                invertIllustration = found.value();
            } else if (kept >= 0) {
                invertIllustration = kept > 0;
                if (node)
                    inversion->insert(key, invertIllustration);
            } else {
                const quint64 unready = resources ? resources->unreadyImageRequests() : 0;
                IllustrationProbe probe(image->IsScalable() ? width : image->GetWidth(),
                                        image->IsScalable() ? height : image->GetHeight());
                invertIllustration = probe.eligible(image);
                if (inversion->size() >= 1024)
                    inversion->clear();
                // The verdict of a loaded image holds for as long as its
                // node does. A placeholder or a failed image says nothing
                // about the picture, so its verdict is made again.
                const bool loaded = !resources || resources->unreadyImageRequests() == unready;
                if (node && probe.decoded && loaded)
                    inversion->insert(key, invertIllustration);
                if (!name.isEmpty() && probe.decoded && loaded)
                    resources->keepInversionVerdict(name, invertIllustration);
                // Without a verdict, kept pixels would show the picture
                // uninverted until it loads. Show the placeholder instead.
                skipKeptPixels = resources && !loaded;
            }
        }
        if (dark && (equation || invertIllustration))
            image = LVImageSourceRef(new EquationImage(image));

        struct KeptPixelsPause
        {
            ResourceCache *resources;

            ~KeptPixelsPause()
            {
                if (resources)
                    resources->setKeptPixelsPaused(false);
            }
        } keptPixelsPause{ skipKeptPixels ? resources : nullptr };

        if (skipKeptPixels)
            resources->setKeptPixelsPaused(true);
        // Composite images in the final page colors. CREngine's invert-images
        // option instead blends transparency against a white background.
        if (dark)
            InvertRect(x, y, x + width, y + height);
        const quint64 beforeDraw = resources ? resources->unreadyImageRequests() : 0;
        if (defer)
            pendingImage = bounds;
        LVColorDrawBuf::Draw(image, x, y, width, height, shade && !defer);
        const bool placeholder = resources && resources->unreadyImageRequests() != beforeDraw;
        if (defer && (placeholder || imageRows != bounds.height()))
            clearPendingImage();
        if (placeholder && !bounds.isEmpty() && placeholders.size() < 128)
            placeholders.append({ bounds, resources->failedImageIndex() });
        hasUnsupportedFormatting |= unsupportedImage && imageHasVisiblePixels;
        if (dark)
            InvertRect(x, y, x + width, y + height);
        if (checkColor)
            ditherPendingImage();
    }

private:
    bool useColorDithering(const QRect &visible) const
    {
        if (!_ditherColor)
            return false;
        if (needsImageCleanup(visible.size(), screenSize))
            return true;
        for (int y = visible.top(); y <= visible.bottom(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(GetScanLine(y)) + visible.left();
            if (std::any_of(row, row + visible.width(), hasVisibleColor))
                return true;
        }
        return false;
    }

    void clearPendingImage()
    {
        pendingImage = {};
        paperPixels.clear();
    }

    void ditherPendingImage()
    {
        if (pendingImage.isEmpty())
            return;
        const auto visible = pendingImage.intersected(QRect(QPoint(), pageSize));
        const bool color = useColorDithering(visible);
        const unsigned mask = dark ? 0x00ffffffU : 0;
        for (int y = visible.top(); y <= visible.bottom(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(GetScanLine(y));
            if (!dark && paperPixels.isEmpty()) {
                kobalt::blueNoiseRow(row + visible.left(), visible.width(), visible.left(), y,
                                     color);
                continue;
            }
            const int offset =
                    (y - pendingImage.top()) * pendingImage.width() - pendingImage.left();
            for (int x = visible.left(); x <= visible.right(); ++x) {
                if (paperPixels.isEmpty() || !paperPixels.testBit(offset + x))
                    row[x] = kobalt::blueNoisePixel(row[x] ^ mask, x, y, color) ^ mask;
            }
        }
        clearPendingImage();
    }

    enum class RuleExtent { None, Paragraph, Column };

    // Tables and ruby have a layout of their own, and a float stands beside the
    // lines of the page, such as a drop cap. They get no rules. Text in a box
    // or a flex item keeps its rules inside its own width.
    static RuleExtent blockRuleExtent(ldomNode *block)
    {
        auto extent = RuleExtent::Column;
        for (auto *node = block; node && !node->isRoot(); node = node->getParentNode()) {
            const auto style = node->getStyle();
            if (style.isNull() || node->isNodeName("body"))
                break;
            if (node->getRendMethod() == erm_table || node->isFloatingBox())
                return RuleExtent::None;
            const bool background = style->background_color.type == css_val_color
                    && !IS_COLOR_FULLY_TRANSPARENT(style->background_color.value);
            RenderRectAccessor fmt(node);
            if (background || css_is_flex(style->display)
                || RENDER_RECT_HAS_FLAG(fmt, ORTHOGONAL_BOX)
                || (node->isBoxingInlineBox() && !node->isEmbeddedBlockBoxingInlineBox(true))
                || measureBorder(node, 0) || measureBorder(node, 1) || measureBorder(node, 2)
                || measureBorder(node, 3))
                extent = RuleExtent::Paragraph;
        }
        return extent;
    }

    render::RuledLines ruledLines;
    QRect textColumn, ruledArea;
    int ruleGap = 0;
    const ldomNode *ruledBlock = nullptr;
    RuleExtent ruleExtent = RuleExtent::None;
    QSize pageSize, screenSize;
    QRect pendingImage;
    QBitArray paperPixels;
    int imageRows = 0;
    int columnOffset = 0;
    mutable bool opaqueGray = false;
    bool imageRegionsFull = false;
    bool unsupportedSource = false;
    bool imageHasVisiblePixels = false;
    bool dark;
    bool normalizeTextColors;
    QMap<std::tuple<quintptr, int, int>, bool> *inversion;
    ResourceCache *resources = nullptr;
};

QVector<QRect> colorTileRegions(const QVector<uchar> &tiles, int columns, int rows,
                                const QSize &size)
{
    QRegion region;
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns;) {
            if (!tiles[row * columns + column]) {
                ++column;
                continue;
            }
            const int start = column;
            while (column < columns && tiles[row * columns + column])
                ++column;
            region += QRect(start * 32, row * 32, qMin(size.width(), column * 32) - start * 32,
                            qMin(32, size.height() - row * 32));
            if (region.rectCount() > 128)
                return { QRect(QPoint(0, 0), size) };
        }
    }
    QVector<QRect> result;
#if QT_VERSION < QT_VERSION_CHECK(5, 8, 0)
    result = region.rects();
#else
    for (const QRect &rect : region)
        result.append(rect);
#endif
    return result;
}

bool validAlignment(const QString &value)
{
    return value == "publisher" || value == "left" || value == "justify" || value == "center"
            || value == "right";
}

// Loads hyphenation patterns as the engine does, except files that failed the
// asset check. A pattern that does not load leaves its language without
// hyphenation.
class CheckedHyphenationLoader final : public HyphDataLoader
{
public:
    CheckedHyphenationLoader(QStringList excluded, QMap<QString, QString> packed)
        : excluded(std::move(excluded)), packed(std::move(packed))
    {
    }

    LVStreamRef compiledPatterns(const lString32 &id) override
    {
        const auto file = packed.constFind(qstring(id));
        return file == packed.constEnd() ? LVStreamRef()
                                         : LVOpenFileStream(cre(file.value()).c_str(), LVOM_READ);
    }

    LVStreamRef loadData(lString32 id) override
    {
        auto *dictionary = HyphMan::getDictList() ? HyphMan::getDictList()->find(id) : nullptr;
        if (!dictionary
            || (dictionary->getType() != HDT_DICT_ALAN && dictionary->getType() != HDT_DICT_TEX))
            return LVStreamRef();
        const auto filename = dictionary->getFilename();
        if (excluded.contains(
                    QFileInfo(QString::fromUtf8(UnicodeToUtf8(filename).c_str())).fileName()))
            return LVStreamRef();
        return LVOpenFileStream(filename.c_str(), LVOM_READ);
    }

private:
    QStringList excluded;
    QMap<QString, QString> packed;
};

} // namespace

// The publication checks embedded fonts against the limit that CREngine enforces.
static_assert(maxEmbeddedFontBytes == LVFontManager::MaxEmbeddedFontBytes);

// CREngine keeps the element and layout records of a document unpacked in
// memory up to a limit per kind, 4.5 MiB at factor 1. That holds about 75,000
// elements. Past it, each lookup from the document root and each page drawn
// reads the dropped records back from the parsed-book cache and inflates
// them. On a Kobo Clara BW a page turn in a whole book of 257,000 elements
// then took 600 ms, against 40 ms with all records in memory at factor 4, and
// laying out that book took 340 s against 90 to 130 s.
//
// A book uses only what its records need, so a larger factor costs memory
// only in a book that was slow before: 34 MB for that book. The Clara BW
// reports 438 MiB. A device with less gets factor 2. Where the memory is not
// known, as on a Mac, the factor is 4.
float unpackedStorageFactor(qint64 totalKib)
{
    return totalKib < 0 || totalKib > 400 * 1024 ? 4 : 2;
}

QString imageSpineItem(ldomNode *node)
{
    while (node && !node->isNodeName("DocFragment"))
        node = node->getParentNode();
    return node ? enginelocation::spineHref(node) : QString();
}

bool wholeBookFitsMemory(qint64 spineBytes, ResourceCache *resources, WholeBookMemoryBudget *budget)
{
    const auto memory = currentMemorySample();
    *budget = wholeBookMemoryBudget(memory.totalKib, memory.availableKib);
    if (resources && spineBytes > resources->wholeBookLimit())
        return false;
    if (wholeBookFitsBudget(spineBytes, *budget))
        return true;
    // Decoded images give way to the whole book: their memory counts as
    // free, and as much of it is freed as the book needs.
    const qint64 heldKib = resources ? resources->decodedBytes() / 1024 : 0;
    if (heldKib <= 0 || memory.availableKib < 0)
        return false;
    const auto freed = wholeBookMemoryBudget(memory.totalKib, memory.availableKib + heldKib);
    if (!wholeBookFitsBudget(spineBytes, freed))
        return false;
    const qint64 neededKib =
            (spineBytes * 5 + 1023) / 1024 + budget->minAvailableKib - memory.availableKib;
    resources->purgeDecoded(qMax(qint64(1), neededKib) * 1024);
    *budget = freed;
    return true;
}

bool wholeBookMemoryExceeded(const WholeBookMemoryBudget &budget, const MemorySample &sample,
                             qint64 startRssKib)
{
    if (budget.minAvailableKib >= 0 && sample.availableKib >= 0
        && sample.availableKib < budget.minAvailableKib)
        return true;
    if (budget.maxGrowthKib >= 0 && startRssKib > 0 && sample.rssKib > startRssKib
        && sample.rssKib - startRssKib > budget.maxGrowthKib)
        return true;
    return false;
}

qint64 uncompressedMarkupBytes(const QMap<QString, qint64> &sizes)
{
    qint64 total = 0;
    for (auto it = sizes.constBegin(); it != sizes.constEnd(); ++it) {
        if (it.value() <= 0)
            continue;
        const auto &name = it.key();
        if (name.endsWith(QLatin1String(".xhtml"), Qt::CaseInsensitive)
            || name.endsWith(QLatin1String(".html"), Qt::CaseInsensitive)
            || name.endsWith(QLatin1String(".htm"), Qt::CaseInsensitive)
            || name.endsWith(QLatin1String(".xht"), Qt::CaseInsensitive)
            // Some books name their content documents .xml.
            || (name.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive)
                && !name.startsWith(QLatin1String("META-INF/"), Qt::CaseInsensitive)))
            total += it.value();
    }
    return total;
}

void setUnpackedStorageLimit()
{
    static const float factor = [] {
        qint64 total = -1;
#ifdef __linux__
        QFile memory(QStringLiteral("/proc/meminfo"));
        if (memory.open(QIODevice::ReadOnly))
            total = totalMemoryKib(memory.readAll());
#endif
        return unpackedStorageFactor(total);
    }();
    // The limit is read when a document is created.
    setStorageMaxUncompressedSizeFactor(factor);
}

std::unique_ptr<Engine> createEngine(EngineFontInputs fonts)
{
    return std::make_unique<EngineDocument>(std::move(fonts));
}

static QString registeredFamily(FT_FaceRec_ *face)
{
    return QString::fromUtf8(familyName(face).c_str());
}

QVector<ReadingFont> discoverInterfaceFonts(const EngineFontInputs &inputs)
{
    return discoverReadingFonts(
            inputs.sources, {},
            [&](const QString &file) {
                const auto *face = bundledFace(inputs.verifiedFontDigests.value(file));
                return face ? face->description() : FontDescription{};
            },
            registeredFamily);
}

EngineDocument::EngineDocument(EngineFontInputs fonts) : fonts_(std::move(fonts))
{
    ++liveDocuments;
}

EngineDocument::~EngineDocument()
{
    searchText_.reset();
    sourceIndex_.reset();
    engine_.reset();
    source_.reset();
    // Document work and destruction run on the engine worker. A preview may
    // still use these fonts, but the last closed document must release their
    // file mappings so Nickel can unmount user storage for USB.
    if (--liveDocuments == 0) {
        ShutdownFontManager();
        HyphMan::uninit();
        fontsReady = false;
        readingFonts.clear();
        readingFontFaces.clear();
        readingFontCatalog.clear();
        fontFacesReady = fontCatalogReady = false;
        registeredFontDigest.clear();
        activeFonts = {};
    }
}

bool EngineDocument::initializeFonts()
{
    // CREngine has one global font manager. A preview or retained document can
    // still use it, so a different host input cannot replace it until the last
    // document releases its font mappings on this worker.
    if (fontsReady)
        return activeFonts == fonts_;
    if (fonts_.sources.bundled.isEmpty() || fonts_.hyphenationDirectory.isEmpty())
        return false;
    if (!InitFontManager(lString8()))
        return false;
    if (!fonts_.contentAddressedFontDirectory.isEmpty())
        fontMan->SetContentAddressedFontDirectory(
                lString8(fonts_.contentAddressedFontDirectory.toUtf8().constData()));
    QMap<QString, std::shared_ptr<const LVFontFace>> inspected;
    const auto stamp = fontDiscoveryStamp(fonts_.sources);
    if (stamp.isEmpty() || stamp != lastDiscovery.stamp
        || fonts_.verifiedFontDigests != lastDiscovery.digests) {
        lastDiscovery = {};
        lastDiscovery.digests = fonts_.verifiedFontDigests;
        const auto lookup = [&](const QString &file) -> FontDescription {
            const auto *face = bundledFace(fonts_.verifiedFontDigests.value(file));
            if (!face)
                return {};
            lastDiscovery.metadata.insert(
                    file, makeFontFace(lString8(file.toUtf8().constData()), face->metadata));
            return face->description();
        };
        lastDiscovery.fonts = discoverReadingFonts(
                fonts_.sources,
                [&](const QString &file, FT_FaceRec_ *face) {
                    auto metadata =
                            fontMan->InspectOpenFont(lString8(file.toUtf8().constData()), face);
                    if (metadata)
                        lastDiscovery.metadata.insert(file, std::move(metadata));
                },
                lookup, registeredFamily);
        if (!lastDiscovery.fonts.isEmpty())
            lastDiscovery.stamp = stamp;
    }
    readingFonts = lastDiscovery.fonts;
    inspected = lastDiscovery.metadata;
    if (readingFonts.isEmpty()) {
        ShutdownFontManager();
        return false;
    }
    for (const auto &font : readingFonts) {
        for (const auto &file : font.files) {
            const auto metadata = inspected.take(file);
            const bool registered = metadata
                    ? fontMan->RegisterInspectedFont(*metadata)
                    : fontMan->RegisterFont(lString8(file.toUtf8().constData()));
            if (!registered
                && (font.origin == FontOrigin::Recommended
                    || font.origin == FontOrigin::Interface)) {
                readingFonts.clear();
                ShutdownFontManager();
                return false;
            }
        }
    }
    // The generic monospace family for code, also under a chosen reading font,
    // and fallback faces for characters that a reading font lacks. The picker
    // offers script fallbacks when they match the document language.
    for (const auto &file : fonts_.fallbackFiles) {
        bool registered = true;
        if (QFileInfo(file).fileName() == "NotoSerifCJK-Regular.ttc") {
            // This pinned collection contains static regular faces. Their
            // metadata is enough for the catalogue and font selector. Opening
            // the large collection waits until text actually requests a face.
            // Reserve synthetic strokes for bold. At intermediate weights they
            // fill the gaps between strokes in dense characters.
            for (size_t index = 0; index < cjkFallbackFontFaces.size(); ++index)
                registered &= fontMan->RegisterStaticFontFace(
                        lString8(file.toUtf8().constData()), int(index),
                        lString8(cjkFallbackFontFaces[index]), 400, false, 700);
        } else if (const auto *face = bundledFace(fonts_.verifiedFontDigests.value(file))) {
            registered = fontMan->RegisterInspectedFont(
                    *makeFontFace(lString8(file.toUtf8().constData()), face->metadata));
        } else {
            registered = fontMan->RegisterFont(lString8(file.toUtf8().constData()));
        }
        if (!registered) {
            readingFonts.clear();
            ShutdownFontManager();
            return false;
        }
    }
    // Bundled dictionaries hyphenate by language. A language whose dictionary
    // is not bundled keeps the engine's algorithmic hyphenation.
    HyphMan::initDictionaries(cre(fonts_.hyphenationDirectory + '/'));
    HyphMan::setDataLoader(
            new CheckedHyphenationLoader(fonts_.excludedHyphenation, fonts_.compiledHyphenation));
    for (const auto *name : engineHyphenationPatterns) {
        if (QFileInfo::exists(fonts_.hyphenationDirectory + '/' + name))
            continue;
        auto *algorithmic = new HyphDictionary(HDT_ALGORITHM, cre(name), cre(name), cre(name));
        if (!HyphMan::addDictionaryItem(algorithmic))
            delete algorithmic;
    }
    fontMan->SetKerningMode(KERNING_MODE_HARFBUZZ);
    fontMan->SetHintingMode(HINTING_MODE_DISABLED);
    fontsReady = true;
    activeFonts = fonts_;
    return true;
}

// A layout key only needs to detect changed font contents. For files outside
// the verified bundle, include the length and CRC-32 of the entire file.
static QByteArray layoutFontChecksum(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QByteArray buffer(64 * 1024, Qt::Uninitialized);
    uLong crc = crc32(0L, Z_NULL, 0);
    qint64 size = 0;
    for (;;) {
        const auto count = file.read(buffer.data(), buffer.size());
        if (count < 0)
            return {};
        if (!count)
            return QByteArray::number(size) + ':' + QByteArray::number(quint32(crc), 16);
        crc = crc32(crc, reinterpret_cast<const Bytef *>(buffer.constData()), uInt(count));
        size += count;
    }
}

// The font manager and its registered files are shared by every live document.
QString EngineDocument::layoutFontDigest() const
{
    if (!fontsReady || !registeredFontDigest.isEmpty())
        return registeredFontDigest;
    QCryptographicHash catalog(QCryptographicHash::Sha256);
    QStringList files;
    for (const auto &font : readingFonts)
        files.append(font.files);
    files.append(activeFonts.fallbackFiles);
    for (const auto &path : files) {
        auto digest = activeFonts.verifiedFontDigests.value(path);
        if (digest.isEmpty())
            digest = layoutFontChecksum(path);
        catalog.addData(digest + '\n');
    }
    registeredFontDigest = QString::fromLatin1(catalog.result().toHex());
    return registeredFontDigest;
}

void EngineDocument::prepareLayoutFonts()
{
    // The first page estimate needs the checksums even on a book with
    // no saved position. They live as long as this font manager.
    if (!fontCatalog().isEmpty())
        layoutFontDigest();
}

QStringList EngineDocument::fontFaces()
{
    if (!initializeFonts())
        return {};
    // The list leaves out document fonts. Global faces are registered only
    // when the shared font manager starts, so the list holds until it closes.
    if (fontFacesReady)
        return readingFontFaces;
    lString32Collection faces;
    fontMan->getFaceList(faces);
    QStringList result;
    for (int i = 0; i < faces.length(); ++i)
        result.append(qstring(faces[i]));
    result.removeDuplicates();
    result.sort(Qt::CaseInsensitive);
    readingFontFaces = result;
    fontFacesReady = true;
    return result;
}

QVector<ReadingFont> EngineDocument::fontCatalog()
{
    if (!initializeFonts())
        return {};
    if (fontCatalogReady)
        return readingFontCatalog;
    const auto faces = fontFaces();
    QVector<ReadingFont> result;
    for (const auto &font : readingFonts)
        if (faces.contains(font.family))
            result.append(font);
    for (const auto &family : faces) {
        if (family != "Noto Serif" && family != monospaceFontFace && family != mathFontFace
            && !family.startsWith("Noto Serif CJK "))
            continue;
        bool present = false;
        for (const auto &font : result)
            present |= font.family == family;
        if (present)
            continue;
        QStringList files;
        for (const auto &file : fonts_.fallbackFiles) {
            const auto name = QFileInfo(file).fileName();
            if ((family == "Noto Serif" && name.startsWith("NotoSerif-"))
                || (family == monospaceFontFace && name.startsWith("IBMPlexMono-"))
                || (family == mathFontFace && name.startsWith("NotoSansMath-"))
                || (family.startsWith("Noto Serif CJK ") && name == "NotoSerifCJK-Regular.ttc")) {
                files.append(file);
            }
        }
        if (!files.isEmpty()) {
            result.append({ family, files, FontOrigin::Interface, {}, {} });
        }
    }
    readingFontCatalog = result;
    fontCatalogReady = true;
    return result;
}

void EngineDocument::setDocumentCache(QString directory, QByteArray fingerprint, QByteArray policy,
                                      qint64 bytes)
{
    cacheDirectory_ = std::move(directory);
    cacheFingerprint_ = std::move(fingerprint);
    // Parsed pages from older density, image and double-scaled line-height
    // policies must not survive these renderer changes. The density is fixed by the host
    // before any document opens and is shared by the main reader and previews.
    cachePolicy_ = std::move(policy) + ":css-density-leading-v1:page-layout-v2:line-height-v3:"
            + QByteArray::number(readingPpi.load());
    cacheBytes_ = bytes;
}

QByteArray EngineDocument::documentCachePolicy() const
{
    // Detect CSS edits for cache reuse only. User CSS is never an installation asset.
    if (userStyleSheet_.isEmpty()) {
        return cachePolicy_;
    }
    if (!policy_.isEmpty() && policySheet_.isSharedWith(userStyleSheet_)
        && policyBase_ == cachePolicy_)
        return policy_;
    policySheet_ = userStyleSheet_;
    policyBase_ = cachePolicy_;
    policy_ = cachePolicy_ + ":user-css-v1:"
            + QCryptographicHash::hash(userStyleSheet_, QCryptographicHash::Sha256).toHex();
    return policy_;
}

int EngineDocument::parserFormat() const
{
    if (!source_ || !source_->singleDocument())
        return epubCacheFormat;
    switch (source_->resources->format()) {
    case ResourceCache::Format::FictionBook:
        return fictionBookCacheFormat;
    case ResourceCache::Format::PlainText:
        return plainTextCacheFormat;
    default:
        return markdownCacheFormat;
    }
}

quint32 EngineDocument::parsedBookChecksum(int format) const
{
    return documentCacheChecksum(documentCachePolicy() + ":bionic-v3:" + bionic_.toUtf8(),
                                 domVersion_, format);
}

bool EngineDocument::saveDocumentCache()
{
    if (!engine_ || cacheDirectory_.isEmpty() || cacheFingerprint_.isEmpty()
        || !resourceError().isEmpty() || !pages())
        return false;
    // Only a document opened under this book's key may write that key's file.
    const auto name = engine_->getDocProps()->getStringDef(DOC_PROP_FILE_NAME, "");
    if (QString::fromUtf8(UnicodeToUtf8(name).c_str()) != documentCacheName(cacheFingerprint_))
        return false;
    auto *document = engine_->getDocument();
    DocumentCacheScope cache(cacheDirectory_);
    if (!cache.enabled())
        return false;
    // The no-argument update serializes even a clean cache. Keep that path for
    // creation and dirty documents; an existing clean cache needs no update.
    if ((!document->hasCacheFile() || document->isCacheFileStale())
        && engine_->updateCache() != CR_DONE)
        return false;
    if (document->hasCacheFile()) {
        if (!document->updateCacheFileName())
            return false;
        ldomDocCache::removeObsolete(name, document->getCacheFilePath());
    }
    cachedCopyKey_.clear();
    return true;
}

bool EngineDocument::saveDocumentCacheStep(int milliseconds)
{
    // A completed Hybrid build owns the cache even while the chapter is
    // still visible. A turn can adopt it between two steps.
    if (fullDocumentReady())
        return full_->saveDocumentCacheStep(milliseconds);
    // The same book and key as saveDocumentCache(); a step that cannot write
    // leaves the rest to it.
    if (!engine_ || cacheDirectory_.isEmpty() || cacheFingerprint_.isEmpty()
        || !resourceError().isEmpty() || !pages())
        return true;
    const auto name = engine_->getDocProps()->getStringDef(DOC_PROP_FILE_NAME, "");
    if (QString::fromUtf8(UnicodeToUtf8(name).c_str()) != documentCacheName(cacheFingerprint_))
        return true;
    auto *document = engine_->getDocument();
    if (document->koblazeCacheMapped() && !document->isCacheFileStale())
        return true;
    DocumentCacheScope cache(cacheDirectory_);
    if (!cache.enabled())
        return true;
    // The engine saves in stages and goes on where the last step ended. The
    // first step only creates and maps the file; the next ones write it.
    CRTimerUtil limit(milliseconds);
    if (!document->koblazeCacheMapped()) {
        const auto mapped = engine_->swapToCache(limit);
        if (mapped != CR_TIMEOUT)
            return true;
        document->setCacheFileStale(true);
        return false;
    }
    const auto result = engine_->updateCache(limit);
    if (result == CR_TIMEOUT)
        return false;
    if (result != CR_DONE)
        return true;
    if (document->hasCacheFile()) {
        if (!document->updateCacheFileName())
            return true;
        ldomDocCache::removeObsolete(name, document->getCacheFilePath());
    }
    return true;
}

QString chapterCacheFile(const QString &directory, const QByteArray &digest,
                         const QString &temporary, qint64 size)
{
    if (size < 0 || size > DocumentCacheScope::maxBytes || digest.isEmpty())
        return {};
    DocumentCacheScope cache(directory, !temporary.isEmpty());
    if (!cache.enabled())
        return {};
    const auto path = ldomDocCache::koblazeChapters(
            Utf8ToUnicode(lString8(documentCacheName(digest).toUtf8().constData())),
            Utf8ToUnicode(lString8(temporary.toUtf8().constData())), lUInt32(size));
    return QString::fromUtf8(UnicodeToUtf8(path).c_str());
}

bool EngineDocument::removeDocumentCache(bool allBooks)
{
    const auto directory = cacheDirectory_;
    const auto name = documentCacheName(cacheFingerprint_);
    if (directory.isEmpty() || QFileInfo(directory).isSymLink() || (!allBooks && name.isEmpty()))
        return false;
    // A mapped document keeps its cache file open and writes to it. Every
    // document of the book goes first, the parked whole-book build too.
    building_.reset();
    dropSideDocuments();
    full_.reset();
    retired_.clear();
    cache_.clear();
    searchText_.reset();
    sourceIndex_.reset();
    engine_.reset();
    if (allBooks)
        return QDir(directory).removeRecursively();
    // Not DocumentCacheScope: eviction also works when free space is low.
    const auto path = directory.toUtf8();
    if (!ldomDocCache::init(Utf8ToUnicode(lString8(path.constData())),
                            DocumentCacheScope::maxBytes))
        return false;
    const bool removed =
            ldomDocCache::koblazeRemove(Utf8ToUnicode(lString8(name.toUtf8().constData())));
    ldomDocCache::close();
    return removed;
}

FontWeightAxis EngineDocument::weightAxis() const
{
    return fontWeightAxis(readingFonts, face_);
}

FontOpticalSizeAxis EngineDocument::opticalSizeAxis() const
{
    return fontOpticalSizeAxis(readingFonts, face_);
}

bool EngineDocument::fastShaping() const
{
    if (shapingOverride_ >= 0)
        return shapingOverride_ != 0;
    if (!slices())
        return shapingText_ >= fastShapingMinimum;
    // One long layout of a chapter fills the caches and then uses them.
    const int laidOut = sliceForcedEnd_ > 0 ? sliceForcedEnd_ - sliceFirst_ : sliceReach();
    return qMin(shapingText_, laidOut) >= fastSliceShapingMinimum;
}

void EngineDocument::activateFastShaping() const
{
    const bool fast = fastShaping();
    koblazeSetPairKerning(fast);
    koblazeSetWordWidths(fast);
    koblazeSetWordPairs(fast);
    koblazeSetPlainJoiner(fast);
}

void EngineDocument::configureFontParameters(const FontWeightAxis &axis,
                                             const FontOpticalSizeAxis &optical)
{
    // Resolve the axes once per appearance. Looking up the family for every
    // page would normalize font names even on a page cache hit.
    renderOpticalSize_ = optical.available() ? opticalSize_ : 0;
    renderWeight_ = axis.available() ? (bionic_ == "off" ? axisWeight_ : axis.defaultValue) : 400;
    if (normalizeLightWeights_ && axis.available())
        renderWeight_ = qMax(renderWeight_, qMin(400, axis.maximum));
    activateFontParameters();
}

void EngineDocument::activateFontParameters() const
{
    activateFastShaping();
    // CREngine shares font parameters across documents. Restore this document's
    // values before layout or drawing so previews cannot change another book.
    LVRendSetFontOpticalSize(renderOpticalSize_);
    LVRendSetBaseFontWeight(renderWeight_);
}

int EngineDocument::textHeight() const
{
    const int limit = verticalMarginLimitPixels(size_.height(), pixels_, spacing_);
    return size_.height() - qMin(topMargin_, limit) - qMin(bottomMargin_, limit);
}

void EngineDocument::resizePage()
{
    const int limit = verticalMarginLimitPixels(size_.height(), pixels_, spacing_);
    engine_->resizePage(
            size_.width(), size_.height(),
            lvRect(margin_, qMin(topMargin_, limit), margin_, qMin(bottomMargin_, limit)));
}

void EngineDocument::configure(QSize size, const QJsonObject &settings)
{
    auto saved = settings;
    appearance::migrateLineSpacing(saved);
    // Outline thickness must not affect layout-time italic overhang measurements.
    setExtraFontWeight(0);
    searchText_.reset();
    sourceIndex_.reset();
    nativePositions_.reset();
    epubCfi_.reset();
    contentsIndex_ = {};
    graphIndex_ = {};
    engine_.reset();
    alternateViewport_ = {};
    layoutPpi_ = readingPpi.load();
    layoutCss_ = userStyleSheet_;
    anchor_.clear();
    noteReference_.clear();
    pageAnchor_ = false;
    contents_.clear();
    graph_.clear();
    externalChapters_ = false;
    totalWords_ = -1;
    countedRange_ = {};
    rangeWords_ = {};
    nativeLocation_ = saved.value("imported_native_location").toString();
    cache_.clear();
    spareImage_ = {};
    damage_.clear();
    size_ = size;
    darkMode_ = saved.value("dark_mode").toBool(false);
    imageInversion_.clear();
    inpageFootnotes_ = saved.value("inpage_footnotes").toBool(false);
    keepFootnotesTogether_ = saved.value("keep_footnotes_together").toBool();
    hideNonlinearFragments_ = saved.value("hide_nonlinear_fragments").toBool(false);
    const auto normalization = appearance::normalizationSettings(saved);
    normalizeTextColors_ = normalization.value("normalize_text_colors").toBool();
    normalizeLightWeights_ = normalization.value("normalize_light_weights").toBool();
    normalizeBlankPages_ = normalization.value("normalize_blank_pages").toBool();
    normalizeBodyFontSize_ = normalization.value("normalize_body_font_size").toBool();
    normalizePageMargins_ = normalization.value("normalize_page_margins").toBool();
    normalizeWrapperMargins_ = normalization.value("normalize_wrapper_margins").toBool();
    reduceChapterSpacing_ = normalization.value("reduce_chapter_spacing").toBool();
    verticalSpacing_ = appearance::verticalSpacingMode(saved.value("vertical_justification"));
    verticalSpacingScope_ = appearance::verticalSpacingScope(saved.value("vertical_spacing_scope"));
    wordSpacing_ = saved.value("word_spacing").toInt(100);
    if (!appearance::validWordSpacing(wordSpacing_))
        wordSpacing_ = 100;
    justificationTracking_ = saved.value("justification_tracking").toInt(0);
    if (!appearance::validTracking(justificationTracking_))
        justificationTracking_ = 0;
    widowsOrphans_ = saved.value("widows_orphans").toString("publisher");
    if (!appearance::validWidowsOrphans(widowsOrphans_))
        widowsOrphans_ = "publisher";
    pixels_ = qBound(minimumFontPixels(), saved.value("font_pixels").toInt(defaultFontPixels()),
                     maximumFontPixels());
    spacing_ = qBound(minimumLineSpacing, saved.value("line_spacing").toInt(defaultLineSpacing),
                      maximumLineSpacing);
    paragraphSpacing_ = appearance::paragraphSpacing(saved.value("paragraph_spacing"));
    paragraphIndent_ = appearance::paragraphIndent(saved.value("paragraph_indent"));
    skipOpeningIndent_ = saved.value("paragraph_indent_skip_opening").toBool(true);
    margin_ = qBound(0, saved.value("margin_pixels").toInt(defaultMarginPixels()),
                     pageMarginBound(size.width()));
    topMargin_ =
            qBound(0, saved.value("top_margin_pixels").toInt(defaultVerticalMarginPixels(margin_)),
                   pageMarginBound(size.width()));
    bottomMargin_ = qBound(
            0, saved.value("bottom_margin_pixels").toInt(defaultVerticalMarginPixels(margin_)),
            pageMarginBound(size.width()));
    const auto hyphenation = saved.value("hyphenation");
    hyphenation_ = hyphenation.isBool() ? (hyphenation.toBool() ? "auto" : "off")
                                        : hyphenation.toString("off");
    if (hyphenation_ != "auto" && hyphenation_ != "on" && hyphenation_ != "off")
        hyphenation_ = "off";
    weight_ = qBound(0, saved.value("weight_steps").toInt(0), 12);
    bionic_ = saved.value("bold_reading").toString("off");
    const auto beautifier = appearance::beautifierSettings(saved);
    beautifierInitials_ = beautifier.value("beautifier_initials").toBool();
    beautifierSpacing_ = beautifier.value("beautifier_spacing").toBool();
    beautifierIndent_ = beautifier.value("beautifier_indent").toBool();
    // Preserve enabled Bionic reading from the retired thickness mode.
    if (bionic_ == "synthetic")
        bionic_ = "bold";
    if (bionic_ != "bold")
        bionic_ = "off";
    face_ = saved.value("font_face").toString(defaultFontFace);
    if (face_ == "KF Libron")
        face_ = defaultFontFace;
    alignment_ = saved.value("text_alignment").toString("left");
    if (!validAlignment(alignment_))
        alignment_ = "publisher";
    const auto faces = fontFaces();
    for (size_t index = 0; index < fallbackFaces_.size(); ++index) {
        const auto family = saved.value(appearance::fallbackFontKeys[index]).toString();
        fallbackFaces_[index] = faces.contains(family) ? family : QString();
    }
    defaultFace_ = saved.value("default_font_face").toString(defaultFontFace);
    if (!faces.contains(defaultFace_))
        defaultFace_ = defaultFontFace;
    if (!face_.isEmpty() && !faces.contains(face_))
        face_ = defaultFace_;
    const auto axis = weightAxis();
    axisWeight_ = axis.available()
            ? qBound(axis.minimum, saved.value("font_weight").toInt(defaultVariableFontWeight),
                     axis.maximum)
            : saved.value("font_weight").toInt(defaultVariableFontWeight);
    const auto optical = opticalSizeAxis();
    const double savedOptical = saved.value("font_optical_size").toDouble();
    opticalSize_ = normalizedOpticalSize(optical, savedOptical);
    configureFontParameters(axis, optical);
    chapterStartsSpread_ = saved.value("chapter_starts_spread").toBool(false);
    twoColumnsLandscape_ = saved.value("two_columns_landscape").toBool(false);
    columns_ = twoColumnsLandscape_ ? (size.width() > size.height() ? 2 : 1)
                                    : qBound(1, saved.value("columns").toInt(1), 2);
    columnSpacing_ = qBound(0, saved.value("column_spacing").toInt(readingPixels(60)),
                            maximumLegacyColumnSpacingPixels());
    columnSpacingPercent_ = saved.value("column_spacing_percent").toInt(0);
    if (columnSpacingPercent_ < 100 || columnSpacingPercent_ > 300)
        columnSpacingPercent_ = 0;
    if (columnSpacingPercent_)
        columnSpacing_ = qRound(pixels_ * columnSpacingPercent_ / 100.0);
    smartJustification_ = saved.value("smart_justification").toBool();
    hangingPunctuation_ = saved.value("hanging_punctuation").toBool(false);
    ruledLines_ = appearance::ruledLines(saved.value("ruled_lines"));
    ruledShade_ = appearance::ruledLinesShade(saved.value("ruled_lines_shade"));
    ruledWidth_ = appearance::ruledLinesWidth(saved.value("ruled_lines_width"));
    ruledOffset_ = appearance::ruledLinesOffset(saved.value("ruled_lines_offset"));
    spineNames_.clear();
    spineLocations_.clear();
    spineOccurrences_.clear();
    printedPages_.clear();
    printedBySpine_.clear();
    orderedPrintedMarkers_.clear();
    landmarks_.clear();
    engine_ = std::make_unique<ColumnView>();
    engine_->setHangingPunctuation(hangingPunctuation_);
    engine_->setColumns(columns_);
    engine_->setColumnSpacing(columnSpacing_);
    // CREngine defaults to a 72-pixel cap. Use the same physical limits as the controls.
    // Normalize body text size moves the root between half and twice the
    // reading size; the reading size itself keeps the control's limits.
    engine_->setMinFontSize(minimumFontPixels() / 2);
    engine_->setMaxFontSize(maximumFontPixels() * 2);
    // Keep normal word spacing when fitting a line. CREngine otherwise allows
    // spaces to shrink to half width, including in left-aligned paragraphs.
    auto properties = LVCreatePropsContainer();
    properties->setInt(PROP_FORMAT_MIN_SPACE_CONDENSING_PERCENT, 100);
    properties->setInt(PROP_FORMAT_SPACE_WIDTH_SCALE_PERCENT, wordSpacing_);
    properties->setInt(PROP_FORMAT_MAX_ADDED_LETTER_SPACING_PERCENT, justificationTracking_);
    properties->setInt(PROP_FLOATING_PUNCTUATION, hangingPunctuation_);
    properties->setInt(PROP_RENDER_BLOCK_RENDERING_FLAGS, blockRenderingFlags());
    // CSS already sizes images against the reading font. The engine's legacy
    // zoom would enlarge them a second time, including inline equations.
    properties->setInt(PROP_IMG_SCALING_ZOOMIN_INLINE_MODE, 0);
    properties->setInt(PROP_IMG_SCALING_ZOOMIN_BLOCK_MODE, 0);
    // CREngine's CSS pixel is 1/96 inch. The reading font and margins already
    // use physical screen pixels, so only CSS lengths and images scale here.
    properties->setInt(PROP_FONT_BASE_WEIGHT, LVRendGetBaseFontWeight());
    properties->setInt(PROP_FONT_LIGHT_WEIGHTS,
                       face_.isEmpty() && !normalizeLightWeights_ ? FONT_LIGHT_WEIGHTS_FALLBACK
                                                                  : FONT_LIGHT_WEIGHTS_REGULAR);
    properties->setInt(PROP_RENDER_DPI, readingPpi.load());
    properties->setInt(PROP_RENDER_SCALE_FONT_WITH_DPI, 0);
    properties->setString(PROP_FALLBACK_FONT_FACES, lString8(fallbackFontFaces));
    // A saved position is an XPointer, whose form depends on the DOM version.
    // Keep the version that wrote it, so that it still resolves after an engine
    // update. States without the field were written at 20260812.
    domVersion_ = saved.value("position").toString().isEmpty()
            ? gDOMVersionCurrent
            : saved.value("dom_version").toInt(20260812);
    if (domVersion_ <= 0 || domVersion_ > gDOMVersionCurrent)
        domVersion_ = gDOMVersionCurrent;
    properties->setInt(PROP_REQUESTED_DOM_VERSION, domVersion_);
    // Non-linear content, such as footnote asides and linear="no" spine items,
    // gets its own pages so that page turns can skip it.
    properties->setInt(PROP_NONLINEAR_PAGEBREAK, 1);
    // CREngine collects footnote links only to place notes on the page. Without
    // page notes the links would also keep table rows taller than a page from
    // breaking between lines, and the page break would cut through a line.
    properties->setBool(PROP_FOOTNOTES, inpageFootnotes_);
    // Loading the dictionaries forces algorithmic hyphenation and ignores lang
    // attributes. Use each language's rules instead. Hyphenation itself stays
    // under the CSS hyphens property.
    properties->setInt(PROP_TEXTLANG_HYPHENATION_ENABLED, 1);
    properties->setInt(PROP_TEXTLANG_HYPH_FORCE_ALGORITHMIC, 0);
    properties->setInt(PROP_TEXTLANG_EMBEDDED_LANGS_ENABLED, 1);
    properties->setString(PROP_TEXTLANG_MAIN_LANG, lString8(TEXTLANG_DEFAULT_MAIN_LANG));
    // The ignore-font-names flag, then the generic families in the order of
    // css_font_family_t: serif, sans-serif, cursive, fantasy, monospace, math,
    // emoji and fangsong. Empty entries keep the engine's choice.
    properties->setString(PROP_FONT_FAMILY_FACES,
                          lString8(QString("|||||%1|%2||")
                                           .arg(monospaceFontFace, mathFontFace)
                                           .toUtf8()
                                           .constData()));
    engine_->propsApply(properties);
    engine_->setViewMode(DVM_PAGES, 1);
    engine_->setVerticalSpacing(verticalSpacing_ == "center"           ? 2
                                        : verticalSpacing_ == "expand" ? 1
                                                                       : 0,
                                verticalSpacingScope_ == "protection");
    engine_->setDefaultFontFace(
            lString8((face_.isEmpty() ? QString(defaultFontFace) : face_).toUtf8().constData()));
    engine_->setFontSize(rootFontPixels());
    // CSS sets the line height; the engine must not multiply it again.
    engine_->setDefaultInterlineSpace(100);
    engine_->setPageHeaderInfo(0);
    engine_->setShowCover(false);
    engine_->setBackgroundColor(0xffffff);
    engine_->setTextColor(0);
    resizePage();
}

int EngineDocument::page() const
{
    return engine_ ? engine_->getCurPage() : 0;
}

int EngineDocument::pages() const
{
    if (sliceLookAheadHidden_ && visiblePages_ > 0)
        return visiblePages_;
    return engine_ ? engine_->getPageCount() : 0;
}

QString EngineDocument::title() const
{
    return engine_ ? qstring(engine_->getTitle()) : QString();
}

QString EngineDocument::author() const
{
    return engine_ ? qstring(engine_->getAuthors()) : QString();
}

QImage EngineDocument::coverImage(QSize maximumSize, const QString &preferredPath,
                                  QString *usedPath, bool preferEmbedded) const
{
    if (usedPath)
        usedPath->clear();
    if (maximumSize.isEmpty()
        || qint64(maximumSize.width()) * maximumSize.height() > 4 * 1024 * 1024) {
        return {};
    }
    const auto decode = [maximumSize](LVStreamRef stream) -> QImage {
        if (stream.isNull()) {
            return {};
        }
        const auto length = stream->GetSize();
        if (!length || length > ResourceCache::budgetBytes) {
            return {};
        }
        // A resource stream can decode a placeholder while its image is deferred.
        // Copy the cover bytes before rendering an image that must outlive the book.
        auto bytes = LVCreateMemoryStream(stream);
        if (bytes.isNull()) {
            return {};
        }
        auto cover = LVCreateStreamImageSource(bytes);
        // Unrecognised formats produce a dummy image with no source stream.
        // It must not prevent the next cover source from being tried.
        if (cover.isNull() || !cover->GetSourceStream() || cover->GetWidth() <= 0
            || cover->GetHeight() <= 0) {
            return {};
        }
        if (quint64(cover->GetWidth()) * quint64(cover->GetHeight()) > imagePixelLimit) {
            return {};
        }
        auto size = QSize(cover->GetWidth(), cover->GetHeight());
        if (size.width() > maximumSize.width() || size.height() > maximumSize.height()) {
            size.scale(maximumSize, Qt::KeepAspectRatio);
        }
        if (size.isEmpty()) {
            return {};
        }
        QImage image(size, QImage::Format_RGB32);
        if (image.isNull()) {
            return {};
        }
        PageDrawBuffer buffer(image, false, true, false);
        buffer.Clear(0x00ffffff); // Opaque white in Blaze's inverted alpha format.
        buffer.Draw(cover, 0, 0, size.width(), size.height(), false);
        // CREngine leaves the high byte unused; Qt RGB32 requires opaque pixels.
        const int width = image.width(), height = image.height();
        for (int y = 0; y < height; ++y) {
            auto *pixels = reinterpret_cast<quint32 *>(image.scanLine(y));
            for (int x = 0; x < width; ++x) {
                pixels[x] |= 0xff000000U;
            }
        }
        return image;
    };
    const auto embedded = [&] {
        return engine_ ? decode(engine_->getCoverPageImageStream()) : QImage();
    };
    if (preferEmbedded) {
        const auto image = embedded();
        if (!image.isNull())
            return image;
    }
    if (!preferredPath.isEmpty()) {
        const auto image = decode(LVOpenFileStream(cre(preferredPath).c_str(), LVOM_READ));
        if (!image.isNull()) {
            if (usedPath)
                *usedPath = preferredPath;
            return image;
        }
    }
    return preferEmbedded ? QImage() : embedded();
}

QString EngineDocument::position() const
{
    return engine_ ? anchor_ : QString();
}

bool EngineDocument::go(int page)
{
    if (!engine_ || page < 0 || page >= pages())
        return false;
    lastTurn_ = 0;
    // goToPage updates its bookmark before marking the position initialized.
    // Resolve the lazy initial/restored position first, or it can reset this jump.
    engine_->getCurPage();
    // goToPage would look up the bookmark of the page, and this would look
    // it up again. In a large book each lookup walks the book from its root.
    const bool moved = engine_->goToPage(page, false, false);
    ldomXPointer reference;
    auto bookmark = engine_->readingBookmark(page, &reference);
    engine_->setBookmark(bookmark);
    if (moved) {
        anchor_ = qstring(bookmark.toString());
        noteReference_ = qstring(reference.toString());
        pageAnchor_ = true;
    }
    trim();
    return moved;
}

int EngineDocument::turnTarget(int from, int delta) const
{
    if (!engine_ || !delta || from < 0 || from >= pages())
        return from;
    const int flow = engine_->getPageFlow(from), step = delta > 0 ? 1 : -1;
    int page = from;
    for (int turns = qAbs(delta); turns > 0; --turns) {
        int next = page + step;
        // When hiding, stay in the linear text or the non-linear section already open.
        while (hideNonlinearFragments_ && next >= 0 && next < pages()
               && engine_->getPageFlow(next) != 0 && engine_->getPageFlow(next) != flow)
            next += step;
        if (next < 0 || next >= pages())
            break;
        page = next;
    }
    return page;
}

bool EngineDocument::goTo(const QString &requested, const QString &noteReference)
{
    const auto position = source_ ? source_->mapPosition(requested) : requested;
    lastTurn_ = 0;
    const QString prefix = QStringLiteral("#_doc_fragment_");
    const bool printed = position.startsWith(prefix);
    const int item = printed ? position.mid(prefix.size()).section('_', 0, 0).toInt()
                             : spineItemIndex(position);
    if (engine_ && windowFirst_ >= 0 && slicePages_ > 0 && item >= 0
        && (item < windowFirst_ || item > windowLast_)) {
        // A saved position may refer to text that has changed. Resolve it in
        // the spare chapter before replacing the page on screen.
        const auto unit = unitFrom(item);
        auto *next = openAhead(unit.first, {}, unit.second);
        if (!next || item < next->windowFirst_ || item > next->windowLast_
            || !next->goTo(position, noteReference))
            return false;
        const qint64 loadMs = next->windowLoadMs_;
        if (!adoptAhead(unit.first, unit.second))
            return false;
        windowLoadMs_ = loadMs;
        return true;
    }
    if (printed) {
        if (!engine_ || !showSpineItemOf(QString("/body/DocFragment[%1]").arg(item + 1)))
            return false;
        auto *doc = engine_->getDocument();
        const auto id = cre(position.mid(1));
        auto *target = doc->getNodeById(doc->findAttrValueIndex(id.c_str()));
        if (!target)
            return false;
        ldomXPointerEx pointer(target, 0);
        {
#ifdef KOBLAZE_SOURCE_TEXT
            // Only publisher-hidden markers need a nearby text anchor.
            // Leave source-text mode before goTo() lays out the destination.
            const KoblazeSourceText sourceText(slices() ? doc : nullptr);
#endif
            if (!pointer.isVisible()) {
                const auto fragment = [](ldomNode *node) {
                    while (node && !node->isNodeName("DocFragment"))
                        node = node->getParentNode();
                    return node;
                };
                auto *chapter = fragment(target);
                if (!pointer.nextVisibleText() || fragment(pointer.getNode()) != chapter) {
                    pointer = ldomXPointerEx(target, 0);
                    if (!pointer.prevVisibleText() || fragment(pointer.getNode()) != chapter)
                        return false;
                    pointer.setOffset(pointer.getNode()->getText().length());
                }
            }
        }
        return goTo(qstring(pointer.toString()));
    }
    if (!engine_ || !showSpineItemOf(position))
        return false;
    auto *document = engine_->getDocument();
    ldomXPointerEx pointer(document->createXPointer(cre(position)));
    if (pointer.isNull())
        return false;
#ifdef KOBLAZE_SOURCE_TEXT
    if (slices()) {
        // Check the publisher's style before moving the current slice.
        // A visible passage may still be outside the part laid out on screen.
        const KoblazeSourceText sourceText(document);
        if (!pointer.isVisible())
            return false;
    }
#endif
    const int slice = sliceFirst_;
    if (!showSliceOf(position) || !hasLayout(pointer)) {
        // The search can end in another slice. Keep the position on its page.
        // An interrupted layout has no pages, and resumeLayout() needs the
        // position from before.
        if (sliceFirst_ != slice && !layoutInterrupted_)
            go(page());
        return false;
    }
    const int column = inpageFootnotes_ && !noteReference.isEmpty()
            ? engine_->noteColumn(pointer, document->createXPointer(cre(noteReference)))
            : -1;
    if (column < 0) {
        engine_->goToBookmark(pointer);
        noteReference_.clear();
    } else {
        engine_->getCurPage();
        engine_->goToPage(engine_->screenOfColumn(column), false, false);
        engine_->setBookmark(pointer);
        noteReference_ = noteReference;
    }
    anchor_ = position;
    pageAnchor_ = false;
    trim();
    return true;
}

bool EngineDocument::style(int pixels, int spacing)
{
    return style(pixels, spacing, face_, margin_);
}

bool EngineDocument::style(int pixels, int spacing, const QString &face, int margin)
{
    return style(pixels, spacing, face, margin, alignment_);
}

bool EngineDocument::style(int pixels, int spacing, const QString &face, int margin,
                           const QString &alignment)
{
    return applyAppearance(
            kobalt::appearance::Patch(kobalt::qt::object({ { "font_pixels", pixels },
                                                           { "line_spacing", spacing },
                                                           { "font_face", face },
                                                           { "margin_pixels", margin },
                                                           { "text_alignment", alignment } })));
}

QString EngineDocument::fontResizePosition() const
{
    // A previous rotation or spacing change may have put earlier text on
    // this page. Never replace an explicit destination or use a neighbouring
    // page's fallback bookmark on a page without text.
    if (pageAnchor_ && noteReference_.isEmpty() && engine_ && !layoutInterrupted_) {
        const int shown = page();
        auto first = engine_->readingBookmark(shown);
        if (!first.isNull() && first.isText() && engine_->placedPage(first) == shown)
            return qstring(first.toString());
    }
    return position();
}

bool EngineDocument::applyAppearance(const appearance::Patch &patch, QSize size,
                                     OpeningProgress progress)
{
    if (!updateAppearance(patch, size, std::move(progress), AppearanceAction::Apply))
        return false;
    if (!fullFailed_.isEmpty() && fullFailed_ != fullDocumentKey(settingsState())) {
        fullFailed_.clear();
        fullMemoryLimited_ = false;
    }
    return true;
}

bool EngineDocument::updateAppearance(const appearance::Patch &patch, QSize size,
                                      OpeningProgress progress, AppearanceAction action)
{
    const auto &settings = patch.fields();
    const int pixels = settings.value("font_pixels").toInt(pixels_);
    const int spacing = settings.value("line_spacing").toInt(spacing_);
    const int paragraphSpacing = settings.contains("paragraph_spacing")
            ? appearance::paragraphSpacing(settings.value("paragraph_spacing"))
            : paragraphSpacing_;
    if (settings.contains("paragraph_spacing")
        && settings.value("paragraph_spacing") != paragraphSpacing)
        return false;
    const int paragraphIndent = settings.contains("paragraph_indent")
            ? appearance::paragraphIndent(settings.value("paragraph_indent"))
            : paragraphIndent_;
    if (settings.contains("paragraph_indent")
        && settings.value("paragraph_indent") != paragraphIndent)
        return false;
    if (settings.contains("paragraph_indent_skip_opening")
        && !settings.value("paragraph_indent_skip_opening").isBool())
        return false;
    const bool skipOpeningIndent =
            settings.value("paragraph_indent_skip_opening").toBool(skipOpeningIndent_);
    for (const auto *key : appearance::normalizationKeys)
        if (settings.contains(key) && !settings.value(key).isBool())
            return false;
    const bool beautifierInitials =
            settings.value("beautifier_initials").toBool(beautifierInitials_);
    const bool beautifierSpacing = settings.value("beautifier_spacing").toBool(beautifierSpacing_);
    const bool beautifierIndent = settings.value("beautifier_indent").toBool(beautifierIndent_);
    const int margin = settings.value("margin_pixels").toInt(margin_);
    const int topMargin = settings.value("top_margin_pixels").toInt(topMargin_);
    const int bottomMargin = settings.value("bottom_margin_pixels").toInt(bottomMargin_);
    const int weight = settings.value("weight_steps").toInt(weight_);
    const auto bionic = settings.value("bold_reading").toString(bionic_);
    const auto face = settings.value("font_face").toString(face_);
    const auto defaultFace = settings.value("default_font_face").toString(defaultFace_);
    auto fallbackFaces = fallbackFaces_;
    for (size_t index = 0; index < fallbackFaces.size(); ++index) {
        fallbackFaces[index] =
                settings.value(appearance::fallbackFontKeys[index]).toString(fallbackFaces[index]);
        if (!fallbackFaces[index].isEmpty() && !fontFaces().contains(fallbackFaces[index]))
            return false;
    }
    const auto axis = fontWeightAxis(readingFonts, face);
    const int requestedAxisWeight = settings.value("font_weight").toInt(axisWeight_);
    const int axisWeight = axis.available()
            ? qBound(axis.minimum, requestedAxisWeight, axis.maximum)
            : requestedAxisWeight;
    const auto optical = fontOpticalSizeAxis(readingFonts, face);
    const double requestedOptical = settings.value("font_optical_size").toDouble(opticalSize_);
    if (!std::isfinite(requestedOptical) || requestedOptical < 0)
        return false;
    const double opticalSize = normalizedOpticalSize(optical, requestedOptical);
    const bool opticalChanged = opticalSize != opticalSize_;
    const bool axisChanged = axis.available() && axisWeight != axisWeight_;
    const auto alignment = settings.value("text_alignment").toString(alignment_);
    const auto hyphenation = settings.value("hyphenation").toString(hyphenation_);
    const bool dark = settings.value("dark_mode").toBool(darkMode_);
    const bool inpageFootnotes = settings.value("inpage_footnotes").toBool(inpageFootnotes_);
    const bool keepFootnotesTogether =
            settings.value("keep_footnotes_together").toBool(keepFootnotesTogether_);
    const bool hideNonlinear =
            settings.value("hide_nonlinear_fragments").toBool(hideNonlinearFragments_);
    const bool normalizeTextColors =
            settings.value("normalize_text_colors").toBool(normalizeTextColors_);
    const bool normalizeLightWeights =
            settings.value("normalize_light_weights").toBool(normalizeLightWeights_);
    const bool normalizeBlankPages =
            settings.value("normalize_blank_pages").toBool(normalizeBlankPages_);
    const bool normalizeBodyFontSize =
            settings.value("normalize_body_font_size").toBool(normalizeBodyFontSize_);
    const bool normalizePageMargins =
            settings.value("normalize_page_margins").toBool(normalizePageMargins_);
    const bool normalizeWrapperMargins =
            settings.value("normalize_wrapper_margins").toBool(normalizeWrapperMargins_);
    const bool reduceChapterSpacing =
            settings.value("reduce_chapter_spacing").toBool(reduceChapterSpacing_);
    const auto verticalSpacing = settings.contains("vertical_justification")
            ? appearance::verticalSpacingMode(settings.value("vertical_justification"))
            : verticalSpacing_;
    const auto verticalScope = settings.contains("vertical_spacing_scope")
            ? appearance::verticalSpacingScope(settings.value("vertical_spacing_scope"))
            : verticalSpacingScope_;
    const bool verticalChanged =
            verticalSpacing != verticalSpacing_ || verticalScope != verticalSpacingScope_;
    const int wordSpacing = settings.value("word_spacing").toInt(wordSpacing_);
    const int tracking = settings.value("justification_tracking").toInt(justificationTracking_);
    const bool smartJustification =
            settings.value("smart_justification").toBool(smartJustification_);
    const bool hanging = settings.value("hanging_punctuation").toBool(hangingPunctuation_);
    const auto ruled = settings.contains("ruled_lines")
            ? appearance::ruledLines(settings.value("ruled_lines"))
            : ruledLines_;
    const auto ruledShade = settings.contains("ruled_lines_shade")
            ? appearance::ruledLinesShade(settings.value("ruled_lines_shade"))
            : ruledShade_;
    const auto ruledWidth = settings.contains("ruled_lines_width")
            ? appearance::ruledLinesWidth(settings.value("ruled_lines_width"))
            : ruledWidth_;
    const int ruledOffset = settings.contains("ruled_lines_offset")
            ? appearance::ruledLinesOffset(settings.value("ruled_lines_offset"))
            : ruledOffset_;
    if (size.width() < 320 || size.height() < 240)
        size = size_;
    const bool landscapeColumns =
            settings.value("two_columns_landscape").toBool(twoColumnsLandscape_);
    const int columns = landscapeColumns
            ? (size.width() > size.height() ? 2 : 1)
            : settings.value("columns").toInt(twoColumnsLandscape_ ? 1 : columns_);
    const int gapPercent = settings.value("column_spacing_percent").toInt(columnSpacingPercent_);
    const int columnSpacing = gapPercent ? qRound(pixels * gapPercent / 100.0)
                                         : settings.value("column_spacing").toInt(columnSpacing_);
    const auto widowsOrphans = settings.value("widows_orphans").toString(widowsOrphans_);
    if (!engine_ || (gapPercent != 0 && (gapPercent < 100 || gapPercent > 300)) || columnSpacing < 0
        || (!gapPercent && columnSpacing > maximumLegacyColumnSpacingPixels()) || columns < 1
        || columns > 2 || pixels < minimumFontPixels() || pixels > maximumFontPixels()
        || spacing < minimumLineSpacing || spacing > maximumLineSpacing || margin < 0
        || margin > pageMarginBound(size.width()) || topMargin < 0
        || topMargin > pageMarginBound(size.width()) || bottomMargin < 0
        || bottomMargin > pageMarginBound(size.width()) || weight < 0 || weight > 12
        || !validAlignment(alignment) || !appearance::validTracking(tracking)
        || !appearance::validWordSpacing(wordSpacing)
        || !appearance::validWidowsOrphans(widowsOrphans)
        || (hyphenation != "auto" && hyphenation != "on" && hyphenation != "off")
        || (bionic != "off" && bionic != "bold") || (!face.isEmpty() && !fontFaces().contains(face))
        || !fontFaces().contains(defaultFace))
        return false;
    if (action == AppearanceAction::Validate)
        return true;
    if (windowFirst_ >= 0 && !inpageFootnotes_ && inpageFootnotes && !wholeBookDeclined_) {
        const auto layout = pageNoteLayout();
        if (layout == PageNoteLayout::Interrupted)
            return false;
        if (layout == PageNoteLayout::WholeBook)
            return setChapterMode(false, patch, size, std::move(progress),
                                  [this] { return !interrupt_ || !interrupt_(); });
    }
    const bool fontResize = pixels != pixels_;
    const QString anchor = fontResize ? fontResizePosition() : position();
    // A part of a book is loaded without what the settings of that moment
    // did not need: the publisher's fonts while a reading font replaces
    // them, and the beautifier's marks while every beautifier setting is
    // off. Load the part again when a new setting needs one of them.
    const bool needsFonts = fontsSkipped_ && face.isEmpty();
    const bool needsBeautifier =
            beautifierSkipped_ && (beautifierInitials || beautifierSpacing || beautifierIndent);
    if ((needsFonts || needsBeautifier) && source_ && windowFirst_ >= 0) {
        auto saved = windowSettings(windowFirst_, windowLast_);
        saved["position"] = anchor;
        saved["font_face"] = face;
        saved["beautifier_initials"] = beautifierInitials;
        saved["beautifier_spacing"] = beautifierSpacing;
        saved["beautifier_indent"] = beautifierIndent;
        dropSideDocuments();
        QString error;
        const QScopedValueRollback<bool> keepPageAnchor(pageAnchor_);
        if (!openSource(source_, size_, saved, &error))
            return false;
    }
    const bool bionicChanged = bionic != bionic_;
    // Outline thickness changes pixels only. Keep the formatted page and its anchors.
    const bool thicknessChanged = weight != weight_;
    const bool styled = normalizeTextColors != normalizeTextColors_
            || normalizeLightWeights != normalizeLightWeights_
            || normalizeBlankPages != normalizeBlankPages_
            || normalizeBodyFontSize != normalizeBodyFontSize_
            || (inpageFootnotes && keepFootnotesTogether != keepFootnotesTogether_)
            || inpageFootnotes != inpageFootnotes_ || beautifierInitials != beautifierInitials_
            || beautifierSpacing != beautifierSpacing_ || beautifierIndent != beautifierIndent_
            || fallbackFaces != fallbackFaces_ || normalizePageMargins != normalizePageMargins_
            || normalizeWrapperMargins != normalizeWrapperMargins_
            || reduceChapterSpacing != reduceChapterSpacing_ || wordSpacing != wordSpacing_
            || smartJustification != smartJustification_ || tracking != justificationTracking_
            || hanging != hangingPunctuation_ || widowsOrphans != widowsOrphans_ || bionicChanged
            || axisChanged || opticalChanged || pixels != pixels_ || spacing != spacing_
            || paragraphSpacing != paragraphSpacing_ || paragraphIndent != paragraphIndent_
            || skipOpeningIndent != skipOpeningIndent_ || face != face_
            || defaultFace != defaultFace_ || margin != margin_ || topMargin != topMargin_
            || bottomMargin != bottomMargin_ || alignment != alignment_
            || hyphenation != hyphenation_;
    const bool chapterStartsSpread =
            settings.value("chapter_starts_spread").toBool(chapterStartsSpread_);
    const bool regroup = columns > 1
            && (hideNonlinear != hideNonlinearFragments_
                || chapterStartsSpread != chapterStartsSpread_);
    chapterStartsSpread_ = chapterStartsSpread;
    keepFootnotesTogether_ = keepFootnotesTogether;
    const bool resized = size != size_ || columns != columns_ || columnSpacing != columnSpacing_;
    twoColumnsLandscape_ = landscapeColumns;
    columnSpacingPercent_ = gapPercent;
    if (!verticalChanged && !styled && !resized && weight == weight_ && dark == darkMode_
        && ruled == ruledLines_ && ruledShade == ruledShade_ && ruledWidth == ruledWidth_
        && ruledOffset == ruledOffset_ && !regroup && hideNonlinear == hideNonlinearFragments_)
        return true;
    // Dark mode and outline thickness change pixels only. A whole book that
    // Hybrid rendering built for this appearance keeps its layout. It takes
    // the same change below and stays ready, so it is not built again.
    const bool repaintFull = full_ && !verticalChanged && hideNonlinear == hideNonlinearFragments_
            && fullDocumentReady();
    if (styled || resized || verticalChanged || regroup) {
        searchText_.reset();
        sourceIndex_.reset();
    }
    auto *document = engine_->getDocument();
    // Snapshots belong to this live publication and parser instance. Invalidate
    // before any setting or stylesheet edit; only geometry can swap layouts.
    const bool layoutInputsChanged = styled || verticalChanged || layoutPpi_ != readingPpi.load()
            || layoutCss_ != userStyleSheet_;
    if (swapOnly_
        && (layoutInputsChanged || !resized || size != alternateViewport_
            || columns != alternateColumns_ || columnSpacing != alternateColumnSpacing_))
        return false;
    if (layoutInputsChanged) {
        document->clearAlternateLayout();
        alternateViewport_ = {};
        layoutPpi_ = readingPpi.load();
        layoutCss_ = userStyleSheet_;
    }
    const bool reuseLayout = !layoutInputsChanged && resized && size == alternateViewport_
            && columns == alternateColumns_ && columnSpacing == alternateColumnSpacing_;
    const auto previousSize = size_;
    const int previousColumns = columns_, previousSpacing = columnSpacing_;
    if (resized && !reuseLayout && !layoutInputsChanged) {
        if (document->retainLayout(maxAlternateLayoutBytes)) {
            alternateViewport_ = size_;
            alternateColumns_ = columns_;
            alternateColumnSpacing_ = columnSpacing_;
        } else {
            alternateViewport_ = {};
        }
    }
    // Pin one opening for the whole series of size changes. Following the
    // new top line at every step would walk backwards through the book.
    if (fontResize) {
        anchor_ = anchor;
        pageAnchor_ = false;
    }
    const QScopedValueRollback<bool> keepPageAnchor(pageAnchor_);
    OpeningCallback callback(engine_, std::move(progress), interrupt_);
    pixels_ = pixels;
    spacing_ = spacing;
    paragraphSpacing_ = paragraphSpacing;
    paragraphIndent_ = paragraphIndent;
    skipOpeningIndent_ = skipOpeningIndent;
    beautifierInitials_ = beautifierInitials;
    beautifierSpacing_ = beautifierSpacing;
    beautifierIndent_ = beautifierIndent;
    face_ = face;
    defaultFace_ = defaultFace;
    fallbackFaces_ = fallbackFaces;
    margin_ = margin;
    topMargin_ = topMargin;
    bottomMargin_ = bottomMargin;
    alignment_ = alignment;
    hyphenation_ = hyphenation;
    weight_ = weight;
    axisWeight_ = axisWeight;
    opticalSize_ = opticalSize;
    bionic_ = bionic;
    darkMode_ = dark;
    ruledLines_ = ruled;
    ruledShade_ = ruledShade;
    ruledWidth_ = ruledWidth;
    ruledOffset_ = ruledOffset;
    normalizeLightWeights_ = normalizeLightWeights;
    normalizeBlankPages_ = normalizeBlankPages;
#ifdef KOBLAZE_DROP_BLANK_PAGES
    document->setKoblazeDropBlankPages(normalizeBlankPages_);
#endif
    normalizeBodyFontSize_ = normalizeBodyFontSize;
    configureFontParameters(axis, optical);
    hideNonlinearFragments_ = hideNonlinear;
    normalizeTextColors_ = normalizeTextColors;
    inpageFootnotes_ = inpageFootnotes;
    document->setDocFlag(DOC_FLAG_KEEP_FOOTNOTES_TOGETHER,
                         inpageFootnotes_ && keepFootnotesTogether_);
    normalizePageMargins_ = normalizePageMargins;
    normalizeWrapperMargins_ = normalizeWrapperMargins;
    reduceChapterSpacing_ = reduceChapterSpacing;
    verticalSpacing_ = verticalSpacing;
    verticalSpacingScope_ = verticalScope;
    engine_->setVerticalSpacing(verticalSpacing_ == "center"           ? 2
                                        : verticalSpacing_ == "expand" ? 1
                                                                       : 0,
                                verticalSpacingScope_ == "protection");
    wordSpacing_ = wordSpacing;
    justificationTracking_ = tracking;
    smartJustification_ = smartJustification;
    hangingPunctuation_ = hanging;
    engine_->setHangingPunctuation(hangingPunctuation_);
    widowsOrphans_ = widowsOrphans;
    if (styled) {
        setExtraFontWeight(0);
        auto properties = LVCreatePropsContainer();
        properties->setInt(PROP_FONT_BASE_WEIGHT, LVRendGetBaseFontWeight());
        properties->setInt(PROP_FORMAT_SPACE_WIDTH_SCALE_PERCENT, wordSpacing_);
        properties->setInt(PROP_FORMAT_MAX_ADDED_LETTER_SPACING_PERCENT, justificationTracking_);
        properties->setInt(PROP_FLOATING_PUNCTUATION, hangingPunctuation_);
        properties->setInt(PROP_RENDER_BLOCK_RENDERING_FLAGS, blockRenderingFlags());
        properties->setBool(PROP_FOOTNOTES, inpageFootnotes_);
        engine_->propsApply(properties);
        engine_->requestRender();
        applyPublisherFontFallbacks();
        if (normalizeBodyFontSize_ && bodyFontSize_ <= 0)
            measureBodyFont();
        applyBodyFont();
        engine_->setDefaultInterlineSpace(100);
        applyStyleSheet();
    }
    if (bionicChanged) {
        if (!cacheFingerprint_.isEmpty())
            engine_->getDocProps()->setHex(DOC_PROP_FILE_CRC32, parsedBookChecksum(parserFormat()));
        engine_->getDocument()->getProps()->setInt("kobalt.bionic.mode",
                                                   bionic_ == "bold" ? boldReadingLayout : 0);
        engine_->requestRender();
    }
    if (resized) {
        columns_ = columns;
        columnSpacing_ = columnSpacing;
        engine_->setColumns(columns_);
        engine_->setColumnSpacing(columnSpacing_);
        size_ = size;
    }
    if (styled || resized)
        resizePage();
    cache_.clear();
    spareImage_ = {};
    damage_.clear();
    if (thicknessChanged) {
        engine_->clearImageCache();
        // Rebuild drawn paragraphs without repaginating or changing anchors.
        engine_->getDocument()->clearRendBlockCache();
    }
    if (!styled && !resized && !(regroup && slices())) {
        if (regroup) {
            engine_->groupColumns(hideNonlinearFragments_, chapterStartsSpread_);
            forgetObservedPages();
            observeLayout();
            return goTo(anchor, noteReference_);
        }
        if (repaintFull
            && full_->applyAppearance(kobalt::appearance::Patch(
                    kobalt::qt::object({ { "dark_mode", darkMode_ },
                                         { "weight_steps", weight_ },
                                         { "ruled_lines", ruledLines_ },
                                         { "ruled_lines_shade", ruledShade_ },
                                         { "ruled_lines_width", ruledWidth_ },
                                         { "ruled_lines_offset", ruledOffset_ } }))))
            fullKey_ = fullDocumentKey(settingsState());
        return true;
    }
    // The pages that the old settings gave are not the pages of the new ones.
    forgetObservedPages();
    // Applying a panel can change typography, hyphenation and the viewport together.
    // Set all three before paginating so the book is laid out only once.
    if (reuseLayout) {
        if (engine_->swapLayout()) {
            alternateViewport_ = previousSize;
            alternateColumns_ = previousColumns;
            alternateColumnSpacing_ = previousSpacing;
        } else {
            alternateViewport_ = {};
            if (swapOnly_) {
                // The document changed since the layout was kept. It stays
                // at the old page size, and the caller shows the chapter.
                columns_ = previousColumns;
                columnSpacing_ = previousSpacing;
                engine_->setColumns(columns_);
                engine_->setColumnSpacing(columnSpacing_);
                size_ = previousSize;
                resizePage();
                return false;
            }
        }
    }
    if (slices()) {
        // Slice starts belong to the old pagination. Rebuild them from the
        // chapter start before locating the reading position in the new layout.
        sliceFirst_ = sliceForcedEnd_ = sliceExtra_ = 0;
        sliceTarget_ = textBefore(anchor);
        sliceTop_ = sliceEndTop_ = -1;
        sliceKeepsMargin_ = true;
        sliceHistory_.clear();
        slicePlaces_.clear();
        relayout();
    }
    if (!renderLayout() || !extendSlice())
        return false;
    observeLayout();
    if (!goTo(anchor, noteReference_))
        return false;
    // Keep the layout beyond the cut so the last visible page paints a
    // partial publisher box with its actual border and padding.
    sliceLookAheadHidden_ = slices() && visiblePages_ > 0;
    return true;
}

bool EngineDocument::renderLayout()
{
    activateFastShaping();
    applySlice();
    try {
        engine_->Render();
    } catch (const KoblazeRenderCancelled &) {
        // The reading position stays in anchor_ for resumeLayout().
        layoutInterrupted_ = true;
        cache_.clear();
        damage_.clear();
        return false;
    }
    layoutInterrupted_ = false;
    engine_->groupColumns(hideNonlinearFragments_, chapterStartsSpread_);
    cutSlice();
    return true;
}

bool EngineDocument::resumeLayout()
{
    if (!engine_)
        return false;
    if (!layoutInterrupted_)
        return true;
    const QScopedValueRollback<bool> keepPageAnchor(pageAnchor_);
    const auto anchor = anchor_;
    OpeningCallback callback(engine_, {}, interrupt_);
    engine_->requestRender();
    if (!renderLayout() || !extendSlice())
        return false;
    observeLayout();
    return goTo(anchor, noteReference_);
}

bool EngineDocument::setThickness(int steps)
{
    if (steps < 0 || steps > 12)
        return false;
    return applyAppearance(
            kobalt::appearance::Patch(kobalt::qt::object({ { "weight_steps", steps } })));
}

bool EngineDocument::setWeight(int steps)
{
    const auto axis = weightAxis();
    if (axis.available() && (steps < axis.minimum || steps > axis.maximum))
        return false;
    return applyAppearance(kobalt::appearance::Patch(
            kobalt::qt::object({ { axis.available() ? "font_weight" : "weight_steps", steps } })));
}

bool EngineDocument::setOpticalSize(double points)
{
    const auto axis = opticalSizeAxis();
    if (!axis.available() || !std::isfinite(points)
        || (points < axis.minimum || points > axis.maximum) || points != std::floor(points))
        return false;
    return applyAppearance(
            kobalt::appearance::Patch(kobalt::qt::object({ { "font_optical_size", points } })));
}

bool EngineDocument::setHyphenation(const QString &mode)
{
    return applyAppearance(
            kobalt::appearance::Patch(kobalt::qt::object({ { "hyphenation", mode } })));
}

void EngineDocument::applyPublisherFontFallbacks()
{
    const bool publisher = face_.isEmpty();
    const bool useDefaults = publisher && embeddedFontCount() == 0;
    const auto defaultSans =
            fontFaces().contains(publisherSansFontFace) ? publisherSansFontFace : "IBM Plex Sans";
    // The first field is empty so named publisher and embedded fonts keep precedence.
    // Explicit family choices also resolve generic CSS in books with embedded fonts.
    const auto serif = publisher
            ? (fallbackFaces_[0].isEmpty() ? (useDefaults ? QString(defaultFontFace) : QString())
                                           : fallbackFaces_[0])
            : QString();
    const auto sans = publisher
            ? (fallbackFaces_[1].isEmpty() ? (useDefaults ? QString(defaultSans) : QString())
                                           : fallbackFaces_[1])
            : QString();
    const auto mono = fallbackFaces_[2].isEmpty() ? QString(monospaceFontFace) : fallbackFaces_[2];
    const auto families = QString("|%1|%2|||%3|%4||").arg(serif, sans, mono, mathFontFace);
    auto properties = LVCreatePropsContainer();
    properties->setString(PROP_FONT_FAMILY_FACES, lString8(families.toUtf8().constData()));
    properties->setInt(PROP_FONT_LIGHT_WEIGHTS,
                       publisher && !normalizeLightWeights_ ? FONT_LIGHT_WEIGHTS_FALLBACK
                                                            : FONT_LIGHT_WEIGHTS_REGULAR);
    engine_->propsApply(properties);
    const auto fallback =
            fallbackFaces_[0].isEmpty() ? QString(defaultFontFace) : fallbackFaces_[0];
    engine_->setDefaultFontFace(lString8((publisher ? fallback : face_).toUtf8().constData()));
}

void EngineDocument::applyStyleSheet()
{
    QString overrides;
    if (normalizePageMargins_) {
        overrides = "html,body,DocFragment { margin:0 !important; padding:0 !important; }\n";
        // Some books set their page margins on a block that holds the whole
        // chapter instead of on the body. That block cannot be told apart from
        // one indented on purpose, so this stronger rule is a separate choice.
        // It keeps the block's spacing before and after, which is at the top and
        // bottom of horizontal text.
        if (normalizeWrapperMargins_)
            overrides += "body > div:only-child, body > section:only-child, "
                         "body > article:only-child, body > main:only-child { "
                         "margin-inline:0 !important; padding-inline:0 !important; "
                         "inline-size:auto !important; min-inline-size:0 !important; "
                         "max-inline-size:none !important; }\n";
    }
    // Normalize ink in PageDrawBuffer so SVG currentColor keeps its publisher
    // value. Clear CSS backgrounds outside SVG so theme ink stays readable.
    // An unconditional ::first-letter rule splits joining scripts into separate glyph runs.
    // Style only first letters that another rule has generated.
    if (normalizeTextColors_)
        overrides +=
                "*:not(svg, svg *), *:not(svg, svg *)::before, *:not(svg, svg *)::after, *:not(svg, svg *)::-cr-existing-first-letter { background-color:transparent !important; }\n";
    overrides +=
            "svg[data-kobalt-fullpage=\"1\"] { width:100% !important; height:100vh !important; }\n";
    // A one-screen-pixel boundary stops a leading illustration's margin from
    // collapsing through the body and disappearing at the page boundary.
    // Round upward in the engine's 1/256 CSS-pixel units so every density keeps it.
    const double boundaryCssPixels = qCeil(256.0 * 96 / readingPpi.load()) / 256.0;
    if (normalizePageMargins_) {
        overrides +=
                QString("body[data-kobalt-leading-image=\"1\"] { padding-block-start:%1px !important; }\n")
                        .arg(boundaryCssPixels, 0, 'f', 6);
    }
    if (hyphenation_ != "auto")
        overrides += QString("* { hyphens:%1 !important; }\n")
                             .arg(hyphenation_ == "on" ? "auto" : "none");
    // Explicit choices replace publisher declarations on every element, including
    // paragraphs that do not inherit the body's values. Publisher adds no rule.
    if (widowsOrphans_ != "publisher")
        overrides += QString("* { orphans:%1 !important; widows:%1 !important; }\n")
                             .arg(widowsOrphans_ == "avoid" ? 2 : 1);
    if (!face_.isEmpty()) {
        auto escaped = face_;
        escaped.replace('\\', "\\\\");
        escaped.replace('"', "\\\"");
        overrides += "* { font-family: \"" + escaped
                + "\" !important; }\n"
                  // Code keeps its fixed width; MathML keeps the math font and its layout metrics.
                  "pre, code, kbd, samp, tt, pre *, code *, kbd *, samp *, tt * { font-family: monospace !important; }\n"
                  "math, math * { font-family: math !important; }\n"
                  // Existing drop caps inherit the surrounding font, including the exceptions above.
                  "*::-cr-existing-first-letter { font-family:inherit !important; }\n";
    }
    // Space each text block by its own font size. Blaze preserves the book's
    // line height inside floats, which lay out their text independently.
    overrides +=
            QString("body,p,div,section,article,blockquote,li,dt,dd,h1,h2,h3,h4,h5,h6,td,th,caption,figcaption { -cr-reader-line-height:%1% !important; }")
                    .arg(spacing_);
    {
        const QString prose =
                "p[data-kobalt-beautify=\"body\"], p[data-kobalt-beautify=\"opening\"], p[data-kobalt-beautify=\"first-letter\"]";
        if (beautifierSpacing_)
            overrides +=
                    prose + " { margin-block-end:0 !important; padding-block-end:0 !important; }\n";
        if (beautifierIndent_)
            overrides += prose
                    + " { text-indent:1.2em !important; }\n"
                      "p[data-kobalt-beautify=\"opening\"], p[data-kobalt-beautify=\"first-letter\"] { text-indent:0 !important; }\n";
        if (beautifierInitials_)
            overrides +=
                    "p[data-kobalt-beautify=\"first-letter\"]::first-letter, [data-kobalt-first-letter=\"1\"]::first-letter, span[data-kobalt-initial=\"1\"] { font-size:1em !important; font-family:inherit !important; font-weight:inherit !important; font-style:inherit !important; float:none !important; line-height:inherit !important; margin:0 !important; padding:0 !important; initial-letter:normal !important; }\n";
    }
    if (paragraphSpacing_ >= 0)
        overrides +=
                QString("p[data-kobalt-paragraph-spacing=\"1\"] { margin-block:0 %1em !important; padding-block:0 !important; }\n")
                        .arg(paragraphSpacing_ / 100.0, 0, 'f', 2);
    if (paragraphIndent_ >= 0)
        overrides += QString("p[data-kobalt-paragraph=\"1\"] { text-indent:%1em !important; }\n")
                             .arg(paragraphIndent_ / 100.0, 0, 'f', 2);
    if (paragraphIndent_ > 0 && skipOpeningIndent_)
        overrides += "p[data-kobalt-paragraph-opening=\"1\"] { text-indent:0 !important; }\n";
    // Only marked text blocks override publisher alignment; decorative blocks keep it.
    if (alignment_ != "publisher")
        overrides +=
                QString("[data-kobalt-prose=\"1\"], [data-kobalt-prose=\"1\"] span { text-align:%1 !important; text-align-last:auto !important; }")
                        .arg(alignment_);
    if (inpageFootnotes_) {
        // Only explicit note bodies become page notes. Popup heuristics also
        // accept numeric links, which must not move ordinary chapter content.
        overrides += R"css(
*[type~="note"]:not(a), *[type~="footnote"]:not(a),
*[type~="endnote"]:not(a), *[type~="rearnote"]:not(a),
*[role~="doc-note"]:not(a), *[role~="doc-footnote"]:not(a),
*[role~="doc-endnote"]:not(a), *[role~="doc-rearnote"]:not(a),
._idFootnotes > ._idFootnote:not(a), [data-kobalt-page-note="start"] {
    -cr-hint: footnote-inpage;
    font-size: 0.8rem;
}
[data-kobalt-page-note="extend"] { -cr-hint: extend-footnote-inpage; }
/* Dedicated note groups must not paint their original box around moved notes. */
[data-kobalt-page-note="box"], ._idFootnotes {
    -cr-hint: late;
    margin: 0 !important;
    padding: 0 !important;
    border: none !important;
    background-color: transparent !important;
}
[data-kobalt-page-note="box"] > h1, [data-kobalt-page-note="box"] > h2,
[data-kobalt-page-note="box"] > h3, [data-kobalt-page-note="box"] > h4,
[data-kobalt-page-note="box"] > h5, [data-kobalt-page-note="box"] > h6 {
    display: none !important;
}
* {
    -cr-hint: late;
    -cr-only-if: inside-inpage-footnote;
    margin: 0 !important;
    padding: 0 !important;
    border: none !important;
    background-color: transparent !important;
    text-indent: 0 !important;
}
p + p, ul, ol, blockquote, pre {
    -cr-hint: late;
    -cr-only-if: inside-inpage-footnote;
    margin-block-start: 0.4em !important;
}
ul, ol {
    -cr-hint: late;
    -cr-only-if: inside-inpage-footnote;
    padding-inline-start: 1.4em !important;
}
blockquote {
    -cr-hint: late;
    -cr-only-if: inside-inpage-footnote;
    margin-inline-start: 1em !important;
}
)css";
    }
    const bool fictionBook = source_ && source_->singleDocument()
            && source_->resources->format() != ResourceCache::Format::Markdown;
    engine_->setStyleSheet(lString8(fictionBook ? readerFb2Css : readerHtmlCss)
                           + lString8(readerOverridesCss) + lString8(overrides.toUtf8().constData())
                           + lString8("\n") + lString8(userStyleSheet_.constData()));
}

void EngineDocument::resize(QSize size)
{
    applyAppearance(kobalt::appearance::Patch(QJsonObject{}), size);
}

void EngineDocument::prepareDamage(int fromPage, int toPage)
{
    const auto from = cache_.value(fromPage), to = cache_.value(toPage);
    if (from.isNull() || to.isNull())
        return;
    // One rectangle serves the turn in either direction.
    const auto key =
            qMakePair(qMin(from.cacheKey(), to.cacheKey()), qMax(from.cacheKey(), to.cacheKey()));
    if (!damage_.contains(key))
        damage_.insert(key, kobalt::render::imageDamage(from, to));
}

namespace {
std::atomic<int> pageFormat{ QImage::Format_RGB32 };

// CREngine draws into RGB32 buffers. Both page formats store four bytes per
// pixel, so a buffer changes format without copying its pixels.
void usePageFormat(QImage &image, QImage::Format format)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
    if (image.format() != format)
        image.reinterpretAsFormat(format);
#else
    Q_UNUSED(image);
    Q_UNUSED(format);
#endif
}
} // namespace

void EngineDocument::setPageFormat(QImage::Format format)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
    pageFormat = format == QImage::Format_RGBX8888 ? QImage::Format_RGBX8888 : QImage::Format_RGB32;
#else
    Q_UNUSED(format);
#endif
}

bool EngineDocument::preparedDamage(qint64 fromKey, qint64 toKey, QRect *damage) const
{
    const auto found = damage_.constFind(qMakePair(qMin(fromKey, toKey), qMax(fromKey, toKey)));
    if (found != damage_.cend()) {
        *damage = found.value();
        return true;
    }
    // The turn that adopted this document leaves a chapter page.
    if (!fromKey || fromKey != adoptionDamage_.from || toKey != adoptionDamage_.to)
        return false;
    *damage = adoptionDamage_.rect;
    return true;
}

void EngineDocument::trim()
{
    const int current = page(), previous = turnTarget(current, -1), next = turnTarget(current, 1);
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it.key() != current && it.key() != previous && it.key() != next) {
            // Session and GUI images share these pixels. Only the document's last
            // reference can become a draw buffer for a different page.
            QImage retired = std::move(it.value());
            it = cache_.erase(it);
            if (spareImage_.isNull() && retired.isDetached() && retired.size() == size_
                && (retired.format() == QImage::Format_RGB32
                    || retired.format() == QImage::Format_RGBX8888)) {
                usePageFormat(retired, QImage::Format_RGB32);
                spareImage_ = std::move(retired);
            }
        } else
            ++it;
    }
    // Keep only rectangles whose two images are both still cached.
    QList<qint64> keys;
    for (const auto &image : cache_)
        keys.append(image.cacheKey());
    for (auto it = damage_.begin(); it != damage_.end();)
        if (!keys.contains(it.key().first) || !keys.contains(it.key().second))
            it = damage_.erase(it);
        else
            ++it;
}

void EngineDocument::setDarkMode(bool enabled)
{
    applyAppearance(kobalt::appearance::Patch(kobalt::qt::object({ { "dark_mode", enabled } })));
}

bool EngineDocument::retryImage(int index)
{
    return source_ && source_->resources && source_->resources->retryImage(index)
            && refreshImages();
}

bool EngineDocument::loadNextImage(const std::function<bool()> &current)
{
    if (!source_ || !source_->resources)
        return false;
    bool redrawn = false;
    source_->resources->loadNextImage(current, [&] {
        QVector<int> placeholders;
        for (auto it = cache_.cbegin(); it != cache_.cend(); ++it)
            if (placeholderPages_.contains(it.key()))
                placeholders.append(it.key());
        redrawn = refreshImages();
        for (int target : placeholders) {
            if (current && !current())
                break;
            image(target);
        }
    });
    return redrawn || refreshImages();
}

size_t EngineDocument::alternateLayoutBytes() const
{
    return engine_ ? engine_->getDocument()->alternateLayoutBytes() : 0;
}

void EngineDocument::releaseImages(bool keepCurrentPage)
{
    if (engine_)
        engine_->getDocument()->clearAlternateLayout();
    alternateViewport_ = {};
    // Only keep pixels for publications eligible for the parsed-book cache.
    // A placeholder must request its image through the new source on reopen.
    QImage kept;
    const int current = keepCurrentPage && engine_ ? page() : -1;
    if (current >= 0 && !cacheDirectory_.isEmpty() && !cacheFingerprint_.isEmpty() && source_
        && source_->resources && source_->resources->error().isEmpty()
        && imageRevision_ == source_->resources->imageRevision()
        && !placeholderPages_.contains(current) && cache_.contains(current)) {
        const auto memory = currentMemorySample();
        const auto budget = wholeBookMemoryBudget(memory.totalKib, memory.availableKib);
        const auto &image = cache_.constFind(current).value();
        const qint64 bytes = qint64(image.bytesPerLine()) * image.height();
        if (bytes <= 6 * 1024 * 1024 && memory.availableKib > budget.minAvailableKib + bytes / 1024)
            kept = image;
    }
    cache_.clear();
    retainedPageKey_ = kept.cacheKey();
    if (!kept.isNull())
        cache_.insert(current, kept);
    spareImage_ = {};
    damage_.clear();
    if (engine_)
        engine_->clearImageCache();
    if (source_ && source_->resources) {
        source_->resources->releaseBytes();
        imageRevision_ = source_->resources->imageRevision();
        imageReleases_ = source_->resources->imageReleases();
        imageInversion_.clear();
    }
    // The whole book that is prepared or kept for another page size reads
    // the book through resources of its own.
    for (const auto *kept : { full_.get(), resized_.get() })
        if (kept && kept->source_ && kept->source_->resources
            && (!source_ || kept->source_->resources != source_->resources))
            kept->source_->resources->clearDecoded();
}

bool EngineDocument::refreshImages()
{
    if (!engine_ || !source_ || !source_->resources
        || imageRevision_ == source_->resources->imageRevision())
        return false;
    // Appearance previews share resources but keep their own rendered pages.
    // A load in either document must invalidate placeholders in the other one.
    imageRevision_ = source_->resources->imageRevision();
    // The dark-mode verdicts stay after a load: only loaded images have one.
    // Released images are placeholders again, which have none.
    if (imageReleases_ != source_->resources->imageReleases()) {
        imageReleases_ = source_->resources->imageReleases();
        imageInversion_.clear();
        // Every loaded image is a placeholder again.
        cache_.clear();
        damage_.clear();
    }
    // A load changes the pages that drew a placeholder. The other pages
    // keep their pixels: text pages, and pages whose images were loaded.
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (!placeholderPages_.contains(it.key())) {
            ++it;
            continue;
        }
        const auto key = it.value().cacheKey();
        for (auto damage = damage_.begin(); damage != damage_.end();)
            damage = damage.key().first == key || damage.key().second == key ? damage_.erase(damage)
                                                                             : std::next(damage);
        it = cache_.erase(it);
    }
    placeholderPages_.clear();
    spareImage_ = {};
    engine_->clearImageCache();
    return true;
}

QImage EngineDocument::imageFromAnchor(bool stayInChapter)
{
    if (!engine_ || pages() <= 0)
        return {};
    const int current = page();
    auto *document = engine_->getDocument();
    auto *list = engine_->getPageList();
    const auto anchor = document->createXPointer(cre(anchor_));
    if (!noteReference_.isEmpty() || columns_ != 1 || anchor.isNull() || engine_->isVerticalText())
        return image(current);
    const int pageIndex = engine_->getBookmarkPage(anchor);
    if (pageIndex < 0 || pageIndex >= list->length()
        || (list->get(pageIndex)->flags & RN_PAGE_TYPE_COVER))
        return image(current);
    const int screen = textHeight();
    auto chapterLimits = [&] {
        int first = 0;
        int last = list->get(list->length() - 1)->start + list->get(list->length() - 1)->height;
        if (!stayInChapter)
            return qMakePair(first, last);
        const auto links = chapters();
        const auto around = chapterAround(links, anchor_);
        if (around.current >= 0 && links[around.current].page >= 0
            && links[around.current].page < list->length())
            first = list->get(links[around.current].page)->start;
        if (around.next >= 0 && links[around.next].page >= 0
            && links[around.next].page < list->length())
            last = list->get(links[around.next].page)->start;
        return qMakePair(first, last);
    }();
    int start = anchor.toPoint().y;
    if (start < 0 || screen <= 0)
        return image(current);
    if (chapterLimits.second - start < screen && chapterLimits.second > chapterLimits.first) {
        const int wanted = qMax(chapterLimits.first, chapterLimits.second - screen);
        const auto line =
                document->createXPointer(lvPoint(0, wanted), PT_DIR_SCAN_FORWARD_LOGICAL_FIRST);
        const int y = line.isNull() ? -1 : line.toPoint().y;
        if (y >= 0 && y < start)
            start = y;
    }
    // Stop after the last whole line, the same way that a page break does.
    int height = qMin(screen, chapterLimits.second - start);
    const auto last = document->createXPointer(lvPoint(0, start + height - 1),
                                               PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST);
    lvRect box;
    if (!last.isNull() && last.getRect(box) && box.bottom > start) {
        const int whole = box.bottom <= start + height ? box.bottom - start : box.top - start;
        if (whole > 0)
            height = whole;
    }
    // Page drawing reads the start and the height from the page list. Lend this
    // entry for one draw, on the worker that owns the layout.
    auto *entry = list->get(pageIndex);
    const int savedStart = entry->start, savedHeight = entry->height;
    refreshImages();
    const auto kept = cache_.value(pageIndex);
    const auto keptPlaceholders = placeholderPages_;
    const auto keptDamage = damage_;
    cache_.remove(pageIndex);
    entry->start = start;
    entry->height = height;
    auto result = image(pageIndex);
    entry->start = savedStart;
    entry->height = savedHeight;
    cache_.remove(pageIndex);
    if (!kept.isNull())
        cache_.insert(pageIndex, kept);
    placeholderPages_ = keptPlaceholders;
    damage_ = keptDamage;
    return result;
}

QImage EngineDocument::image(int pageNumber)
{
    activateFontParameters();
    setExtraFontWeight(bionic_ == "off" ? weight_ : 0);
    if (!engine_ || pageNumber < 0 || pageNumber >= pages())
        return {};
    refreshImages();
    if (cache_.contains(pageNumber))
        return cache_.value(pageNumber);
    QImage result;
    if (spareImage_.isDetached() && spareImage_.size() == size_
        && spareImage_.format() == QImage::Format_RGB32)
        result = std::move(spareImage_);
    else
        result = QImage(size_, QImage::Format_RGB32);
    if (result.isNull())
        return {};
    PageDrawBuffer buffer(result, darkMode_, true, normalizeTextColors_, &imageInversion_);
    const auto ditherImages = imageDithering.load();
    buffer.setImageDithering(ditherImages, result.size());
    auto *resources = source_ ? source_->resources.get() : nullptr;
    buffer.setResources(resources);
    // The images of the spine item that the reader is in are kept longer.
    // That is the spine item of the reader's screen, not of the page being
    // drawn, which can be the first page of the next one.
    if (resources && resources->keepsDecodedImages()) {
        const auto *list = engine_->getPageList();
        const int column = engine_->firstColumn(page());
        QString chapter;
        if (list && column >= 0 && column < list->length())
            chapter = imageSpineItem(engine_->getDocument()
                                             ->createXPointer(lvPoint(0, list->get(column)->start),
                                                              PT_DIR_SCAN_FORWARD_LOGICAL_FIRST)
                                             .getNode());
        resources->setCurrentDecodedChapter(chapter);
    }
    const quint64 unready = resources ? resources->unreadyImageRequests() : 0;
    const auto ruled = render::RuledLines::parse(ruledLines_, ruledShade_, ruledWidth_,
                                                 ruledOffset_, readingPpi.load());
    buffer.setRuledLines(ruled, engine_->textColumn(), result.rect());
    if (columns_ == 1) {
#if defined(__ARMEL__) && defined(__ARM_NEON)
        // Avoid paying for a conversion back on each page of an illustrated book.
        buffer.tryTextPage = cache_.isEmpty() || pageTextOnly(cache_.constBegin().value());
#endif
        engine_->drawColumn(buffer, pageNumber, 0);
    } else {
        result.fill(Qt::white);
        const int width = engine_->columnWidth();
        for (int i = 0; i < columns_; ++i) {
            const int x = engine_->columnOffset(i);
            // CREngine enforces a minimum column width. On a narrower viewport,
            // keep the full column for layout and clip its pixels to the page.
            QImage clipped;
            if (x < 0 || x > result.width() - width) {
                clipped = QImage(width, result.height(), QImage::Format_RGB32);
                if (clipped.isNull())
                    return {};
            }
            PageDrawBuffer part(clipped.isNull() ? result : clipped, darkMode_, true,
                                normalizeTextColors_, &imageInversion_, clipped.isNull() ? x : 0,
                                width);
            part.setResources(resources);
            part.setImageDithering(ditherImages, result.size(), x);
            // Page-wide rules continue into the outer margins. The space between
            // the columns stays free, because their lines can be at other heights.
            const auto column = engine_->textColumn();
            QRect area(column.left(), 0, column.width(), result.height());
            if (clipped.isNull()) {
                if (x < result.width() / 2)
                    area.setLeft(-x);
                else
                    area.setRight(result.width() - x - 1);
            }
            part.setRuledLines(ruled, column, area);
            engine_->drawColumn(part, pageNumber, i);
            buffer.collectColumnImage(part, x);
            buffer.hasTable |= part.hasTable;
            buffer.visibleImages += part.visibleImages;
            buffer.hasImages |= part.hasImages;
            buffer.hasText |= part.hasText;
            buffer.hasUnsupportedFormatting |= part.hasUnsupportedFormatting;
            if (!clipped.isNull())
                QPainter(&result).drawImage(x, 0, clipped);
            for (const auto &region : part.imageRegions)
                buffer.imageRegions.append(region.translated(x, 0));
            for (auto placeholder : part.placeholders) {
                placeholder.bounds.translate(x, 0);
                buffer.placeholders.append(placeholder);
            }
        }
    }
    // CREngine composites into 0x00RRGGBB. Qt's opaque RGB32 contract requires
    // 0xffRRGGBB, including when a painter uses this image as a source.
    bool hasColor = false;
    constexpr int tileSize = 32;
    const int tileColumns = result.width() / tileSize + (result.width() % tileSize != 0);
    const int tileRows = result.height() / tileSize + (result.height() % tileSize != 0);
    const bool boundedTiles = qint64(tileColumns) * tileRows <= 4096;
    QVector<uchar> colorTiles(boundedTiles ? tileColumns * tileRows : 0, 0);
    const auto format = QImage::Format(pageFormat.load());
    if (!buffer.textPageReady())
        hasColor = normalizePagePixels(result, darkMode_, boundedTiles ? &colorTiles : nullptr,
                                       tileColumns, format == QImage::Format_RGBX8888);
    usePageFormat(result, format);
    PageContent content;
    content.images = { true, buffer.imageRegions };
    content.placeholders = buffer.placeholders;
    // At the region limit one full-page rectangle represents many images.
    content.imageOnly = buffer.visibleImages == 1 && !buffer.hasText;
    if (!buffer.hasTable && !buffer.hasText) {
        // A border or rule can draw visible content without glyphs or images.
        const auto paper = *reinterpret_cast<const quint32 *>(result.constScanLine(0));
        bool blank = buffer.visibleImages == 0;
        for (int y = 0; blank && y < result.height(); ++y) {
            const auto *row = reinterpret_cast<const quint32 *>(result.constScanLine(y));
            blank = std::all_of(row, row + result.width(),
                                [paper](quint32 pixel) { return pixel == paper; });
        }
        content.sampleText = blank || buffer.visibleImages == 1;
    }
    content.colours.known = true;
    content.colours.rectangles = hasColor
            ? (boundedTiles ? colorTileRegions(colorTiles, tileColumns, tileRows, result.size())
                            : QVector<QRect>{ QRect(QPoint(0, 0), result.size()) })
            : QVector<QRect>{};
    content.textOnly = !buffer.hasImages && !hasColor;
    content.formattingWarning = buffer.hasUnsupportedFormatting;
    setPageContent(result, content);
    render::setVerticalHighlights(result, engine_->verticalScreen(pageNumber));
    // A turn can skip several physical pages of non-linear text.
    const int current = page();
    if (pageNumber == current || pageNumber == turnTarget(current, -1)
        || pageNumber == turnTarget(current, 1))
        cache_.insert(pageNumber, result);
    // A page that drew a placeholder is drawn again when an image loads.
    if (resources && resources->unreadyImageRequests() != unready)
        placeholderPages_.insert(pageNumber);
    else
        placeholderPages_.remove(pageNumber);
    trim();
    return result;
}

QVector<ChapterLink> EngineDocument::landmarks() const
{
    if (!engine_ || !landmarks_.isEmpty())
        return landmarks_;
    const auto props = engine_->getDocument()->getProps();
    const int count = props->getIntDef("blaze.landmarks", 0);
    for (int i = 0; i < count; ++i) {
        const auto key = QByteArray("blaze.landmark.") + QByteArray::number(i);
        landmarks_.append({ qstring(props->getStringDef((key + ".label").constData())),
                            qstring(props->getStringDef((key + ".href").constData())) });
    }
    return landmarks_;
}

QString EngineDocument::printedPageLabel(const QString &position, bool exclusiveEnd, bool *deferred)
{
    const int item = spineItemIndex(position);
    if (!engine_ || item < 0 || item >= spineItemCount_)
        return {};
    const auto markers = printedPages();
    auto group = printedBySpine_.upperBound(item);
    if (group == printedBySpine_.cbegin())
        return {};
    const auto documentFor = [this](int spine) {
        return windowFirst_ >= 0 && (spine < windowFirst_ || spine > windowLast_)
                        && fullDocumentReady()
                ? full_.get()
                : textDocument(spine);
    };
    auto *unit = documentFor(item);
    if (!unit) {
        if (deferred)
            *deferred = true;
        return {};
    }
    auto *doc = unit->engine_->getDocument();
#ifdef KOBLAZE_SOURCE_TEXT
    const KoblazeSourceText sourceText(unit->slices() ? doc : nullptr);
#endif
    ldomXPointerEx passage(doc->createXPointer(cre(position)));
    if (passage.isNull())
        return {};
    if (passage.getOffset() < 0)
        passage.setOffset(0);
    if (exclusiveEnd)
        passage.prevVisibleChar(false);
    const auto pointer = [&](ldomDocument *source, int index) {
        const auto id = cre(markers[index].position.mid(1));
        auto *node = source->getNodeById(source->findAttrValueIndex(id.c_str()));
        return node ? ldomXPointerEx(node, 0) : ldomXPointerEx();
    };
    while (group != printedBySpine_.cbegin()) {
        --group;
        const int spine = group.key();
        auto ordered = orderedPrintedMarkers_.constFind(spine);
        if (ordered == orderedPrintedMarkers_.constEnd()) {
            // A chapter window retains placeholder entries even for missing anchors.
            // Use the target chapter to validate and order its markers once.
            auto *source = spine == item ? unit : documentFor(spine);
            if (!source) {
                if (deferred)
                    *deferred = true;
                return {};
            }
            auto *chapter = source->engine_->getDocument();
            QVector<int> valid;
            for (const int index : group.value())
                if (!pointer(chapter, index).isNull())
                    valid.append(index);
            std::stable_sort(valid.begin(), valid.end(), [&](int a, int b) {
                return pointer(chapter, a).compare(pointer(chapter, b)) < 0;
            });
            ordered = orderedPrintedMarkers_.insert(spine, valid);
        }
        const auto &entries = ordered.value();
        auto end = entries.cend();
        if (spine == item)
            end = std::upper_bound(entries.cbegin(), end, passage,
                                   [&](const ldomXPointerEx &p, int index) {
                                       return p.compare(pointer(doc, index)) < 0;
                                   });
        if (end != entries.cbegin())
            return markers[*(end - 1)].title;
    }
    return {};
}

QVector<ChapterLink> EngineDocument::printedPages() const
{
    if (!engine_)
        return {};
    if (!printedPages_.isEmpty())
        return printedPages_;
    auto &pages = printedPages_;
    auto *map = engine_->getDocument()->getPageMap();
    if (!map || !map->isDocumentProvided())
        return pages;
    for (int i = 0; i < map->getChildCount(); ++i) {
        auto *entry = map->getChild(i);
        const auto path = qstring(entry->getPath());
        const QString prefix = QStringLiteral("#_doc_fragment_");
        if (!path.startsWith(prefix))
            continue;
        bool ok = false;
        const int item = path.mid(prefix.size()).section('_', 0, 0).toInt(&ok);
        if (ok && item >= 0) {
            printedBySpine_[item].append(pages.size());
            pages.append({ qstring(entry->getLabel()), path });
        }
    }
    return pages;
}

QVector<ChapterLink> EngineDocument::chapters() const
{
    if (!engine_)
        return {};
    return chapterIndex(contentsIndex_, contents_, contents_.isEmpty()).links;
}

bool EngineDocument::goToChapter(int index, const QString &position)
{
    if (!goTo(position))
        return false;
    // In chapter mode an entry with an id in a spine item without its text
    // points to the start of that spine item. With the text loaded, the
    // entry has the place of its id.
    const auto list = chapters();
    if (index < 0 || index >= list.size() || list[index].position.isEmpty()
        || list[index].position == position)
        return true;
    if (goTo(list[index].position))
        return true;
    // The first jump left the start of the spine item on screen. Its position
    // comes before the first chapter in it, so take that of the page instead.
    if (partOfBook() && !layoutInterrupted_)
        go(page());
    return false;
}

quint64 EngineDocument::layoutSignature() const
{
    if (!engine_)
        return 0;
    // CREngine's extended rendering hash tracks pagination settings, page
    // count and document height. It also survives document-cache restoration.
    // Mix the document identity so reopening cannot reuse another book's index.
    quint64 hash = 1469598103934665603ULL;
    const auto mix = [&hash](quint64 value) { hash = (hash ^ value) * 1099511628211ULL; };
    mix(quint64(quintptr(engine_->getDocument())));
    mix(engine_->getDocumentRenderingHash(true));
    mix(columns_);
    mix(columns_ > 1 && hideNonlinearFragments_);
    mix(columns_ > 1 && chapterStartsSpread_);
    mix(verticalSpacing_ == "center" ? 2 : verticalSpacing_ == "expand" ? 1 : 0);
    mix(verticalSpacingScope_ == "protection");
    // A slice can show more pages of the same layout.
    mix(quint64(sliceEnd_));
    mix(quint64(visiblePages_));
    return hash ? hash : 1;
}

int EngineDocument::blockRenderingFlags() const
{
    int flags = DEF_RENDER_BLOCK_RENDERING_FLAGS;
    if (!reduceChapterSpacing_)
        flags &= ~BLOCK_RENDERING_DISCARD_FORCED_BREAK_MARGINS;
    if (smartJustification_)
        flags |= BLOCK_RENDERING_BALANCE_JUSTIFIED_PROSE;
    return flags;
}

// White space after a final line break is placed below its paragraph, which can
// be the next page. Skip it to find where the text before `position` ends.
static bool previousShownCharacter(ldomXPointerEx &position)
{
    while (position.prevVisibleChar()) {
        // Decode the node once, even for long runs of preserved white space.
        const auto text = position.getNode()->getText();
        for (int offset = position.getOffset(); offset >= 0; --offset) {
            if (!QChar::isSpace(text[offset])) {
                position.setOffset(offset);
                return true;
            }
        }
        position.setOffset(0);
    }
    return false;
}

// The first visible text or image in or after an element. Empty for a position
// in text or on an image, which already is content.
static ldomXPointerEx firstContentFrom(const ldomXPointerEx &position)
{
    if (!position.isElement() || position.isImage() || position.getOffset() > 0)
        return {};
    auto content = position;
    while (content.nextTextOrImage()) {
        if (content.isVisible()
            && (content.isImage() || !qstring(content.getNode()->getText()).trimmed().isEmpty()))
            return content;
    }
    return {};
}

ldomXPointerEx EngineDocument::chapterOpeningHeading(const ChapterLink &link,
                                                     const ldomXPointerEx &target) const
{
    if (target.isNull() || target.getOffset() != 0 || target.getNode()->getNodeId() != el_p)
        return {};

    // Some EPUBs link to the opening paragraph just after the chapter heading.
    // Use that heading when it names the entry and starts the column with
    // the paragraph. A column with earlier text or an image keeps its boundary.
    auto heading = target;
    while (heading.prevSibling()) {
        const auto *node = heading.getNode();
        if (node->isText() && qstring(node->getText()).trimmed().isEmpty())
            continue;
        const auto tag = node->getNodeId();
        if (tag != el_h1 && tag != el_h2 && tag != el_h3 && tag != el_h4 && tag != el_h5
            && tag != el_h6)
            break;
        const auto title = link.title.simplified();
        if (title.isEmpty()
            || title.compare(qstring(node->getText()).simplified(), Qt::CaseInsensitive) != 0)
            break;
        const int column = engine_->placedColumn(heading);
        if (column >= 0 && column == engine_->placedColumn(target)) {
            const ldomXPointerEx first(engine_->getPageBookmark(column, true, true));
            if (!first.isNull() && heading.isPathPrefixOf(first)) {
                // A line crossing the column top can precede its first bookmark.
                auto previous = heading;
                lvRect rect;
                if (previousShownCharacter(previous) && previous.getRect(rect)
                    && rect.bottom > engine_->getPageList()->get(column)->start)
                    break;
                return heading;
            }
        }
        break;
    }
    return {};
}

const EngineDocument::ChapterIndex &EngineDocument::chapterIndex(ChapterIndex &cached,
                                                                 const QVector<ChapterLink> &source,
                                                                 bool toc) const
{
    const auto layout = layoutSignature();
    // `source` shares its data with the cached copy until it changes. Word
    // counting replaces the list of the document on screen with an equal one
    // after a unit was opened ahead with the old list: equal entries keep
    // the index as well.
    // A window prepared ahead can predate the image probes on the shared source.
    if (cached.layout == layout && cached.toc == toc
        && (cached.pendingImages.isEmpty() || source_->deferChapterImages)) {
        if (cached.source.constData() == source.constData())
            return cached;
        if (cached.source == source) {
            // Share the new list, so that the next call compares one pointer.
            cached.source = source;
            return cached;
        }
    }
    // A stop point can cancel an idle pass. Only publish a complete index,
    // or a retry for the same layout would accept unfinished work.
    ChapterIndex index;
    index.layout = layout;
    index.toc = toc;
    index.source = source;
    // Word counting adds lengths to the same TOC. Reuse its positions and
    // ordering instead of resolving every XPath again for the Stats graph.
    // In chapter mode the count can predate the text of this window. Its
    // positions then name the start of the spine item, not the chapter.
    const bool sameContents = windowFirst_ >= 0 && !externalChapters_;
    if (!toc && &cached != &contentsIndex_ && contentsIndex_.layout == layout
        && contentsIndex_.positions && source.size() == contentsIndex_.links.size()
        && std::equal(source.cbegin(), source.cend(), contentsIndex_.links.cbegin(),
                      [sameContents](const ChapterLink &a, const ChapterLink &b) {
                          stopPoint();
                          return (sameContents || a.position == b.position) && a.title == b.title;
                      })) {
        index.links = source;
        for (int i = 0; i < index.links.size(); ++i) {
            stopPoint();
            index.links[i].position = contentsIndex_.links[i].position;
            index.links[i].page = contentsIndex_.links[i].page;
        }
        index.positions = contentsIndex_.positions;
        index.openingPositions = contentsIndex_.openingPositions;
        index.order = contentsIndex_.order;
        index.sorted = contentsIndex_.sorted;
        cached = std::move(index);
        return cached;
    }
    index.positions = std::make_shared<ChapterPositions>();
    index.links = toc ? tocChapters(index.positions.get(), &index.pendingImages)
                      : chapterPages(source, index.positions.get());
    if (&cached == &contentsIndex_ && windowFirst_ >= 0 && !index.links.isEmpty()) {
        constexpr int noEntry = -1, several = -2;
        index.spineChapters.fill(noEntry, spineItemCount_);
        for (int i = 0; i < index.links.size(); ++i) {
            stopPoint();
            const int item = spineItemIndex(index.links[i].position);
            if (item < 0 || item >= spineItemCount_) {
                index.spineChapters.clear();
                break;
            }
            auto &chapter = index.spineChapters[item];
            chapter = chapter == noEntry ? i : several;
        }
    }
    const auto &pointers = *index.positions;
    QHash<ldomNode *, ldomXPointerEx> headings;
    index.sorted = true;
    for (int i = 0; i < index.links.size(); ++i) {
        stopPoint();
        if (pointers[i].isNull() || !hasChapterPlace(index.links[i], pointers[i]))
            continue;
        const auto heading = chapterOpeningHeading(index.links[i], pointers[i]);
        if (!heading.isNull())
            headings.insert(pointers[i].getNode(), heading);
        else if (!headings.isEmpty() && pointers[i].getOffset() == 0)
            headings.remove(pointers[i].getNode());
        if (pointers[i].isElement() && pointers[i].getOffset() > 0)
            index.sorted = false;
        index.order.append(i);
    }
    if (!headings.isEmpty()) {
        QSet<ldomNode *> linkedNodes;
        for (const int i : index.order) {
            stopPoint();
            for (auto *node = pointers[i].getNode(); node && !linkedNodes.contains(node);
                 node = node->getParentNode())
                linkedNodes.insert(node);
        }
        index.openingPositions = std::make_shared<ChapterPositions>(pointers);
        // A group without a destination can inherit its first child's target.
        // Move every entry with that target together so the child still wins.
        // Keep a heading with its own destination separate from the paragraph.
        for (const int i : index.order) {
            stopPoint();
            if (pointers[i].getOffset() != 0)
                continue;
            const auto heading = headings.constFind(pointers[i].getNode());
            if (heading != headings.constEnd() && !linkedNodes.contains(heading.value().getNode()))
                (*index.openingPositions)[i] = heading.value();
        }
    }
    const auto &progress = index.progressPositions();
    if (index.sorted)
        std::stable_sort(index.order.begin(), index.order.end(), [&progress](int a, int b) {
            stopPoint();
            return progress[a].compare(progress[b]) < 0;
        });
    else
        index.order.clear();
    cached = std::move(index);
    return cached;
}

namespace {
QString chapterImage(ReaderSource &source, ldomNode *node, ResourceCache::ReadBatch &batch)
{
    while (node && !node->isNodeName("DocFragment"))
        node = node->getParentNode();
    if (!node)
        return {};
    const auto path = qstring(node->getAttributeValue("Source"));
    const auto known = source.chapterImages.constFind(path);
    if (known != source.chapterImages.constEnd())
        return known.value();
    // Map plates normally have a short wrapper. Bound optional reads on slow storage.
    constexpr int maxWrapper = 8192;
    const auto length = source.sizes.value(path, -1);
    if (length <= 0 || length > maxWrapper || source.chapterImageProbes >= 128)
        return {};
    ++source.chapterImageProbes;
    const auto previous = source.previousChapterImages.constFind(path);
    if (previous != source.previousChapterImages.constEnd()) {
        source.chapterImages.insert(path, previous.value());
        return previous.value();
    }
    QByteArray bytes;
    if (source.resources) {
        bytes = source.resources->readOptional(path, maxWrapper, &batch);
    } else {
        auto stream = source.container->OpenStream(cre(path).c_str(), LVOM_READ);
        if (!stream.isNull() && stream->GetSize() <= maxWrapper) {
            bytes.resize(int(stream->GetSize()));
            lvsize_t read = 0;
            if (stream->Read(bytes.data(), bytes.size(), &read) != LVERR_OK
                || read != lvsize_t(bytes.size()))
                bytes.clear();
        }
    }
    QString image;
    // Most short chapters contain text only. Keep the XML path for wide
    // encodings and entities that can supply markup.
    if (bytes.contains("img") || bytes.contains("image") || bytes.contains(char(0))
        || bytes.contains("<!ENTITY")) {
        QXmlStreamReader xml(bytes);
        bool body = false;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isDTD() && unsafeEntities(xml)) {
                image.clear();
                break;
            }
            const auto name = xml.name().toString();
            if (xml.isStartElement()
                && (name == "base" || xml.attributes().hasAttribute("xml:base"))) {
                image.clear();
                break;
            }
            if (name == "body" && (xml.isStartElement() || xml.isEndElement())) {
                body = xml.isStartElement();
                continue;
            }
            if (!body)
                continue;
            if (xml.isCharacters() && !xml.isWhitespace()) {
                image.clear();
                break;
            }
            if (!xml.isStartElement())
                continue;
            if (name == "div" || name == "span" || name == "p" || name == "a" || name == "figure"
                || name == "section" || name == "svg" || name == "g")
                continue;
            if ((name != "img" && name != "image") || !image.isEmpty()) {
                image.clear();
                break;
            }
            auto url = xml.attributes().value(name == "img" ? "src" : "href").toString();
            if (url.isEmpty() && name == "image")
                url = xml.attributes().value("http://www.w3.org/1999/xlink", "href").toString();
            const QUrl relative(url);
            if (url.isEmpty() || !relative.isRelative() || !relative.authority().isEmpty()
                || relative.hasQuery() || relative.hasFragment())
                break;
            QUrl origin;
            origin.setPath("/" + path);
            image = origin.resolved(relative).path().mid(1);
            if (!source.sizes.contains(image)) {
                image.clear();
                break;
            }
        }
        if (xml.hasError())
            image.clear();
    }
    if (bytes.isEmpty())
        source.chapterImageReadFailed = true;
    source.chapterImages.insert(path, image);
    return image;
}
} // namespace

bool EngineDocument::prepareChapterImages(const std::function<bool()> &current)
{
    if (!source_ || !source_->deferChapterImages)
        return true;
    if (!current())
        return false;
    // Keep the publisher's order for the 128-file limit. After interruption
    // chapterImage reuses both positive and negative results from this source.
    if (partOfBook() && contents_.isEmpty()) {
        // A reflow or chapter jump may have replaced the opening index.
        chapters();
        auto &index = contentsIndex_;
        ResourceCache::ReadBatch batch;
        const auto &pending = index.pendingImages;
        for (int row : pending) {
            if (!current())
                return false;
            index.links[row].labelImage =
                    chapterImage(*source_, index.positions->at(row).getNode(), batch);
        }
        index.pendingImages.clear();
    }
    source_->deferChapterImages = false;
    return current();
}

QVector<ChapterLink> EngineDocument::tocChapters(ChapterPositions *positions,
                                                 QVector<int> *pendingImages) const
{
    QVector<ChapterLink> result;
    if (!engine_)
        return result;
    ResourceCache::ReadBatch batch;
    ldomXPointer::PathCursor cursor;
    const bool fictionBook = source_ && source_->resources
            && source_->resources->format() == ResourceCache::Format::FictionBook;
    std::function<void(LVTocItem *, int, int)> visit = [&](LVTocItem *item, int depth, int level) {
        if (!item || level > 32 || result.size() >= maximumChapterEntries)
            return;
        for (int i = 0; i < item->getChildCount() && result.size() < maximumChapterEntries; ++i) {
            stopPoint();
            auto *child = item->getChild(i);
            const auto title = qstring(child->getName());
            auto image = qstring(child->getLabelImage());
            // FB2 sections can group chapters without having a title of their own.
            if (fictionBook && title.trimmed().isEmpty() && image.isEmpty()) {
                visit(child, depth, level + 1);
                continue;
            }
            auto pointer = child->getXPointer();
            const int start = !pointer.isNull() && inWindow(pointer.getNode())
                    ? engine_->placedPage(pointer)
                    : -1;
            if (image.isEmpty() && source_ && !pointer.isNull() && !child->getChildCount()) {
                if (pendingImages && source_->deferChapterImages && partOfBook())
                    pendingImages->append(result.size());
                else
                    image = chapterImage(*source_, pointer.getNode(), batch);
            }
            result.append({ title, pointer.isNull() ? QString() : qstring(child->getPath(&cursor)),
                            start, depth, 0, image });
            if (positions)
                positions->append(ldomXPointerEx(pointer));
            visit(child, depth + 1, level + 1);
        }
    };
    // The entries get their pages above. LVDocView::getToc() would first compute
    // the page of every entry itself, which nothing here reads.
    visit(engine_->getDocument()->getToc(), 0, 0);
    return result;
}

void EngineDocument::setChapters(QVector<ChapterLink> contents, QVector<ChapterLink> graph)
{
    if (!engine_)
        return;
    if (contents.size() > maximumChapterEntries)
        contents.resize(maximumChapterEntries);
    if (graph.size() > maximumChapterEntries)
        graph.resize(maximumChapterEntries);
    // An unresolved native list must not hide the publication's usable TOC.
    // Keep partially resolved lists and the native word-count graph intact.
    if (std::none_of(contents.cbegin(), contents.cend(),
                     [](const ChapterLink &chapter) { return !chapter.position.isEmpty(); })) {
        contents.clear();
    }
    externalChapters_ = !contents.isEmpty() || !graph.isEmpty();
    contents_ = std::move(contents);
    graph_ = std::move(graph);
    if (full_)
        full_->setChapters(contents_, graph_);
}

QVector<ChapterLink> EngineDocument::chapterPages(QVector<ChapterLink> links,
                                                  ChapterPositions *positions) const
{
    if (!engine_)
        return {};
    for (auto &link : links) {
        stopPoint();
        auto pointer = engine_->getDocument()->createXPointer(cre(link.position));
        link.page = !pointer.isNull() && inWindow(pointer.getNode()) ? engine_->placedPage(pointer)
                                                                     : -1;
        positions->append(ldomXPointerEx(pointer));
    }
    return links;
}

QVector<ChapterLink> EngineDocument::chapterGraph() const
{
    if (!engine_)
        return {};
    // The graph takes its positions in this window from the contents.
    if (windowFirst_ >= 0 && !externalChapters_ && !graph_.isEmpty())
        chapters();
    return chapterIndex(graphIndex_, graph_, false).links;
}

const EngineDocument::ChapterIndex *
EngineDocument::chapterIndexFor(const QVector<ChapterLink> &links) const
{
    const auto layout = layoutSignature();
    const auto indexes = { &contentsIndex_, &graphIndex_ };
    for (const auto *index : indexes)
        if (index->layout == layout && index->links.constData() == links.constData()
            && index->links.size() == links.size())
            return index;
    for (const auto *index : indexes)
        if (index->layout == layout && index->openingPositions && index->links == links)
            return index;
    return nullptr;
}

ldomXPointerEx EngineDocument::chapterPosition(const QVector<ChapterLink> &links, int entry) const
{
    const auto *index = chapterIndexFor(links);
    if (index)
        return index->progressPositions().at(entry);
    return ldomXPointerEx(engine_->getDocument()->createXPointer(cre(links[entry].position)));
}

int EngineDocument::chapterEndPage(const QVector<ChapterLink> &links, int next) const
{
    const auto &link = links[next];
    auto position = chapterPosition(links, next);
    if (position.isNull())
        return link.page;
    // The next chapter starts in a later slice, so this one fills the layout.
    if (link.page < 0 && slices() && inWindow(position.getNode()))
        return pages();
    const int column = engine_->getBookmarkPage(position, true);
    if (column < 0)
        return link.page;
    const int screen = engine_->screenOfColumn(column);
    // A chapter starting in the second column or below earlier text
    // shares its first screen with the preceding chapter.
    if (engine_->firstColumn(screen) != column)
        return screen + 1;
    return screen + (previousShownCharacter(position) && engine_->placedColumn(position) == column);
}

int EngineDocument::continuationPage(const QString &position, const QString &reference) const
{
    if (!engine_ || !inpageFootnotes_ || reference.isEmpty())
        return -1;
    auto *doc = engine_->getDocument();
    return engine_->screenOfColumn(engine_->noteColumn(doc->createXPointer(cre(position)),
                                                       doc->createXPointer(cre(reference))));
}

ChapterSelection EngineDocument::chapterSelection(const QVector<ChapterLink> &links) const
{
    const int current = page();
    return chapterSelectionAt(links, chapterAnchor(), current);
}

ChapterSelection EngineDocument::chapterSelectionAt(const QVector<ChapterLink> &links,
                                                    const QString &position, int page) const
{
    auto result = chapterAround(links, position);
    if (result.current >= 0) {
        // An entry before the window has no page. The chapter starts with the window.
        const int first = qMax(0, links[result.current].page);
        const int end = result.next < 0 ? pages() : chapterEndPage(links, result.next);
        const int last = qMax(first, qMin(end, pages()) - 1);
        result.page = qBound(1, page - first + 1, last - first + 1);
        result.pages = last - first + 1;
        estimateChapterPages(links, result);
    }
    return result;
}

QString EngineDocument::chapterTitle(const QString &position) const
{
    const auto links = chapters();
    const auto selected = chapterAround(links, position);
    if (selected.current >= 0) {
        const auto title = links[selected.current].title.trimmed();
        return title.isEmpty() ? strings::get("reader.untitled_chapter") : title;
    }
    return selected.next >= 0 ? strings::get("reader.front_matter") : QString();
}

bool EngineDocument::hasChapterPlace(const ChapterLink &link, const ldomXPointerEx &pointer) const
{
    // An entry outside the window or the slice has no page, but its position
    // still orders it before or after the text on screen.
    if (link.page >= 0)
        return slices() || link.page < pages();
    if (!inWindow(pointer.getNode()))
        return true;
    if (!slices())
        return false;
    // Hidden text has no page in any slice.
    for (auto *node = pointer.getNode(); node; node = node->getParentNode()) {
        if (!node->isElement())
            continue;
        const auto style = node->getStyle();
        if (!style.isNull() && style->display == css_d_none)
            return false;
    }
    return true;
}

ChapterSelection EngineDocument::chapterAround(const QVector<ChapterLink> &links,
                                               const QString &position) const
{
    if (!engine_)
        return {};
    auto *doc = engine_->getDocument();
    const ldomXPointerEx pointer(doc->createXPointer(cre(position)));
    if (pointer.isNull())
        return {};
    const auto result = chapterAt(links, pointer);
    // Nickel and links can give the start of a file, while the entry points to
    // an element inside it. The chapter is then the one of the first content,
    // as after a page turn. A selected entry keeps its own position.
    if (result.next < 0 || !pointer.isElement() || !inWindow(pointer.getNode())
        || (result.current >= 0 && links[result.current].position == position))
        return result;
    const auto content = [&] {
#ifdef KOBLAZE_SOURCE_TEXT
        const KoblazeSourceText sourceText(slices() ? doc : nullptr);
#endif
        return firstContentFrom(pointer);
    }();
    // Content on a later page does not name the chapter of an empty page.
    if (content.isNull() || chapterPosition(links, result.next).compare(content) > 0
        || engine_->placedPage(content) != engine_->placedPage(pointer))
        return result;
    return chapterAt(links, content);
}

ChapterSelection EngineDocument::chapterAt(const QVector<ChapterLink> &links,
                                           const ldomXPointerEx &current) const
{
    ChapterSelection result;
    auto *doc = engine_->getDocument();
    // Lists from chapters() and chapterGraph() for this layout are sorted
    // already, so a binary search compares only a few retained positions.
    const auto *index = chapterIndexFor(links);
    if (index && index->sorted && index->links.constData() == links.constData()) {
        const auto &order = index->order;
        int low = 0, high = order.size();
        bool resolved = true;
        while (low < high) {
            const int middle = low + (high - low) / 2;
            const auto &pointer = index->progressPositions().at(order[middle]);
            if (pointer.isNull()) {
                resolved = false;
                break;
            }
            if (pointer.compare(current) <= 0)
                low = middle + 1;
            else
                high = middle;
        }
        if (resolved) {
            // The last entry at or before `position` is current; with equal
            // positions the later list entry wins, as in the scan below.
            result.current = low > 0 ? order[low - 1] : -1;
            result.next = low < order.size() ? order[low] : -1;
            return result;
        }
    }
    ldomXPointerEx start, end;
    for (int i = 0; i < links.size(); ++i) {
        const auto pointer = index ? index->progressPositions().at(i)
                                   : ldomXPointerEx(doc->createXPointer(cre(links[i].position)));
        if (pointer.isNull() || !hasChapterPlace(links[i], pointer))
            continue;
        // Page numbers cannot distinguish two chapter starts on the same page.
        // Equal source positions keep the last entry in the supplied list.
        if (pointer.compare(current) <= 0) {
            if (start.isNull() || pointer.compare(start) >= 0) {
                start = pointer;
                result.current = i;
            }
        } else if (end.isNull() || pointer.compare(end) < 0) {
            end = pointer;
            result.next = i;
        }
    }
    return result;
}

PageInfo EngineDocument::pageInfo() const
{
    PageInfo info;
    const int total = pages();
    if (!engine_ || total <= 0)
        return info;
    const LayoutGeneration generation{ 0, layoutSignature() };
    if (windowFirst_ >= 0) {
        // The window can start or end inside a contents entry. Its page
        // indexes describe neither the entire chapter nor the entire book.
        info.bookPage = info.bookPages = Query<int>::pending(generation);
        info.chapterPage = info.chapterPages = Query<int>::pending(generation);
        info.bookProgress = Query<double>::pending(generation);
        return info;
    }
    info.bookPage = Query<int>::exact(page(), generation);
    info.bookPages = Query<int>::exact(total, generation);
    info.bookProgress = Query<double>::exact(double(page()) / total, generation);
    const auto chapter = chapterProgress();
    if (chapter.pages > 0) {
        info.chapterPage = Query<int>::exact(chapter.page - 1, generation);
        info.chapterPages = Query<int>::exact(chapter.pages, generation);
    } else {
        // A book without contents has no chapter to count pages in.
        info.chapterPage = info.chapterPages = Query<int>::unsupported({});
    }
    return info;
}

qint64 EngineDocument::chapterLoadMilliseconds() const
{
    return windowLoadMs_ >= 0 ? windowLoadMs_ * engineSlowdown() : -1;
}

ChapterProgress EngineDocument::chapterProgress() const
{
    return chapterProgressAt(chapterAnchor(), page());
}

ChapterProgress EngineDocument::chapterPageCount(const std::function<bool()> &current) const
{
    if (windowFirst_ < 0)
        return {};
    if (fullDocumentReady()) {
        const int page = noteReference_.isEmpty()
                ? full_->pagesOf({ anchor_ }, false, nullptr, current).value(0, -1)
                : full_->continuationPage(anchor_, noteReference_);
        if (page >= 0) {
            auto chapter = full_->chapterProgressAt(chapterAnchor(), page);
            if (chapter.pages > 0) {
                chapter.paging = ChapterProgress::Paging::Exact;
                return chapter;
            }
        }
    }
    if (chapters().isEmpty())
        return {};

    const ChapterProgress pending{ {}, 0, 0, ChapterProgress::Paging::Pending };
    // The chapter must start at the beginning of its item. A heading
    // lower on the first screen of the next item can share that screen
    // with this chapter, even when both anchors map to spine-start pages.
    const int item = spineItemIndex(chapterAnchor());
    const auto &index = contentsIndex_;
    const int entry = index.spineChapters.value(item, -1);
    const int next = index.spineChapters.value(item + 1, -1);
    if (entry < 0 || (next < 0 && item + 1 < spineItemCount_))
        return pending;
    const auto &map = pageMap();
    if (!map.complete())
        return pending;
    const auto chapterStart = [&](int indexInContents) {
        const auto &link = index.links[indexInContents];
        return link.page >= 0 ? link.position
                              : chapterBoundaryPosition(index.links, indexInContents);
    };
    QStringList starts{ chapterStart(entry) };
    if (next >= 0)
        starts.append(chapterStart(next));
    for (int i = 0; i < starts.size(); ++i)
        if (starts[i].isEmpty() || textFraction(item + i, starts[i], false, current) != 0)
            return pending;
    const auto bounds = chapterBookPages(starts, current);
    if (bounds.value(0, 0) != qRound(map.pagesBefore(item)) + 1
        || (next >= 0 && bounds.value(1, 0) != qRound(map.pagesBefore(item + 1)) + 1))
        return pending;
    return {};
}

ChapterProgress EngineDocument::chapterProgressAt(const QString &position, int page) const
{
    const auto links = chapters();
    auto selected = chapterSelectionAt(links, position, page);
    if (selected.current >= 0) {
        auto title = links[selected.current].title.trimmed();
        if (title.isEmpty())
            title = strings::get("reader.untitled_chapter");
        // A story title and its first numbered section can start on the
        // same screen. Keep the title and both destinations, but count the
        // section from this screen so the next turn continues its countdown.
        while (selected.next == selected.current + 1 && links[selected.current].page == page
               && links[selected.next].page == page
               && links[selected.next].depth > links[selected.current].depth) {
            const auto child = chapterSelectionAt(links, links[selected.next].position, page);
            if (child.current != selected.next)
                break;
            selected = child;
        }
        return { title, selected.page, selected.pages };
    }
    if (selected.next >= 0)
        return { strings::get("reader.front_matter"), page + 1,
                 qMax(1, chapterEndPage(links, selected.next)) };
    return {};
}

QString EngineDocument::textFontFace() const
{
    if (!face_.isEmpty() || !engine_)
        return face_;
    ldomXPointer pointer = engine_->getBookmark(false);
    ldomNode *node = pointer.isNull() ? nullptr : pointer.getNode();
    if (node && node->isText())
        node = node->getParentNode();
    if (!node || !node->isElement())
        return {};
    const auto font = node->getFont();
    return font.isNull() ? QString() : QString::fromUtf8(font->getTypeFace().c_str());
}

int EngineDocument::embeddedFontCount() const
{
    if (source_ && source_->embeddedFonts >= 0) {
        return source_->embeddedFonts;
    }
    if (!engine_ || !engine_->getDocument())
        return 0;
    auto *document = engine_->getDocument();
    lString32Collection registered;
    fontMan->getRegisteredDocumentFontList(document->getDocIndex(), registered);
    QSet<QString> families;
    auto &fonts = document->getEmbeddedFontList();
    for (int i = 0; i < fonts.length(); ++i) {
        const auto *font = fonts[i];
        // Fonts that were not read are listed, not registered.
        if (!font->getIsLocal()
            && (fontsSkipped_ || registered.contains(Utf8ToUnicode(font->getFace()))))
            families.insert(QString::fromUtf8(font->getFace().c_str()));
    }
    return families.size();
}

QJsonObject EngineDocument::state() const
{
    auto result = settingsState();
    const auto estimate = pageEstimateRecord(result);
    if (source_ && !source_->wholeBodyFont.isEmpty())
        result["whole_body_font"] = source_->wholeBodyFont;
    if (!noteReference_.isEmpty())
        result["note_reference"] = noteReference_;
    if (engine_) {
        const auto props = engine_->getDocProps();
        const auto title = qstring(props->getStringDef("doc.title.direction"));
        const auto creators = qstring(props->getStringDef("doc.creator.directions"));
        if (title == "r" || title == "l")
            result["title_direction"] = title;
        if (creators.contains('r') || creators.contains('l'))
            result["creator_directions"] = creators;
    }
    if (!estimate.isEmpty())
        result["page_estimate"] = estimate;
    return result;
}

QJsonObject EngineDocument::settingsState() const
{
    return kobalt::qt::object(
            { { "language", engine_ ? qstring(engine_->getLanguage()) : QString() },
              { "position", position() },
              { "font_pixels", pixels_ },
              { "line_spacing", spacing_ },
              { "paragraph_spacing", paragraphSpacing_ },
              { "paragraph_indent", paragraphIndent_ },
              { "paragraph_indent_skip_opening", skipOpeningIndent_ },
              { "beautifier_initials", beautifierInitials_ },
              { "beautifier_spacing", beautifierSpacing_ },
              { "beautifier_indent", beautifierIndent_ },
              { "line_spacing_version", 1 },
              { "font_face", face_ },
              { "default_font_face", defaultFace_ },
              { "serif_font_face", fallbackFaces_[0] },
              { "sans_font_face", fallbackFaces_[1] },
              { "monospace_font_face", fallbackFaces_[2] },
              { "margin_pixels", margin_ },
              { "top_margin_pixels", topMargin_ },
              { "bottom_margin_pixels", bottomMargin_ },
              { "text_alignment", alignment_ },
              { "weight_steps", weight_ },
              { "font_weight", axisWeight_ },
              { "font_optical_size", opticalSize_ },
              { "bold_reading", bionic_ },
              { "hyphenation", hyphenation_ },
              { "dark_mode", darkMode_ },
              { "hide_nonlinear_fragments", hideNonlinearFragments_ },
              { "inpage_footnotes", inpageFootnotes_ },
              { "keep_footnotes_together", keepFootnotesTogether_ },
              { "normalize_page_margins", normalizePageMargins_ },
              { "normalize_wrapper_margins", normalizeWrapperMargins_ },
              { "normalize_text_colors", normalizeTextColors_ },
              { "normalize_light_weights", normalizeLightWeights_ },
              { "normalize_blank_pages", normalizeBlankPages_ },
              { "normalize_body_font_size", normalizeBodyFontSize_ },
              { "reduce_chapter_spacing", reduceChapterSpacing_ },
              { "vertical_justification", verticalSpacing_ },
              { "vertical_spacing_scope", verticalSpacingScope_ },
              { "columns", columns_ },
              { "two_columns_landscape", twoColumnsLandscape_ },
              { "chapter_starts_spread", chapterStartsSpread_ },
              { "column_spacing_percent", columnSpacingPercent_ },
              { "column_spacing", columnSpacing_ },
              { "word_spacing", wordSpacing_ },
              { "justification_tracking", justificationTracking_ },
              { "smart_justification", smartJustification_ },
              { "hanging_punctuation", hangingPunctuation_ },
              { "ruled_lines", ruledLines_ },
              { "ruled_lines_shade", ruledShade_ },
              { "ruled_lines_width", ruledWidth_ },
              { "ruled_lines_offset", ruledOffset_ },
              { "widows_orphans", widowsOrphans_ },
              { "dom_version", domVersion_ },
              { "page_progression_rtl",
                engine_
                        && engine_->getDocument()->getProps()->getStringDef(
                                   "doc.page-progression-direction")
                                == U"rtl" },
              { "imported_native_location", nativeLocation_ } });
}
} // namespace kobalt
