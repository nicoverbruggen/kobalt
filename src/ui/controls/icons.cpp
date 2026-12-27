#include "icons.h"
#include "word_icons.h"
#include "ui/controls/buttons/button.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QIconEngine>
#include <QImage>
#include <QCache>
#include <QHash>
#include <QDataStream>
#include <QIODevice>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QTransform>
#include <QVariant>
#include "reader_icon_vectors.h"

namespace kobalt::ui {
// Feature IDs are local to the renderer. Adding one only changes this file and
// the feature header included by the controls that actually use it.
namespace {
enum class FeatureIcon { MyWords = int(ControlIcon::FirstFeature), End };
}

const ControlIcon wordIcons::MyWords = ControlIcon(FeatureIcon::MyWords);

namespace {
constexpr struct
{
    IconStyle style;
    const char *id;
} iconStyles[] = { { IconStyle::Plain, "plain" },     { IconStyle::Tiles, "tiles" },
                   { IconStyle::Rings, "rings" },     { IconStyle::SoftDisc, "soft_disc" },
                   { IconStyle::Keyline, "keyline" }, { IconStyle::InsetBadge, "inset_badge" } };
} // namespace

QStringList iconStyleIds()
{
    QStringList ids;
    for (const auto &entry : iconStyles)
        ids.append(QString::fromLatin1(entry.id));
    return ids;
}

QString iconStyleId(IconStyle style)
{
    for (const auto &entry : iconStyles)
        if (entry.style == style)
            return QString::fromLatin1(entry.id);
    return QStringLiteral("plain");
}

IconStyle iconStyleFromId(const QString &id)
{
    if (id == "pastel")
        return IconStyle::Tiles;
    for (const auto &entry : iconStyles)
        if (id == QLatin1String(entry.id))
            return entry.style;
    return IconStyle::Plain;
}

QString iconColorId(IconColor color)
{
    if (color == IconColor::NickelRed)
        return QStringLiteral("nickel_red");
    if (color == IconColor::NickelBlue)
        return QStringLiteral("nickel_blue");
    if (color == IconColor::Variety)
        return QStringLiteral("color");
    if (color == IconColor::Monochrome)
        return QStringLiteral("monochrome");
    return QStringLiteral("default");
}

IconColor iconColorFromId(const QString &id)
{
    if (id == "nickel_red")
        return IconColor::NickelRed;
    if (id == "nickel_blue")
        return IconColor::NickelBlue;
    if (id == "color")
        return IconColor::Variety;
    if (id == "monochrome")
        return IconColor::Monochrome;
    return IconColor::Default;
}

IconStyle widgetIconStyle(const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget()) {
        const auto value = widget->property("kobalt_icon_style");
        if (value.isValid())
            return static_cast<IconStyle>(value.toInt());
    }
    return IconStyle::Plain;
}

IconColor tabIconColor(const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget()) {
        const auto value = widget->property("kobalt_icon_color");
        if (value.isValid())
            return static_cast<IconColor>(value.toInt());
    }
    return IconColor::Monochrome;
}

namespace {
struct IconPaintColors
{
    QColor paper;
    QColor ink;
};

IconPaintColors iconPaintColors(IconStyle style, ControlIcon icon, const QColor &normalInk,
                                IconColor color)
{
    const bool lightInk = normalInk.lightness() > 128;
    QColor paper, ink;
    switch (icon) {
    case ControlIcon::Chapters:
    case ControlIcon::System:
    case ControlIcon::Bookmark:
        paper = QColor(255, 204, 215);
        ink = QColor(124, 32, 66);
        break;
    case ControlIcon::Compass:
    case ControlIcon::Display:
    case ControlIcon::Sync:
        paper = QColor(171, 231, 218);
        ink = QColor(16, 87, 77);
        break;
    case ControlIcon::Typography:
    case ControlIcon::Styling:
    case ControlIcon::Annotate:
        paper = QColor(225, 203, 250);
        ink = QColor(93, 48, 134);
        break;
    case ControlIcon::Light:
    case ControlIcon::Layout:
    case ControlIcon::Swipe:
    case ControlIcon::Undo:
        paper = QColor(255, 220, 153);
        ink = QColor(121, 65, 15);
        break;
    default:
        paper = QColor(186, 219, 253);
        ink = QColor(35, 77, 129);
        break;
    }
    if (color == IconColor::Monochrome) {
        ink = normalInk;
        paper = lightInk ? QColor(62, 62, 62) : QColor(225, 225, 225);
    } else if (color == IconColor::NickelRed) {
        ink = QColor(192, 0, 0);
        paper = QColor(255, 174, 174);
    } else if (color == IconColor::NickelBlue) {
        ink = QColor(0, 106, 172);
        paper = QColor(154, 219, 255);
    } else if (color == IconColor::Sage) {
        ink = QColor(39, 101, 63);
        paper = QColor(179, 221, 181);
    } else if (color == IconColor::Sepia) {
        ink = QColor(139, 75, 35);
        paper = QColor(242, 201, 145);
    } else if (color == IconColor::Default) {
        ink = QColor(35, 86, 156);
        paper = QColor(169, 208, 255);
    }
    if (color != IconColor::Monochrome) {
        if (lightInk && style != IconStyle::Tiles)
            ink = paper;
        else if (style != IconStyle::Tiles && style != IconStyle::Rings
                 && color == IconColor::Variety)
            ink = ink.lighter(128);
    }
    return { paper, ink };
}
} // namespace

QColor tabIconSwatch(ControlIcon icon, const QColor &normalInk, IconColor color)
{
    return iconPaintColors(IconStyle::Plain, icon, normalInk, color).ink;
}

QColor accentColor(const QWidget *widget, ControlIcon icon, const QColor &normalInk)
{
    return tabIconSwatch(icon, normalInk, tabIconColor(widget));
}

QColor paintIconBackground(QPainter &painter, IconStyle style, ControlIcon icon, const QRect &area,
                           const QColor &normalInk, IconColor color)
{
    const auto colors = iconPaintColors(style, icon, normalInk, color);
    if (style == IconStyle::Plain)
        return colors.ink;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colors.paper);
    const int side = qMin(area.width(), area.height());
    QRectF tile(0, 0, side, side);
    tile.moveCenter(QRectF(area).center());
    if (style == IconStyle::Rings || style == IconStyle::Keyline) {
        const qreal stroke = qMax(1, side / 18);
        painter.setPen(QPen(colors.ink, stroke));
        painter.setBrush(Qt::NoBrush);
        const auto frame = tile.adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2);
        if (style == IconStyle::Rings)
            painter.drawEllipse(frame);
        else
            painter.drawRoundedRect(frame, side * .16, side * .16);
    } else if (style == IconStyle::SoftDisc) {
        auto tint = colors.ink;
        tint.setAlphaF(.18);
        painter.setBrush(tint);
        painter.drawEllipse(tile);
    } else if (style == IconStyle::InsetBadge) {
        painter.setBrush(colors.ink);
        painter.drawRoundedRect(tile, side * .18, side * .18);
    } else {
        painter.drawRoundedRect(tile, side * .28, side * .28);
    }
    painter.restore();
    if (style == IconStyle::InsetBadge)
        return normalInk.lightness() > 128 ? Qt::black : Qt::white;
    return colors.ink;
}

void paintStyledIcon(QPainter &painter, IconStyle style, ControlIcon icon, const QRect &area,
                     const QColor &normalInk, IconColor color)
{
    const auto ink = paintIconBackground(painter, style, icon, area, normalInk, color);
    const int side = qMin(area.width(), area.height());
    const int pad = style == IconStyle::Plain ? 0
            : style == IconStyle::Rings       ? side / 5
            : style == IconStyle::Tiles       ? side / 9
                                              : qRound(side * .135);
    paintOpeningIcon(painter, icon, area.adjusted(pad, pad, -pad, -pad), ink);
}

QStringList bookmarkIconNames()
{
    return { "map",      "compass",   "home",   "flag",     "heart",     "lightbulb", "people",
             "tree",     "sun",       "moon",   "crown",    "key",       "sword",     "warning",
             "scroll",   "eye",       "castle", "anchor",   "paw",       "flower",    "coffee",
             "rocket",   "lightning", "flame",  "planet",   "star",      "bookmark",  "dictionary",
             "chapters", "link",      "note",   "globe",    "mountains", "clock",     "calendar",
             "person",   "pencil",    "quotes", "question", "check",     "chat",      "image",
             "search",   "lock",      "books",  "music",    "skull",     "diamond" };
}

ControlIcon bookmarkIcon(const QString &name)
{
    const ControlIcon icons[] = {
        ControlIcon::Map,           ControlIcon::Compass,   ControlIcon::Home,
        ControlIcon::Flag,          ControlIcon::Heart,     ControlIcon::Lightbulb,
        ControlIcon::People,        ControlIcon::Tree,      ControlIcon::Light,
        ControlIcon::Moon,          ControlIcon::Crown,     ControlIcon::Key,
        ControlIcon::Sword,         ControlIcon::Warning,   ControlIcon::Scroll,
        ControlIcon::Display,       ControlIcon::Castle,    ControlIcon::Anchor,
        ControlIcon::Paw,           ControlIcon::Flower,    ControlIcon::Coffee,
        ControlIcon::Rocket,        ControlIcon::Lightning, ControlIcon::Flame,
        ControlIcon::Planet,        ControlIcon::Star,      ControlIcon::Bookmark,
        ControlIcon::Dictionary,    ControlIcon::Chapters,  ControlIcon::Link,
        ControlIcon::Note,          ControlIcon::Globe,     ControlIcon::Mountains,
        ControlIcon::Clock,         ControlIcon::Calendar,  ControlIcon::Person,
        ControlIcon::EditHighlight, ControlIcon::Quotes,    ControlIcon::Question,
        ControlIcon::CheckCircle,   ControlIcon::Chat,      ControlIcon::Image,
        ControlIcon::Search,        ControlIcon::Lock,      ControlIcon::Books,
        ControlIcon::Music,         ControlIcon::Skull,     ControlIcon::Diamond
    };
    const int index = bookmarkIconNames().indexOf(name);
    return index < 0 ? (name.startsWith("custom:") ? ControlIcon::Pin : ControlIcon::Star)
                     : icons[index];
}

namespace {
struct Geometry
{
    QPainterPath path;
    qreal canvas = 64;
    qreal stroke = 3.5;
    Qt::PenCapStyle cap = Qt::RoundCap;
    Qt::PenJoinStyle join = Qt::RoundJoin;
    bool filled = false;

    QRectF inkBounds() const
    {
        if (filled)
            return path.boundingRect();
        QPainterPathStroker stroker;
        stroker.setWidth(stroke);
        stroker.setCapStyle(cap);
        stroker.setJoinStyle(join);
        return stroker.createStroke(path).boundingRect();
    }
};

// The bold B of the Bold reading icon in a rounded square, drawn with
// Phosphor's 16 unit line on its 256 unit canvas.
QPainterPath boldSquare();

Geometry geometry(ControlIcon icon, bool sideButtons)
{
    Geometry result;
    auto &path = result.path;
    const auto line = [&path](qreal x1, qreal y1, qreal x2, qreal y2) {
        path.moveTo(x1, y1);
        path.lineTo(x2, y2);
    };
    if (icon == ControlIcon::BoldSquare) {
        // Every paint makes its icon again, and the path operations would
        // take milliseconds on a Kobo each time. The shape is made once.
        static const QPainterPath shape = boldSquare();
        result.canvas = 256;
        result.filled = true;
        path = shape;
    } else if (icon >= ControlIcon::SearchChapter && icon <= ControlIcon::SearchAfter) {
        result.canvas = 256;
        result.filled = true;
        const char *names[] = { "book-open-text", "arrow-line-left", "arrow-line-right" };
        phosphorGeometry(QString::fromLatin1(names[int(icon) - int(ControlIcon::SearchChapter)]),
                         path);
    } else if (icon >= ControlIcon::ClockCountdown && icon <= ControlIcon::TextTSlash) {
        static const char *const names[] = { "clock-countdown", "cpu",         "eye-closed",
                                             "moon-stars",      "palette",     "percent",
                                             "text-t",          "text-t-slash" };
        static_assert(
                sizeof(names) / sizeof(*names)
                == size_t(int(ControlIcon::TextTSlash) - int(ControlIcon::ClockCountdown) + 1));
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QString::fromLatin1(names[int(icon) - int(ControlIcon::ClockCountdown)]),
                         path);
    } else if (icon == ControlIcon::WidowsOrphans) {
        line(11, 18, 34, 18);
        line(11, 32, 37, 32);
        line(11, 46, 29, 46);
        path.moveTo(44, 14);
        path.lineTo(51, 14);
        path.lineTo(51, 50);
        path.lineTo(44, 50);
    } else if (icon == ControlIcon::HangingPunctuation) {
        line(11, 20, 36, 20);
        line(11, 35, 40, 35);
        line(11, 49, 30, 49);
        path.moveTo(51.8, 21);
        path.cubicTo(51.8, 26, 49.6, 29, 47, 30);
        QPainterPathStroker stroke;
        stroke.setWidth(result.stroke);
        stroke.setCapStyle(result.cap);
        stroke.setJoinStyle(result.join);
        QPainterPath dot;
        dot.addEllipse(QPointF(49, 20), 3.5, 3.5);
        path = stroke.createStroke(path).united(dot);
        result.filled = true;
    } else if (icon == ControlIcon::RuledLines) {
        // A letter on the first of three full-width rules.
        path.moveTo(22, 24);
        path.lineTo(29, 9);
        path.lineTo(36, 24);
        line(24.5, 19, 33.5, 19);
        line(11, 30, 53, 30);
        line(11, 42, 53, 42);
        line(11, 54, 53, 54);
    } else if (icon >= ControlIcon::Lotus && icon <= ControlIcon::Gauge) {
        static const char *const names[] = { "flower-lotus", "text-b",   "arrow-clockwise",
                                             "rows",         "hand-tap", "tree-view",
                                             "gauge" };
        static_assert(sizeof(names) / sizeof(*names)
                      == size_t(int(ControlIcon::Gauge) - int(ControlIcon::Lotus) + 1));
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QString::fromLatin1(names[int(icon) - int(ControlIcon::Lotus)]), path);
        if (icon == ControlIcon::HardwareButtons) {
            QTransform turn;
            turn.translate(result.canvas, 0);
            path = turn.rotate(90).map(path);
        }
    } else if (icon == ControlIcon::SearchOptions) {
        result.stroke = 4;
        const auto slider = [&](int x, int y) {
            line(6, y, x - 6, y);
            path.addEllipse(QPointF(x, y), 6, 6);
            line(x + 6, y, 58, y);
        };
        slider(21, 12);
        slider(43, 32);
        slider(21, 52);
    } else if (icon == ControlIcon::FitImage) {
        line(22, 9, 9, 9);
        line(9, 9, 9, 22);
        line(42, 9, 55, 9);
        line(55, 9, 55, 22);
        line(9, 42, 9, 55);
        line(9, 55, 22, 55);
        line(42, 55, 55, 55);
        line(55, 55, 55, 42);
        path.addRect(20, 23, 24, 18);
    } else if (icon == ControlIcon::Door) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("door-open"), path);
    } else if (icon == ControlIcon::Ruler) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("ruler"), path);
    } else if (icon == ControlIcon::LockOpen) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("lock"), path);
        // Open the right side of the shackle without changing the lock body.
        QPainterPath gap;
        gap.addRect(QRectF(152, 56, 32, 24));
        path = path.subtracted(gap);
    } else if (icon == ControlIcon::ZoomIn || icon == ControlIcon::ZoomOut) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("magnifying-glass"), path);
        QPainterPath sign;
        sign.setFillRule(Qt::WindingFill);
        sign.addRect(80, 104, 64, 16);
        if (icon == ControlIcon::ZoomIn)
            sign.addRect(104, 80, 16, 64);
        path = path.united(sign);
    } else if (icon == ControlIcon::Bold) {
        // Bold reading: a bold B beside a regular o, as the feature sets the
        // start of a word in bold. The outlines come from IBM Plex Sans, on
        // Phosphor's canvas; assets/icons/bold-reading.svg is the same shape.
        result.canvas = 256;
        result.filled = true;
        path.setFillRule(Qt::WindingFill);
        path.moveTo(28, 63.63);
        path.lineTo(89.47, 63.63);
        path.cubicTo(99.99, 63.63, 108.18, 66.59, 114.04, 72.51);
        path.cubicTo(119.9, 78.44, 122.83, 86.3, 122.83, 96.09);
        path.cubicTo(122.83, 100.92, 122.2, 105.03, 120.93, 108.42);
        path.cubicTo(119.66, 111.8, 117.97, 114.58, 115.85, 116.76);
        path.cubicTo(113.74, 118.93, 111.26, 120.54, 108.42, 121.56);
        path.cubicTo(105.58, 122.59, 102.52, 123.16, 99.26, 123.29);
        path.lineTo(99.26, 124.37);
        path.cubicTo(102.28, 124.37, 105.46, 124.92, 108.78, 126.01);
        path.cubicTo(112.1, 127.09, 115.16, 128.82, 117.94, 131.17);
        path.cubicTo(120.72, 133.53, 123.04, 136.58, 124.92, 140.33);
        path.cubicTo(126.79, 144.08, 127.73, 148.67, 127.73, 154.11);
        path.cubicTo(127.73, 159.07, 126.91, 163.75, 125.28, 168.16);
        path.cubicTo(123.65, 172.58, 121.38, 176.41, 118.48, 179.68);
        path.cubicTo(115.58, 182.94, 112.13, 185.51, 108.15, 187.38);
        path.cubicTo(104.16, 189.26, 99.8, 190.19, 95.09, 190.19);
        path.lineTo(28, 190.19);
        path.lineTo(28, 63.63);
        path.closeSubpath();
        path.moveTo(55.56, 166.98);
        path.lineTo(87.29, 166.98);
        path.cubicTo(90.92, 166.98, 93.79, 165.99, 95.91, 163.99);
        path.cubicTo(98.02, 162, 99.08, 159.19, 99.08, 155.56);
        path.lineTo(99.08, 149.4);
        path.cubicTo(99.08, 145.77, 98.02, 142.96, 95.91, 140.96);
        path.cubicTo(93.79, 138.97, 90.92, 137.97, 87.29, 137.97);
        path.lineTo(55.56, 137.97);
        path.lineTo(55.56, 166.98);
        path.closeSubpath();
        path.moveTo(55.56, 115.49);
        path.lineTo(82.94, 115.49);
        path.cubicTo(86.57, 115.49, 89.41, 114.46, 91.46, 112.41);
        path.cubicTo(93.52, 110.35, 94.55, 107.51, 94.55, 103.88);
        path.lineTo(94.55, 98.44);
        path.cubicTo(94.55, 94.82, 93.52, 91.98, 91.46, 89.92);
        path.cubicTo(89.41, 87.87, 86.57, 86.84, 82.94, 86.84);
        path.lineTo(55.56, 86.84);
        path.lineTo(55.56, 115.49);
        path.closeSubpath();
        path.moveTo(185.75, 192.37);
        path.cubicTo(179.47, 192.37, 173.72, 191.22, 168.53, 188.92);
        path.cubicTo(163.33, 186.63, 158.89, 183.33, 155.2, 179.04);
        path.cubicTo(151.51, 174.75, 148.64, 169.61, 146.59, 163.63);
        path.cubicTo(144.53, 157.65, 143.5, 150.91, 143.5, 143.41);
        path.cubicTo(143.5, 136.04, 144.53, 129.33, 146.59, 123.29);
        path.cubicTo(148.64, 117.24, 151.51, 112.07, 155.2, 107.78);
        path.cubicTo(158.89, 103.49, 163.33, 100.2, 168.53, 97.9);
        path.cubicTo(173.72, 95.6, 179.47, 94.46, 185.75, 94.46);
        path.cubicTo(192.04, 94.46, 197.75, 95.6, 202.89, 97.9);
        path.cubicTo(208.02, 100.2, 212.47, 103.49, 216.21, 107.78);
        path.cubicTo(219.96, 112.07, 222.86, 117.24, 224.92, 123.29);
        path.cubicTo(226.97, 129.33, 228, 136.04, 228, 143.41);
        path.cubicTo(228, 150.91, 226.97, 157.65, 224.92, 163.63);
        path.cubicTo(222.86, 169.61, 219.96, 174.75, 216.21, 179.04);
        path.cubicTo(212.47, 183.33, 208.02, 186.63, 202.89, 188.92);
        path.cubicTo(197.75, 191.22, 192.04, 192.37, 185.75, 192.37);
        path.closeSubpath();
        path.moveTo(185.75, 179.5);
        path.cubicTo(193.61, 179.5, 200.02, 177.08, 204.97, 172.24);
        path.cubicTo(209.93, 167.41, 212.41, 160.03, 212.41, 150.12);
        path.lineTo(212.41, 136.7);
        path.cubicTo(212.41, 126.79, 209.93, 119.42, 204.97, 114.58);
        path.cubicTo(200.02, 109.75, 193.61, 107.33, 185.75, 107.33);
        path.cubicTo(177.89, 107.33, 171.49, 109.75, 166.53, 114.58);
        path.cubicTo(161.58, 119.42, 159.1, 126.79, 159.1, 136.7);
        path.lineTo(159.1, 150.12);
        path.cubicTo(159.1, 160.03, 161.58, 167.41, 166.53, 172.24);
        path.cubicTo(171.49, 177.08, 177.89, 179.5, 185.75, 179.5);
        path.closeSubpath();
    } else if (icon == ControlIcon::Battery) {
        result.stroke = 4;
        path.addRoundedRect(QRectF(5, 17, 47, 30), 4, 4);
        line(59, 27, 59, 37);
        for (int x : { 14, 23, 32 })
            line(x, 25, x, 39);
    } else if (icon == ControlIcon::DeviceRotate) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("device-rotate"), path);
    } else if (icon == ControlIcon::Camera || icon == ControlIcon::Power) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(icon == ControlIcon::Camera ? QStringLiteral("camera")
                                                     : QStringLiteral("power"),
                         path);
    } else if (icon == ControlIcon::More) {
        // Keep the original dot centers while giving them more ink at toolbar sizes.
        result.canvas = 256;
        result.filled = true;
        for (int x : { 60, 128, 196 })
            path.addEllipse(QPointF(x, 128), 20, 20);
    } else if (icon == wordIcons::MyWords || icon == ControlIcon::WordsAdd) {
        result.canvas = 24;
        result.stroke = 1.55;
        const bool add = icon == ControlIcon::WordsAdd;
        const int right = add ? 10 : 19;
        path.moveTo(right, 21);
        path.lineTo(5, 21);
        path.quadTo(3, 21, 3, 19);
        path.lineTo(3, 5);
        path.quadTo(3, 3, 5, 3);
        path.lineTo(19, 3);
        path.lineTo(19, add ? 10 : 17);
        path.moveTo(3, 19);
        path.quadTo(3, 17, 5, 17);
        path.lineTo(right, 17);
        const int center = add ? 10 : 11;
        path.moveTo(center - 3, 13);
        path.lineTo(center, 6);
        path.lineTo(center + 3, 13);
        line(center - 2, 11, center + 2, 11);
        if (add) {
            line(14, 17, 22, 17);
            line(18, 13, 18, 21);
        } else {
            line(18, 17, 18, 21);
        }
    } else if (icon == ControlIcon::WordsSaved) {
        result.canvas = 24;
        result.filled = true;
        // Cut the letter and check out of the ink so both follow the current theme.
        static const QPainterPath savedWord = [] {
            QPainterPathStroker pen;
            pen.setWidth(1.55);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            QPainterPath cover;
            cover.addRoundedRect(QRectF(2.25, 2.25, 17.5, 15.5), 2, 2);
            const QPointF center(18, 18);
            QPainterPath clearance, badge, check;
            clearance.addEllipse(center, 6.8, 6.8);
            badge.addEllipse(center, 5.4, 5.4);
            check.moveTo(15.2, 18);
            check.lineTo(17.3, 20.1);
            check.lineTo(20.9, 15.9);
            QPainterPath letter;
            letter.moveTo(5.8, 13.2);
            letter.lineTo(9.1, 6);
            letter.lineTo(12.4, 13.2);
            letter.moveTo(7, 11);
            letter.lineTo(11.2, 11);
            QPainterPath spine;
            spine.moveTo(3, 14);
            spine.lineTo(3, 19);
            spine.quadTo(3, 21, 5, 21);
            spine.lineTo(10, 21);
            return cover.subtracted(clearance)
                    .subtracted(pen.createStroke(letter))
                    .united(pen.createStroke(spine))
                    .united(badge.subtracted(pen.createStroke(check)));
        }();
        path = savedWord;
    } else if (icon == ControlIcon::BookmarkAdd || icon == ControlIcon::BookmarkRemove
               || icon == ControlIcon::ExportAction) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(icon == ControlIcon::ExportAction ? QStringLiteral("export")
                                                           : QStringLiteral("bookmark-simple"),
                         path);
        if (icon == ControlIcon::BookmarkAdd) {
            QPainterPath horizontal, vertical;
            horizontal.addRect(96, 104, 64, 16);
            vertical.addRect(120, 80, 16, 64);
            path = path.united(horizontal.united(vertical));
        } else if (icon == ControlIcon::BookmarkRemove) {
            QPainterPath slash;
            slash.moveTo(40, 32);
            slash.lineTo(216, 224);
            QPainterPathStroker stroke;
            stroke.setCapStyle(Qt::RoundCap);
            stroke.setWidth(28);
            path = path.subtracted(stroke.createStroke(slash));
            stroke.setWidth(16);
            path = path.united(stroke.createStroke(slash));
        }
    } else if (icon >= ControlIcon::Flag && icon <= ControlIcon::Diamond) {
        const char *names[] = {
            "flag",    "heart",       "note",   "lightbulb", "globe",      "mountains",
            "tree",    "moon",        "clock",  "calendar",  "user",       "users",
            "crown",   "key",         "sword",  "quotes",    "question",   "check-circle",
            "warning", "chat-circle", "scroll", "image",     "books",      "castle-turret",
            "anchor",  "paw-print",   "flower", "coffee",    "music-note", "rocket",
            "planet",  "lightning",   "flame",  "skull",     "diamond"
        };
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QString::fromLatin1(names[int(icon) - int(ControlIcon::Flag)]), path);
    } else if (icon == ControlIcon::Pin || icon == ControlIcon::PinOff) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(8, 3);
        path.lineTo(16, 3);
        path.lineTo(15, 10);
        path.lineTo(19, 14);
        path.lineTo(5, 14);
        path.lineTo(9, 10);
        path.closeSubpath();
        line(12, 14, 12, 22);
        if (icon == ControlIcon::PinOff)
            line(3, 3, 21, 21);
    } else if (icon == ControlIcon::Star) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(12, 2);
        path.lineTo(15, 8.5);
        path.lineTo(22, 9.5);
        path.lineTo(17, 14.5);
        path.lineTo(18, 22);
        path.lineTo(12, 18.5);
        path.lineTo(6, 22);
        path.lineTo(7, 14.5);
        path.lineTo(2, 9.5);
        path.lineTo(9, 8.5);
        path.closeSubpath();
    } else if (icon == ControlIcon::Map) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(2, 5);
        path.lineTo(8, 2);
        path.lineTo(16, 5);
        path.lineTo(22, 2);
        path.lineTo(22, 19);
        path.lineTo(16, 22);
        path.lineTo(8, 19);
        path.lineTo(2, 22);
        path.closeSubpath();
        line(8, 2, 8, 19);
        line(16, 5, 16, 22);
    } else if (icon == ControlIcon::KeyboardShift || icon == ControlIcon::KeyboardCapsLock) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(12, 3);
        path.lineTo(21, 12);
        path.lineTo(16, 12);
        path.lineTo(16, icon == ControlIcon::KeyboardCapsLock ? 17 : 21);
        path.lineTo(8, icon == ControlIcon::KeyboardCapsLock ? 17 : 21);
        path.lineTo(8, 12);
        path.lineTo(3, 12);
        path.closeSubpath();
        if (icon == ControlIcon::KeyboardCapsLock)
            line(8, 21, 16, 21);
    } else if (icon == ControlIcon::KeyboardBackspace) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(8, 5);
        path.lineTo(22, 5);
        path.lineTo(22, 19);
        path.lineTo(8, 19);
        path.lineTo(1, 12);
        path.closeSubpath();
        line(11, 9, 17, 15);
        line(17, 9, 11, 15);
    } else if (icon == ControlIcon::KeyboardReturn) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(21, 4);
        path.lineTo(21, 14);
        path.lineTo(3, 14);
        line(3, 14, 9, 8);
        line(3, 14, 9, 20);
    } else if (icon == ControlIcon::Export) {
        // Regular-weight Phosphor icons retain their original 256-unit outlines.
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("file-zip"), path);
    } else if (icon >= ControlIcon::WifiNone && icon <= ControlIcon::WifiDisconnected) {
        static const char *names[] = { "wifi-none", "wifi-low", "wifi-medium", "wifi-high",
                                       "wifi-slash" };
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QString::fromLatin1(names[int(icon) - int(ControlIcon::WifiNone)]), path);
    } else if (icon == ControlIcon::Sync) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(4, 9);
        path.cubicTo(7, 2, 17, 2, 20, 9);
        line(20, 4, 20, 9);
        line(20, 9, 15, 9);
        path.moveTo(20, 15);
        path.cubicTo(17, 22, 7, 22, 4, 15);
        line(4, 20, 4, 15);
        line(4, 15, 9, 15);
    } else if (icon == ControlIcon::Redirect) {
        result.canvas = 24;
        result.stroke = 1.5;
        path.moveTo(5, 20);
        path.lineTo(5, 11);
        path.quadTo(5, 7, 9, 7);
        path.lineTo(20, 7);
        line(14, 1, 20, 7);
        line(20, 7, 14, 13);
    } else if (icon == ControlIcon::BluetoothOff) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("bluetooth-slash"), path);
    } else if (icon == ControlIcon::WikipediaSearch) {
        // Wikimedia's Wikipedia W favicon, from Wikimedia Commons. Keep the original outline.
        result.canvas = 128;
        result.filled = true;
        path.moveTo(120.85, 29.21);
        path.cubicTo(120.85, 29.62, 120.72, 29.99, 120.47, 30.33);
        path.cubicTo(120.21, 30.66, 119.94, 30.83, 119.63, 30.83);
        path.cubicTo(117.14, 31.07, 115.09, 31.87, 113.51, 33.24);
        path.cubicTo(111.92, 34.6, 110.29, 37.21, 108.6, 41.05);
        path.lineTo(82.8, 99.19);
        path.cubicTo(82.63, 99.73, 82.16, 100, 81.38, 100);
        path.cubicTo(80.77, 100, 80.3, 99.73, 79.96, 99.19);
        path.lineTo(65.49, 68.93);
        path.lineTo(48.85, 99.19);
        path.cubicTo(48.51, 99.73, 48.04, 100, 47.43, 100);
        path.cubicTo(46.69, 100, 46.2, 99.73, 45.96, 99.19);
        path.lineTo(20.61, 41.05);
        path.cubicTo(19.03, 37.44, 17.36, 34.92, 15.6, 33.49);
        path.cubicTo(13.85, 32.06, 11.4, 31.17, 8.27, 30.83);
        path.cubicTo(8, 30.83, 7.74, 30.69, 7.51, 30.4);
        path.cubicTo(7.27, 30.12, 7.15, 29.79, 7.15, 29.42);
        path.cubicTo(7.15, 28.47, 7.42, 28, 7.96, 28);
        path.cubicTo(10.22, 28, 12.58, 28.1, 15.05, 28.3);
        path.cubicTo(17.34, 28.51, 19.5, 28.61, 21.52, 28.61);
        path.cubicTo(23.58, 28.61, 26.01, 28.51, 28.81, 28.3);
        path.cubicTo(31.74, 28.1, 34.34, 28, 36.6, 28);
        path.cubicTo(37.14, 28, 37.41, 28.47, 37.41, 29.42);
        path.cubicTo(37.41, 30.36, 37.24, 30.83, 36.91, 30.83);
        path.cubicTo(34.65, 31, 32.87, 31.58, 31.57, 32.55);
        path.cubicTo(30.27, 33.53, 29.62, 34.81, 29.62, 36.4);
        path.cubicTo(29.62, 37.21, 29.89, 38.22, 30.43, 39.43);
        path.lineTo(51.38, 86.74);
        path.lineTo(63.27, 64.28);
        path.lineTo(52.19, 41.05);
        path.cubicTo(50.2, 36.91, 48.56, 34.23, 47.28, 33.03);
        path.cubicTo(46, 31.84, 44.06, 31.1, 41.46, 30.83);
        path.cubicTo(41.22, 30.83, 41, 30.69, 40.78, 30.4);
        path.cubicTo(40.56, 30.12, 40.45, 29.79, 40.45, 29.42);
        path.cubicTo(40.45, 28.47, 40.68, 28, 41.16, 28);
        path.cubicTo(43.42, 28, 45.49, 28.1, 47.38, 28.3);
        path.cubicTo(49.2, 28.51, 51.14, 28.61, 53.2, 28.61);
        path.cubicTo(55.22, 28.61, 57.36, 28.51, 59.62, 28.3);
        path.cubicTo(61.95, 28.1, 64.24, 28, 66.5, 28);
        path.cubicTo(67.04, 28, 67.31, 28.47, 67.31, 29.42);
        path.cubicTo(67.31, 30.36, 67.15, 30.83, 66.81, 30.83);
        path.cubicTo(62.29, 31.14, 60.03, 32.42, 60.03, 34.68);
        path.cubicTo(60.03, 35.69, 60.55, 37.26, 61.6, 39.38);
        path.lineTo(68.93, 54.26);
        path.lineTo(76.22, 40.65);
        path.cubicTo(77.23, 38.73, 77.74, 37.11, 77.74, 35.79);
        path.cubicTo(77.74, 32.69, 75.48, 31.04, 70.96, 30.83);
        path.cubicTo(70.55, 30.83, 70.35, 30.36, 70.35, 29.42);
        path.cubicTo(70.35, 29.08, 70.45, 28.76, 70.65, 28.46);
        path.cubicTo(70.86, 28.15, 71.06, 28, 71.26, 28);
        path.cubicTo(72.88, 28, 74.87, 28.1, 77.23, 28.3);
        path.cubicTo(79.49, 28.51, 81.35, 28.61, 82.8, 28.61);
        path.cubicTo(83.84, 28.61, 85.38, 28.52, 87.4, 28.35);
        path.cubicTo(89.96, 28.12, 92.11, 28, 93.83, 28);
        path.cubicTo(94.23, 28, 94.43, 28.4, 94.43, 29.21);
        path.cubicTo(94.43, 30.29, 94.06, 30.83, 93.32, 30.83);
        path.cubicTo(90.69, 31.1, 88.57, 31.83, 86.97, 33.01);
        path.cubicTo(85.37, 34.19, 83.37, 36.87, 80.98, 41.05);
        path.lineTo(71.26, 59.02);
        path.lineTo(84.42, 85.83);
        path.lineTo(103.85, 40.65);
        path.cubicTo(104.52, 39, 104.86, 37.48, 104.86, 36.1);
        path.cubicTo(104.86, 32.79, 102.6, 31.04, 98.08, 30.83);
        path.cubicTo(97.67, 30.83, 97.47, 30.36, 97.47, 29.42);
        path.cubicTo(97.47, 28.47, 97.77, 28, 98.38, 28);
        path.cubicTo(100.03, 28, 101.99, 28.1, 104.25, 28.3);
        path.cubicTo(106.34, 28.51, 108.1, 28.61, 109.51, 28.61);
        path.cubicTo(111, 28.61, 112.72, 28.51, 114.67, 28.3);
        path.cubicTo(116.7, 28.1, 118.52, 28, 120.14, 28);
        path.cubicTo(120.61, 28, 120.85, 28.4, 120.85, 29.21);
        path.closeSubpath();
    } else if (icon == ControlIcon::ExpandPanel || icon == ControlIcon::CollapsePanel) {
        result.canvas = 24;
        result.stroke = 1.5;
        const bool expand = icon == ControlIcon::ExpandPanel;
        if (expand) {
            line(4, 20, 20, 4);
        } else {
            line(20, 4, 14, 10);
            line(4, 20, 10, 14);
        }
        const int tip = expand ? 20 : 14;
        const int tail = expand ? 14 : 20;
        path.moveTo(tail, 24 - tip);
        path.lineTo(tip, 24 - tip);
        path.lineTo(tip, 24 - tail);
        path.moveTo(24 - tail, tip);
        path.lineTo(24 - tip, tip);
        path.lineTo(24 - tip, tail);
    } else if (icon == ControlIcon::ArrowDownRight) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("arrow-down-right"), path);
    } else if (icon >= ControlIcon::SpreadHorizontal && icon <= ControlIcon::Hidden) {
        const char *names[] = { "arrows-horizontal", "paragraph", "arrows-vertical", "magic-wand",
                                "eye-slash" };
        result.canvas = 256;
        result.filled = true;
        static_assert(sizeof(names) / sizeof(*names)
                      == size_t(int(ControlIcon::Hidden) - int(ControlIcon::SpreadHorizontal) + 1));
        phosphorGeometry(QString::fromLatin1(names[int(icon) - int(ControlIcon::SpreadHorizontal)]),
                         path);
    } else if (icon == ControlIcon::OneColumn || icon == ControlIcon::TwoColumns
               || icon == ControlIcon::Sort) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(icon == ControlIcon::Sort ? QStringLiteral("sort-ascending")
                                 : icon == ControlIcon::OneColumn
                                 ? QStringLiteral("text-align-justify")
                                 : QStringLiteral("text-columns"),
                         path);
    } else if (icon == ControlIcon::FolderPlus || icon == ControlIcon::Folders) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(icon == ControlIcon::FolderPlus ? QStringLiteral("folder-plus")
                                                         : QStringLiteral("folders"),
                         path);
    } else if (icon == ControlIcon::Hourglass) {
        line(12, 8, 52, 8);
        line(12, 56, 52, 56);
        path.moveTo(16, 8);
        path.cubicTo(16, 24, 25, 27, 32, 32);
        path.cubicTo(39, 37, 48, 40, 48, 56);
        path.moveTo(48, 8);
        path.cubicTo(48, 24, 39, 27, 32, 32);
        path.cubicTo(25, 37, 16, 40, 16, 56);
        line(24, 18, 40, 18);
        line(25, 50, 39, 50);
    } else if (icon == ControlIcon::BookStart || icon == ControlIcon::BookEnd) {
        result.filled = true;
        path.setFillRule(Qt::WindingFill);
        path.addRect(10, 7, 4, 50);
        if (icon == ControlIcon::BookStart) {
            path.moveTo(13, 7);
            path.lineTo(56, 20);
            path.lineTo(13, 34);
            path.closeSubpath();
        } else {
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 4; ++column)
                    if ((row + column) % 2 == 0)
                        path.addRect(14 + column * 10, 8 + row * 9, 10, 9);
            path.addRect(14, 7, 40, 2);
            path.addRect(52, 7, 2, 28);
            path.addRect(14, 33, 40, 2);
        }
    } else if (icon == ControlIcon::SelectionStart || icon == ControlIcon::SelectionEnd) {
        const bool start = icon == ControlIcon::SelectionStart;
        const int caret = start ? 12 : 52;
        line(caret, 12, caret, 52);
        line(caret - 6, 12, caret + 6, 12);
        line(caret - 6, 52, caret + 6, 52);
        const int left = start ? 26 : 8, right = start ? 56 : 38;
        line(left, 20, right, 20);
        line(left, 32, right, 32);
        line(left, 44, right - 8, 44);
    } else if (icon == ControlIcon::Annotate || icon == ControlIcon::Trash
               || (icon >= ControlIcon::SaveHighlight && icon <= ControlIcon::RemoveHighlight)) {
        const char *name = "highlighter";
        switch (icon) {
        case ControlIcon::SaveHighlight:
            name = "floppy-disk";
            break;
        case ControlIcon::ClearSelection:
            name = "eraser";
            break;
        case ControlIcon::ExtendSelection:
            name = "selection";
            break;
        case ControlIcon::EditHighlight:
            name = "pencil-simple";
            break;
        case ControlIcon::RemoveHighlight:
        case ControlIcon::Trash:
            name = "trash";
            break;
        default:
            break;
        }
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QString::fromLatin1(name), path);
    } else if (icon == ControlIcon::PreviousChapter || icon == ControlIcon::NextChapter) {
        result.canvas = 256;
        result.filled = true;
        QPainterPath caret;
        phosphorGeometry(icon == ControlIcon::PreviousChapter ? QStringLiteral("caret-left")
                                                              : QStringLiteral("caret-right"),
                         caret);
        path = QTransform::fromTranslate(-36, 0).map(caret);
        path.addPath(QTransform::fromTranslate(36, 0).map(caret));
    } else if (icon == ControlIcon::Swipe) {
        result.canvas = 24;
        result.stroke = 1.5;
        line(4, 2, 4, 12);
        path.moveTo(2, 4);
        path.lineTo(4, 2);
        path.lineTo(6, 4);
        path.moveTo(2, 10);
        path.lineTo(4, 12);
        path.lineTo(6, 10);
        path.moveTo(10, 21);
        path.lineTo(7, 16);
        path.cubicTo(6, 14, 8, 13, 10, 15);
        path.lineTo(10, 7);
        path.cubicTo(10, 5, 13, 5, 13, 7);
        path.lineTo(13, 12);
        path.lineTo(18, 13);
        path.cubicTo(21, 13, 22, 15, 21, 18);
        path.lineTo(20, 21);
        path.closeSubpath();
    } else if (icon == ControlIcon::Grid) {
        result.canvas = 256;
        result.filled = true;
        phosphorGeometry(QStringLiteral("squares-four"), path);
    } else if (icon >= ControlIcon::Rows && icon <= ControlIcon::Check) {
        // Kobalt's own drawings, on Phosphor's 24-unit grid with its stroke.
        result.canvas = 24;
        result.stroke = 1.5;
        if (icon == ControlIcon::Rows) {
            path.addRect(QRectF(3, 4, 4, 6));
            path.addRect(QRectF(3, 14, 4, 6));
            line(10, 5.5, 21, 5.5);
            line(10, 8.5, 17, 8.5);
            line(10, 15.5, 21, 15.5);
            line(10, 18.5, 17, 18.5);
        } else if (icon == ControlIcon::Home) {
            path.moveTo(3, 11);
            path.lineTo(12, 3.5);
            path.lineTo(21, 11);
            path.moveTo(5.5, 9.5);
            path.lineTo(5.5, 20.5);
            path.lineTo(18.5, 20.5);
            path.lineTo(18.5, 9.5);
            path.moveTo(10, 20.5);
            path.lineTo(10, 14.5);
            path.lineTo(14, 14.5);
            path.lineTo(14, 20.5);
        } else {
            path.moveTo(4, 12.5);
            path.lineTo(9.5, 18);
            path.lineTo(20, 6.5);
        }
    } else if (icon == ControlIcon::RotationBoth) {
        path.addRoundedRect(QRectF(6, 10, 20, 36), 2, 2);
        path.addRoundedRect(QRectF(32, 24, 28, 22), 2, 2);
    } else if (icon >= ControlIcon::Portrait && icon <= ControlIcon::InvertedLandscape) {
        result.canvas = 24;
        result.filled = true;
        path.addRoundedRect(sideButtons ? QRectF(2, 2, 20, 20) : QRectF(4, 2, 16, 20), 1.5, 1.5);
        QPainterPath holes;
        holes.addRect(sideButtons ? QRectF(3.5, 3.5, 14, 17) : QRectF(5.5, 3.5, 13, 15));
        if (sideButtons) {
            holes.addRoundedRect(QRectF(19, 7, 1.5, 3), .75, .75);
            holes.addRoundedRect(QRectF(19, 14, 1.5, 3), .75, .75);
        }
        path = path.subtracted(holes);
        QTransform transform;
        transform.translate(12, 12);
        // Qt rotates the screen axes; the physical bezel moves the other way.
        transform.rotate(-90 * (int(icon) - int(ControlIcon::Portrait)));
        transform.translate(-12, -12);
        path = transform.map(path);
    } else {
        static const char *const names[] = { "magnifying-glass",
                                             "sun",
                                             "gear-fine",
                                             "layout",
                                             "x",
                                             "list",
                                             "compass",
                                             "chart-bar",
                                             "caret-left",
                                             "caret-right",
                                             "caret-up",
                                             "caret-down",
                                             "minus",
                                             "plus",
                                             "text-align-left",
                                             "text-align-justify",
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             nullptr,
                                             "arrow-left",
                                             "text-aa",
                                             nullptr,
                                             "bug",
                                             "book-bookmark",
                                             "lock",
                                             "file-x",
                                             "link",
                                             "book-open",
                                             "arrow-u-up-left",
                                             "download-simple",
                                             "bluetooth",
                                             "eye",
                                             "wrench",
                                             "paint-brush-broad",
                                             "desktop",
                                             "translate",
                                             "info",
                                             "toolbox" };
        static_assert(sizeof(names) / sizeof(*names) == size_t(ControlIcon::System) + 1);
        const int index = int(icon);
        if (index >= 0 && index <= int(ControlIcon::System) && names[index]) {
            result.canvas = 256;
            result.filled = true;
            phosphorGeometry(QString::fromLatin1(names[index]), path);
        }
    }
    return result;
}

QPainterPath boldSquare()
{
    constexpr qreal line = 16, radius = 40;
    const QRectF square(32, 32, 192, 192);
    QPainterPath frame;
    frame.addRoundedRect(square, radius, radius);
    QPainterPath inside;
    inside.addRoundedRect(square.adjusted(line, line, -line, -line), radius - line, radius - line);
    // The Bold reading icon's B, without the o to its right: the subpaths
    // that end before the o starts.
    const auto bold = geometry(ControlIcon::Bold, false).path;
    QPainterPath letter;
    letter.setFillRule(Qt::WindingFill);
    QPainterPath part;
    const auto keep = [&] {
        if (!part.isEmpty() && part.boundingRect().right() < 135) {
            part.closeSubpath();
            letter.addPath(part);
        }
        part = QPainterPath();
    };
    for (int i = 0; i < bold.elementCount(); ++i) {
        const auto element = bold.elementAt(i);
        if (element.isMoveTo()) {
            keep();
            part.moveTo(element.x, element.y);
        } else if (element.isLineTo()) {
            part.lineTo(element.x, element.y);
        } else if (element.isCurveTo()) {
            const auto second = bold.elementAt(i + 1), end = bold.elementAt(i + 2);
            part.cubicTo(element.x, element.y, second.x, second.y, end.x, end.y);
            i += 2;
        }
    }
    keep();
    const auto bounds = letter.boundingRect();
    const qreal scale = 108 / bounds.height();
    QTransform fit;
    fit.translate(square.center().x(), square.center().y());
    fit.scale(scale, scale);
    fit.translate(-bounds.center().x(), -bounds.center().y());
    return frame.subtracted(inside).united(fit.map(letter));
}

void paintGeometry(QPainter &painter, const Geometry &shape, ControlIcon glyph, const QRectF &rect,
                   QColor color, IconRendition rendition)
{
    if (rect.isEmpty() || shape.path.isEmpty())
        return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal side = qMin(rect.width(), rect.height());
    const QRectF square(rect.center().x() - side / 2, rect.center().y() - side / 2, side, side);
    painter.translate(square.topLeft());
    if (rendition == IconRendition::Action) {
        const QRectF bounds = shape.inkBounds();
        const qreal fraction =
                qreal(glyph == ControlIcon::Close ? int(metrics::control::closeInkSize)
                                                  : int(metrics::control::actionInkSize))
                / int(metrics::control::iconCanvas);
        // Phosphor regular assets share a 256-unit canvas and 16-unit strokes.
        // Fitting each silhouette separately changes that stroke weight. Use
        // the same scale, anchored to the Settings icon's 224-unit extent.
        const qreal extent = shape.canvas == 256 && glyph != ControlIcon::Close
                ? 224.0
                : qMax(bounds.width(), bounds.height());
        const qreal factor = side * fraction / extent;
        painter.translate(side / 2, side / 2);
        painter.scale(factor, factor);
        painter.translate(-bounds.center());
    } else if (shape.canvas == 256
               && (glyph < ControlIcon::WifiNone || glyph > ControlIcon::WifiMedium)) {
        // Phosphor artwork can sit off-center in its canvas: the moon is high
        // and to the right, the open book low. Keep the asset's size and
        // center its visible ink, so icons line up with their text. Partial
        // Wi-Fi bars keep the full signal's baseline.
        painter.translate(side / 2, side / 2);
        painter.scale(side / shape.canvas, side / shape.canvas);
        painter.translate(-shape.inkBounds().center());
    } else
        painter.scale(side / shape.canvas, side / shape.canvas);
    painter.setPen(shape.filled ? QPen(Qt::NoPen)
                                : QPen(color, shape.stroke, Qt::SolidLine, shape.cap, shape.join));
    painter.setBrush(shape.filled ? QBrush(color) : QBrush(Qt::NoBrush));
    painter.drawPath(shape.path);
    painter.restore();
}

class VectorIconEngine final : public QIconEngine
{
public:
    VectorIconEngine(ControlIcon glyph, QColor color, bool sideButtons,
                     IconRendition rendition = IconRendition::OriginalAsset,
                     QColor active = QColor())
        : glyph(glyph),
          color(color),
          active(active.isValid() ? active : color),
          rendition(rendition),
          shape(geometry(glyph, rendition == IconRendition::Action ? false : sideButtons))
    {
        QDataStream stream(&identity, QIODevice::WriteOnly);
        stream << qint32(glyph) << color << this->active << qint32(rendition)
               << (rendition == IconRendition::Action ? false : sideButtons);
    }

    QIconEngine *clone() const override { return new VectorIconEngine(*this); }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override
    {
        const int side = qMin(size.width(), size.height());
        return QSize(side, side);
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const QColor ink = state == QIcon::On ? active : color;
        const QTransform transform = painter->deviceTransform();
        const QRectF pixels = transform.mapRect(QRectF(rect));
        const auto whole = [](qreal value) { return qAbs(value - qRound(value)) < .000001; };
        // Reuse only a one-to-one pixel mapping. Fractional placement and
        // transformed composition keep the original vector painting contract.
        // Colored ink also stays direct: premultiplied bitmap composition can
        // round its antialiased edges differently by one channel value.
        if (!rect.isEmpty() && transform.type() <= QTransform::TxScale && transform.m11() > 0
            && qFuzzyCompare(transform.m11(), transform.m22())
            && qFuzzyCompare(painter->opacity(), qreal(1))
            && (ink == QColor(Qt::black) || ink == QColor(Qt::white))
            && painter->compositionMode() == QPainter::CompositionMode_SourceOver
            && whole(pixels.x()) && whole(pixels.y()) && whole(pixels.width())
            && whole(pixels.height())) {
            const auto image =
                    pixmap(QSize(qRound(pixels.width()), qRound(pixels.height())), mode, state);
            painter->drawPixmap(QRectF(rect), image, QRectF(QPointF(), image.size()));
            return;
        }
        render(painter, rect, mode, state);
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        if (size.isEmpty())
            return {};
        // Shared across short-lived icons too. The budget charges at least one
        // KiB per entry, bounding both bitmap storage and the number of entries.
        static QCache<QByteArray, QPixmap> cache(512);
        QByteArray key = identity;
        QDataStream stream(&key, QIODevice::Append);
        stream << qint32(density()) << size << qint32(mode) << qint32(state);
        if (const auto *cached = cache.object(key))
            return *cached;
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        render(&painter, QRect(QPoint(), size), mode, state);
        painter.end();
        const qint64 bytes = qint64(size.width()) * size.height() * 4;
        if (bytes <= 512 * 1024)
            cache.insert(key, new QPixmap(result), int((bytes + 1023) / 1024));
        return result;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state,
                         qreal scale) override
    {
        QSize pixels = size;
#  if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        // Qt 6.8 changed this argument from physical to logical pixels.
        pixels *= scale;
#  endif
        QPixmap result = pixmap(pixels, mode, state);
        result.setDevicePixelRatio(scale);
        return result;
    }
#elif QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
    void virtual_hook(int id, void *data) override
    {
        if (id == QIconEngine::ScaledPixmapHook) {
            auto *argument = static_cast<QIconEngine::ScaledPixmapArgument *>(data);
            argument->pixmap = pixmap(argument->size, argument->mode, argument->state);
            argument->pixmap.setDevicePixelRatio(argument->scale);
            return;
        }
        QIconEngine::virtual_hook(id, data);
    }
#endif

private:
    void render(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state)
    {
        painter->save();
        // Kobalt paints a disabled icon solid with paintTintedIcon(); the
        // engine has no theme. This fade is for Qt's own disabled painting.
        if (mode == QIcon::Disabled)
            painter->setOpacity(painter->opacity() * .4);
        paintGeometry(*painter, shape, glyph, rect, state == QIcon::On ? active : color, rendition);
        painter->restore();
    }

    QByteArray identity;
    ControlIcon glyph;
    QColor color, active;
    IconRendition rendition;
    Geometry shape;
};
} // namespace

namespace {
struct TintedIconKey
{
    qint64 icon;
    int width;
    int height;
    QRgb color;
    int density;
    quint8 state;

    bool operator==(const TintedIconKey &other) const
    {
        return icon == other.icon && width == other.width && height == other.height
                && color == other.color && density == other.density && state == other.state;
    }
};

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
size_t qHash(const TintedIconKey &key, size_t seed = 0) noexcept
#else
uint qHash(const TintedIconKey &key, uint seed = 0) noexcept
#endif
{
    seed = ::qHash(key.icon, seed);
    seed = ::qHash(key.width, seed) ^ (seed << 1);
    seed = ::qHash(key.height, seed) ^ (seed << 1);
    seed = ::qHash(key.color, seed) ^ (seed << 1);
    seed = ::qHash(key.density, seed) ^ (seed << 1);
    return ::qHash(key.state, seed) ^ (seed << 1);
}

QImage tintedImage(const QIcon &icon, const QSize &pixels, const QColor &color, QIcon::State state)
{
    // Tinted icons are painted on every button and list row repaint; cache them
    // by icon identity, pixel size, color, density and state so vector paths are
    // not rasterized again on unchanged controls.
    static QCache<TintedIconKey, QImage> cache(1024 * 1024);
    const TintedIconKey key{ icon.cacheKey(), pixels.width(), pixels.height(),
                             color.rgba(),    density(),      quint8(state) };
    if (const auto *cached = cache.object(key))
        return *cached;

    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter tint(&image);
    icon.paint(&tint, image.rect(), Qt::AlignCenter, QIcon::Normal, state);
    tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
    tint.fillRect(image.rect(), color);
    tint.end();
    const qint64 bytes = qint64(image.bytesPerLine()) * image.height();
    if (bytes > 0 && bytes <= cache.maxCost())
        cache.insert(key, new QImage(image), int(bytes));
    return image;
}
} // namespace

void paintTintedIcon(QPainter &painter, const QIcon &icon, const QRect &rect, const QColor &color,
                     QIcon::State state)
{
    if (icon.isNull() || rect.isEmpty())
        return;
    // Render at the device's scale, so a scaled preview stays sharp.
    const auto transform = painter.deviceTransform();
    const qreal scale =
            transform.type() <= QTransform::TxScale ? qMax<qreal>(1, transform.m11()) : 1;
    const QSize pixels(qRound(rect.width() * scale), qRound(rect.height() * scale));
    const auto image = tintedImage(icon, pixels, color, state);
    if (pixels == rect.size() && transform.type() <= QTransform::TxTranslate) {
        painter.drawImage(rect.topLeft(), image);
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRectF(rect), image);
    painter.restore();
}

QIcon tintedIcon(const QIcon &icon, const QSize &size, const QColor &color)
{
    QIcon result;
    if (icon.isNull() || size.isEmpty())
        return result;
    for (const auto state : { QIcon::Off, QIcon::On }) {
        const auto pixmap = QPixmap::fromImage(tintedImage(icon, size, color, state));
        for (const auto mode : { QIcon::Normal, QIcon::Disabled, QIcon::Active, QIcon::Selected })
            result.addPixmap(pixmap, mode, state);
    }
    return result;
}

void paintOpeningIcon(QPainter &painter, ControlIcon icon, const QRectF &bounds, QColor color)
{
    paintGeometry(painter, geometry(icon, false), icon, bounds, color,
                  IconRendition::OriginalAsset);
}

void paintWifiStatusIcon(QPainter &painter, ControlIcon icon, const QRectF &bounds, QColor color)
{
    const auto reference = geometry(ControlIcon::Bluetooth, false);
    const auto shape = geometry(icon, false);
    const auto full =
            geometry(icon == ControlIcon::WifiDisconnected ? icon : ControlIcon::WifiHigh, false)
                    .inkBounds();
    const qreal side = qMin(bounds.width(), bounds.height());
    const qreal scale =
            0.9 * side * reference.inkBounds().height() / reference.canvas / full.height();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(bounds.center());
    painter.scale(scale, scale);
    painter.translate(-full.center());
    painter.fillPath(shape.path, color);
    painter.restore();
}

QIcon controlIcon(ControlIcon icon, QColor color, bool sideButtons)
{
    if (int(icon) < 0
        || (int(icon) > int(ControlIcon::System) && icon != ControlIcon::BookmarkAdd
            && icon != ControlIcon::BookmarkRemove && icon != ControlIcon::ExportAction
            && icon != ControlIcon::FitImage && icon != ControlIcon::Door
            && icon != ControlIcon::PreviousChapter && icon != ControlIcon::NextChapter
            && icon != ControlIcon::BookStart && icon != ControlIcon::BookEnd
            && icon != ControlIcon::Hourglass && icon != ControlIcon::Ruler
            && icon != ControlIcon::Sync && icon != ControlIcon::Sort
            && icon != ControlIcon::ArrowDownRight && icon != ControlIcon::EditHighlight
            && icon != ControlIcon::Bold && icon != ControlIcon::WordsAdd
            && icon != ControlIcon::WordsSaved && icon != ControlIcon::DeviceRotate
            && (icon < ControlIcon::FirstFeature || int(icon) >= int(FeatureIcon::End))
            && icon != ControlIcon::ZoomIn && icon != ControlIcon::ZoomOut
            && icon != ControlIcon::LockOpen && icon != ControlIcon::Camera
            && icon != ControlIcon::Power && icon != ControlIcon::Battery
            && icon != ControlIcon::ExpandPanel && icon != ControlIcon::CollapsePanel
            && icon != ControlIcon::WikipediaSearch && icon != ControlIcon::BoldSquare
            && icon != ControlIcon::SearchOptions
            && (icon < ControlIcon::Lotus || icon > ControlIcon::Gauge)
            && (icon < ControlIcon::SearchChapter || icon > ControlIcon::SearchAfter)
            && (icon < ControlIcon::ClockCountdown || icon > ControlIcon::TextTSlash)
            && (icon < ControlIcon::Rows || icon > ControlIcon::Export)
            && (icon < ControlIcon::KeyboardShift || icon > ControlIcon::KeyboardReturn)
            && (icon < ControlIcon::SpreadHorizontal || icon > ControlIcon::Diamond)))
        return {};
    return QIcon(new VectorIconEngine(icon, color, sideButtons));
}

QIcon configuredButtonIcon(const ButtonIcon &configuration, QColor ink, QColor paper)
{
    return QIcon(new VectorIconEngine(configuration.glyph, ink, configuration.rotationSideButtons,
                                      configuration.rendition, paper));
}

void buttonIcon(QPushButton *button, ControlIcon icon)
{
    auto *control = dynamic_cast<Button *>(button);
    Q_ASSERT(control);
    if (control)
        control->setIconConfiguration({ icon });
}

void refreshButtonIcon(QPushButton *button)
{
    if (auto *control = dynamic_cast<Button *>(button))
        control->refreshIcon();
}

void iconAction(QPushButton *button, ControlIcon icon, const QString &label)
{
    auto *control = dynamic_cast<Button *>(button);
    Q_ASSERT(control);
    if (!control)
        return;
    control->setPaintMode(ButtonPaintMode::OutlinedAction);
    control->setText({});
    control->setAccessibleName(label);
    control->setIconConfiguration({ icon, IconRendition::Action });
    control->setIconSize(QSize(metrics::control::iconSize, metrics::control::iconSize));
}

int iconInkOffset(ControlIcon icon, int size)
{
    // Icons are drawn in square boxes, but some glyphs, such as the trash
    // can, sit low or high in theirs. Measure the ink once per icon and size.
    static QHash<qint64, int> offsets;
    const qint64 key = (qint64(int(icon)) << 32) | quint32(size);
    const auto found = offsets.constFind(key);
    if (found != offsets.constEnd())
        return *found;
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        controlIcon(icon, Qt::black).paint(&painter, QRect(0, 0, size, size));
    }
    int top = -1, bottom = -1;
    for (int y = 0; y < size; ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < size; ++x)
            if (qAlpha(line[x]) > 64) {
                if (top < 0)
                    top = y;
                bottom = y;
                break;
            }
    }
    const int offset = top < 0 ? 0 : (size - (bottom - top + 1)) / 2 - top;
    offsets.insert(key, offset);
    return offset;
}

} // namespace kobalt::ui
