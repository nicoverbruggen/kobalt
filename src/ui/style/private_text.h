#pragma once

#include <QByteArray>
#include <QFont>
#include <QMap>
#include <QColor>
#include <QImage>
#include <QLabel>
#include <QString>
#include <QVector>

#include <functional>

class QPainter;

namespace kobalt {
class AssetBundle;
}

namespace kobalt::ui {
// Owns independent font bytes and faces on the GUI thread. It never shares
// CREngine's worker-owned font manager or changes Qt's font database.
// `checked` holds font bytes that the caller has already checked against the
// manifest. They are used instead of reading those files again.
bool initializePrivateInterfaceText(const AssetBundle &assets, bool opening = false,
                                    const QMap<QString, QByteArray> &checked = {});
// Font buffers only; glyphs and shaped text have separate bounded caches.
// A ceiling for safety, not memory set aside: one book face, the bundled
// CJK collection and the interface faces fit together without eviction.
inline constexpr qint64 privateInterfaceFontBudget = 100LL * 1024 * 1024;
// Count retained font buffers once, including collections with several faces.
qint64 privateInterfaceFontBytes();
// Warm the regular faces drawn on a new reader's page and controls. They
// remain eligible for eviction under the normal private font budget.
void prepareReaderText();
// Shapes `text` once with a throwaway face on the calling thread. HarfBuzz
// sets up its shared tables on first use, so the first interface text drawn
// afterwards does not pay for it. Safe on any thread.
void warmTextShaping(const QByteArray &font, const QString &text);
// Registers metadata only. Each style's bytes load when first rendered and
// may be evicted between layouts. Qt's font loader never sees them.
// Remember unreadable files until the next book or a refresh of their folder.
bool registerPrivateInterfaceFont(const QString &path, const QString &expectedFamily);
bool privateInterfaceFontRegistered(const QString &family);
// Loads the registered faces of each family now and keeps them, with the
// bundled interface faces, out of eviction. Families kept by an earlier call
// can be evicted again. False if a face could not be loaded.
bool keepPrivateInterfaceFamilies(const QStringList &families);
// A new reader may have a new font catalog, including files replaced over USB.
void retryFailedPrivateInterfaceFonts();
// GUI-thread only, between readers. Forget a replaced host folder and text derived from its faces.
void forgetPrivateInterfaceFonts(const QString &directory);
// Whether the bundled or registered face of this font has every letter of the
// text, so that no fallback face takes part in drawing it.
bool privateFontCovers(const QFont &font, const QString &text);
// Bundled interface and fallback font files by name, for font previews.
QMap<QString, QString> privateInterfaceFontFiles();

// Sample sizes in device pixels, from the interface metrics.
struct FontPreviewScale
{
    int inkHeight, base, minimum, maximum, lineGap;
};

// Uses isolated file-backed faces and retains no font bytes. Returns an 8-bit coverage bitmap.
// Characters the font lacks use the bundled `fallbacks` from privateInterfaceFontFiles().
// `axisWeight` selects a variable font's weight; 0 keeps the font's default.
QImage renderFontPreviewBitmap(const QStringList &files, const QString &family, const QString &text,
                               QSize size, const FontPreviewScale &scale, int weight,
                               bool boldReading, bool centered, bool wrap,
                               const QMap<QString, QString> &fallbacks = {}, int axisWeight = 0);

struct PrivateText
{
    QImage image;
    int advance = 0;
    int height = 0;
    int missingGlyphs = 0;
    int lineAscent = 0;
    int lineHeight = 0;
    QPoint origin;
};
enum class PrivateTextEmphasis { Synthetic, FontFace };
enum class TextDigits { Default, Tabular };

struct PrivateTextStyle
{
    int start = 0, length = 0;
    QFont font;
    QColor color;
    int baselineShift = 0;
    QImage image{};
    QColor background{};
};

// All application text uses private painting once font sources are initialized.
bool needsPrivateText(const QString &text, const QFont &font);
bool privateFontFixedPitch(const QFont &font);
// Everything besides the text and its ranges that decides how private text in
// this font lays out when no weight is named: the font, the interface weight
// and the faces registered so far. Layouts kept outside this file include it
// in their key. Empty while a font preview renders, which keeps none.
QString privateLayoutKey(const QFont &font);
PrivateText renderPrivateText(const QString &text, const QFont &font, int weight = -1,
                              const QVector<QPair<int, int>> &boldRanges = {},
                              const QVector<QPair<int, int>> &underlineRanges = {},
                              PrivateTextEmphasis emphasis = PrivateTextEmphasis::Synthetic,
                              Qt::LayoutDirection direction = Qt::LayoutDirectionAuto,
                              const QVector<PrivateTextStyle> &styles = {},
                              QRect *inkBounds = nullptr);
// Paints the source coverage with this ink and shares the result across repaints.
// When requested, inkBounds encloses its nontransparent pixels in image coordinates.
QImage tintedPrivateText(const QImage &image, const QColor &color, QRect *inkBounds = nullptr);
int measurePrivateText(const QString &text, const QFont &font,
                       const QVector<QPair<int, int>> &boldRanges = {},
                       PrivateTextEmphasis emphasis = PrivateTextEmphasis::Synthetic,
                       Qt::LayoutDirection direction = Qt::LayoutDirectionAuto);
PrivateText measurePrivateTextLayout(const QString &text, const QFont &font,
                                     const QVector<QPair<int, int>> &boldRanges = {},
                                     PrivateTextEmphasis emphasis = PrivateTextEmphasis::Synthetic,
                                     Qt::LayoutDirection direction = Qt::LayoutDirectionAuto,
                                     const QVector<PrivateTextStyle> &styles = {});
// Returns the UTF-16 offset of the shaped cluster at x, or -1 outside text.
int privateTextOffsetAt(const QString &text, const QFont &font, qreal x,
                        Qt::LayoutDirection direction, const QVector<PrivateTextStyle> &styles);
QRectF privateTextRangeBounds(const QString &text, const QFont &font, int start, int end,
                              Qt::LayoutDirection direction,
                              const QVector<PrivateTextStyle> &styles);

// One letter with its marks, as a cursor moves past it. Its left and right
// edges are in pixels from the left edge of the line.
struct PrivateTextCell
{
    int start, end;
    qreal left, right;
    bool rightToLeft;
};

// The letters of one line in text order. Pass the same ranges and direction
// as when drawing the line, because both can change where letters stand.
QVector<PrivateTextCell> privateTextCells(const QString &text, const QFont &font,
                                          const QVector<QPair<int, int>> &underlineRanges = {},
                                          Qt::LayoutDirection direction = Qt::LayoutDirectionAuto);
// Draws only the letters between left and right, in pixels from the left edge
// of the line, for a line that can be much wider than what shows of it.
PrivateText renderPrivateTextPart(const QString &text, const QFont &font, int left, int right,
                                  const QVector<QPair<int, int>> &underlineRanges = {},
                                  Qt::LayoutDirection direction = Qt::LayoutDirectionAuto);
QSize measurePrivateTextSize(const QString &text, const QFont &font);
// Returns the furthest grapheme end after start and at or before limit whose
// text fits width, or start when none fits. ends lists every grapheme end in
// order, and measure(end) returns the advance of the text from start to end.
// Advances grow with the text, so the search interpolates from the advances
// it measures. unitAdvance carries the advance per UTF-16 unit from one line
// to the next; start it at zero.
int fittingTextEnd(const QVector<int> &ends, int start, int limit, int width,
                   const std::function<int(int end)> &measure, qreal &unitAdvance);
QString elidePrivateText(const QString &text, const QFont &font, int width,
                         const QVector<QPair<int, int>> &boldRanges = {},
                         TextDigits digits = TextDigits::Default);
int interfaceTextWidth(const QString &text, const QFont &font,
                       TextDigits digits = TextDigits::Default);
int interfaceLineHeight(const QFont &font);
int interfaceLineAscent(const QFont &font);
int centeredTextBaseline(const QRect &area, const QFont &font);
void drawTextAtBaseline(QPainter &painter, int x, int baseline, const QString &text, int weight,
                        TextDigits digits);
QRect interfaceInkBounds(const QString &text, const QFont &font);
QString elideInterfaceText(const QString &text, const QFont &font, int width,
                           TextDigits digits = TextDigits::Default);
void drawInterfaceText(QPainter &painter, const QRect &area, const QString &text,
                       Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignVCenter, int weight = -1,
                       const QVector<QPair<int, int>> &boldRanges = {},
                       TextDigits digits = TextDigits::Default);
// Center the font's line box so changing the text cannot move the baseline.
void drawLineCenteredText(QPainter &painter, const QRect &area, const QString &text,
                          Qt::Alignment alignment = Qt::AlignLeft);
// Centers the ink of the letters vertically instead of the line box.
void drawOpticalPrivateText(QPainter &painter, const QRect &area, const QString &text,
                            Qt::Alignment alignment = Qt::AlignLeft, int weight = -1,
                            const QVector<QPair<int, int>> &boldRanges = {},
                            TextDigits digits = TextDigits::Default);
// The same for one label of a row, such as a segment: a descender does not
// lift it above the baseline that its neighbours share.
void drawSegmentPrivateText(QPainter &painter, const QRect &area, const QString &text,
                            Qt::Alignment alignment = Qt::AlignHCenter);

} // namespace kobalt::ui
