#include "icons.h"
#include "indicators/battery_indicator.h"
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

// The SVG compiler checks each command's arity and emits only numeric data.
Geometry decodeIcon(qreal canvas, qreal stroke, Qt::FillRule rule, const double *data, size_t count)
{
    Geometry result;
    result.canvas = canvas;
    result.filled = stroke == 0;
    result.stroke = stroke;
    auto &path = result.path;
    path.setFillRule(rule);
    for (size_t i = 0; i < count;) {
        const auto command = char(data[i++]);
        const auto *v = data + i;
        switch (command) {
        case 'M':
            path.moveTo(v[0], v[1]);
            i += 2;
            break;
        case 'L':
            path.lineTo(v[0], v[1]);
            i += 2;
            break;
        case 'Q':
            path.quadTo(v[0], v[1], v[2], v[3]);
            i += 4;
            break;
        case 'C':
            path.cubicTo(v[0], v[1], v[2], v[3], v[4], v[5]);
            i += 6;
            break;
        case 'Z':
            path.closeSubpath();
            break;
        }
    }
    return result;
}

#include <kobalt_icons.inc>

Geometry geometry(ControlIcon icon, bool sideButtons)
{
    if (icon >= ControlIcon::Portrait && icon <= ControlIcon::InvertedLandscape) {
        auto result =
                sideButtons ? artwork::indicators_device_buttons() : artwork::indicators_device();
        QTransform transform;
        transform.translate(12, 12);
        // Qt rotates the screen axes; the physical bezel moves the other way.
        transform.rotate(-90 * (int(icon) - int(ControlIcon::Portrait)));
        transform.translate(-12, -12);
        result.path = transform.map(result.path);
        return result;
    }
    switch (int(icon)) {
    case int(ControlIcon::Search):
        return artwork::phosphor_magnifying_glass();
    case int(ControlIcon::Light):
        return artwork::phosphor_sun();
    case int(ControlIcon::Settings):
        return artwork::phosphor_gear_fine();
    case int(ControlIcon::Layout):
        return artwork::phosphor_layout();
    case int(ControlIcon::Close):
        return artwork::phosphor_x();
    case int(ControlIcon::Chapters):
        return artwork::phosphor_list();
    case int(ControlIcon::Compass):
        return artwork::phosphor_compass();
    case int(ControlIcon::Graph):
        return artwork::phosphor_chart_bar();
    case int(ControlIcon::Previous):
        return artwork::phosphor_caret_left();
    case int(ControlIcon::Next):
        return artwork::phosphor_caret_right();
    case int(ControlIcon::Up):
        return artwork::phosphor_caret_up();
    case int(ControlIcon::Down):
        return artwork::phosphor_caret_down();
    case int(ControlIcon::Minus):
        return artwork::phosphor_minus();
    case int(ControlIcon::Plus):
        return artwork::phosphor_plus();
    case int(ControlIcon::AlignLeft):
        return artwork::phosphor_text_align_left();
    case int(ControlIcon::AlignJustify):
        return artwork::phosphor_text_align_justify();
    case int(ControlIcon::Back):
        return artwork::phosphor_arrow_left();
    case int(ControlIcon::Typography):
        return artwork::phosphor_text_aa();
    case int(ControlIcon::More):
        return artwork::kobalt_more();
    case int(ControlIcon::Debug):
        return artwork::phosphor_bug();
    case int(ControlIcon::Bookmark):
        return artwork::phosphor_book_bookmark();
    case int(ControlIcon::Lock):
        return artwork::phosphor_lock();
    case int(ControlIcon::FileWarning):
        return artwork::phosphor_file_x();
    case int(ControlIcon::Link):
        return artwork::phosphor_link();
    case int(ControlIcon::Dictionary):
        return artwork::phosphor_book_open();
    case int(ControlIcon::Undo):
        return artwork::phosphor_arrow_u_up_left();
    case int(ControlIcon::Download):
        return artwork::phosphor_download_simple();
    case int(ControlIcon::Bluetooth):
        return artwork::phosphor_bluetooth();
    case int(ControlIcon::Display):
        return artwork::phosphor_eye();
    case int(ControlIcon::Advanced):
        return artwork::phosphor_wrench();
    case int(ControlIcon::Styling):
        return artwork::phosphor_paint_brush_broad();
    case int(ControlIcon::Desktop):
        return artwork::phosphor_desktop();
    case int(ControlIcon::Dictionaries):
        return artwork::phosphor_translate();
    case int(ControlIcon::About):
        return artwork::phosphor_info();
    case int(ControlIcon::System):
        return artwork::phosphor_toolbox();
    case int(ControlIcon::RotationBoth):
        return artwork::kobalt_rotation_both();
    case int(ControlIcon::Swipe):
        return artwork::kobalt_swipe();
    case int(ControlIcon::PreviousChapter):
        return artwork::kobalt_previous_chapter();
    case int(ControlIcon::NextChapter):
        return artwork::kobalt_next_chapter();
    case int(ControlIcon::Annotate):
        return artwork::phosphor_highlighter();
    case int(ControlIcon::SelectionStart):
        return artwork::kobalt_selection_start();
    case int(ControlIcon::SelectionEnd):
        return artwork::kobalt_selection_end();
    case int(ControlIcon::SaveHighlight):
        return artwork::phosphor_floppy_disk();
    case int(ControlIcon::ClearSelection):
        return artwork::phosphor_eraser();
    case int(ControlIcon::ExtendSelection):
        return artwork::phosphor_selection();
    case int(ControlIcon::EditHighlight):
        return artwork::phosphor_pencil_simple();
    case int(ControlIcon::RemoveHighlight):
        return artwork::phosphor_trash();
    case int(ControlIcon::OneColumn):
        return artwork::phosphor_text_align_justify();
    case int(ControlIcon::TwoColumns):
        return artwork::phosphor_text_columns();
    case int(ControlIcon::Sort):
        return artwork::phosphor_sort_ascending();
    case int(ControlIcon::ArrowDownRight):
        return artwork::phosphor_arrow_down_right();
    case int(ControlIcon::Rows):
        return artwork::kobalt_rows();
    case int(ControlIcon::Grid):
        return artwork::phosphor_squares_four();
    case int(ControlIcon::Home):
        return artwork::kobalt_home();
    case int(ControlIcon::Check):
        return artwork::kobalt_check();
    case int(ControlIcon::Trash):
        return artwork::phosphor_trash();
    case int(ControlIcon::FolderPlus):
        return artwork::phosphor_folder_plus();
    case int(ControlIcon::Folders):
        return artwork::phosphor_folders();
    case int(ControlIcon::Export):
        return artwork::phosphor_file_zip();
    case int(ControlIcon::Sync):
        return artwork::kobalt_sync();
    case int(ControlIcon::WifiNone):
        return artwork::phosphor_wifi_none();
    case int(ControlIcon::WifiLow):
        return artwork::phosphor_wifi_low();
    case int(ControlIcon::WifiMedium):
        return artwork::phosphor_wifi_medium();
    case int(ControlIcon::WifiHigh):
        return artwork::phosphor_wifi_high();
    case int(ControlIcon::WifiDisconnected):
        return artwork::phosphor_wifi_slash();
    case int(ControlIcon::KeyboardShift):
        return artwork::kobalt_keyboard_shift();
    case int(ControlIcon::KeyboardCapsLock):
        return artwork::kobalt_keyboard_caps_lock();
    case int(ControlIcon::KeyboardBackspace):
        return artwork::kobalt_keyboard_backspace();
    case int(ControlIcon::KeyboardReturn):
        return artwork::kobalt_keyboard_return();
    case int(ControlIcon::SpreadHorizontal):
        return artwork::phosphor_arrows_horizontal();
    case int(ControlIcon::Paragraph):
        return artwork::phosphor_paragraph();
    case int(ControlIcon::SpreadVertical):
        return artwork::phosphor_arrows_vertical();
    case int(ControlIcon::MagicWand):
        return artwork::phosphor_magic_wand();
    case int(ControlIcon::Hidden):
        return artwork::phosphor_eye_slash();
    case int(ControlIcon::WidowsOrphans):
        return artwork::kobalt_widows_orphans();
    case int(ControlIcon::HangingPunctuation):
        return artwork::kobalt_hanging_punctuation();
    case int(ControlIcon::RuledLines):
        return artwork::kobalt_ruled_lines();
    case int(ControlIcon::Star):
        return artwork::kobalt_star();
    case int(ControlIcon::Map):
        return artwork::kobalt_map();
    case int(ControlIcon::Pin):
        return artwork::kobalt_pin();
    case int(ControlIcon::PinOff):
        return artwork::kobalt_pin_off();
    case int(ControlIcon::Flag):
        return artwork::phosphor_flag();
    case int(ControlIcon::Heart):
        return artwork::phosphor_heart();
    case int(ControlIcon::Note):
        return artwork::phosphor_note();
    case int(ControlIcon::Lightbulb):
        return artwork::phosphor_lightbulb();
    case int(ControlIcon::Globe):
        return artwork::phosphor_globe();
    case int(ControlIcon::Mountains):
        return artwork::phosphor_mountains();
    case int(ControlIcon::Tree):
        return artwork::phosphor_tree();
    case int(ControlIcon::Moon):
        return artwork::phosphor_moon();
    case int(ControlIcon::Clock):
        return artwork::phosphor_clock();
    case int(ControlIcon::Calendar):
        return artwork::phosphor_calendar();
    case int(ControlIcon::Person):
        return artwork::phosphor_user();
    case int(ControlIcon::People):
        return artwork::phosphor_users();
    case int(ControlIcon::Crown):
        return artwork::phosphor_crown();
    case int(ControlIcon::Key):
        return artwork::phosphor_key();
    case int(ControlIcon::Sword):
        return artwork::phosphor_sword();
    case int(ControlIcon::Quotes):
        return artwork::phosphor_quotes();
    case int(ControlIcon::Question):
        return artwork::phosphor_question();
    case int(ControlIcon::CheckCircle):
        return artwork::phosphor_check_circle();
    case int(ControlIcon::Warning):
        return artwork::phosphor_warning();
    case int(ControlIcon::Chat):
        return artwork::phosphor_chat_circle();
    case int(ControlIcon::Scroll):
        return artwork::phosphor_scroll();
    case int(ControlIcon::Image):
        return artwork::phosphor_image();
    case int(ControlIcon::Books):
        return artwork::phosphor_books();
    case int(ControlIcon::Castle):
        return artwork::phosphor_castle_turret();
    case int(ControlIcon::Anchor):
        return artwork::phosphor_anchor();
    case int(ControlIcon::Paw):
        return artwork::phosphor_paw_print();
    case int(ControlIcon::Flower):
        return artwork::phosphor_flower();
    case int(ControlIcon::Coffee):
        return artwork::phosphor_coffee();
    case int(ControlIcon::Music):
        return artwork::phosphor_music_note();
    case int(ControlIcon::Rocket):
        return artwork::phosphor_rocket();
    case int(ControlIcon::Planet):
        return artwork::phosphor_planet();
    case int(ControlIcon::Lightning):
        return artwork::phosphor_lightning();
    case int(ControlIcon::Flame):
        return artwork::phosphor_flame();
    case int(ControlIcon::Skull):
        return artwork::phosphor_skull();
    case int(ControlIcon::Diamond):
        return artwork::phosphor_diamond();
    case int(ControlIcon::BookmarkAdd):
        return artwork::kobalt_bookmark_add();
    case int(ControlIcon::BookmarkRemove):
        return artwork::kobalt_bookmark_remove();
    case int(ControlIcon::ExportAction):
        return artwork::phosphor_export();
    case int(ControlIcon::FitImage):
        return artwork::kobalt_fit_image();
    case int(ControlIcon::Door):
        return artwork::phosphor_door_open();
    case int(ControlIcon::Redirect):
        return artwork::kobalt_redirect();
    case int(ControlIcon::Bold):
        return artwork::bold_reading();
    case int(ControlIcon::SearchChapter):
        return artwork::phosphor_book_open_text();
    case int(ControlIcon::SearchBefore):
        return artwork::phosphor_arrow_line_left();
    case int(ControlIcon::SearchAfter):
        return artwork::phosphor_arrow_line_right();
    case int(ControlIcon::WordsAdd):
        return artwork::kobalt_words_add();
    case int(ControlIcon::WordsSaved): {
        static const auto shape = artwork::kobalt_words_saved();
        return shape;
    }
    case int(ControlIcon::DeviceRotate):
        return artwork::phosphor_device_rotate();
    case int(ControlIcon::ZoomIn):
        return artwork::kobalt_zoom_in();
    case int(ControlIcon::ZoomOut):
        return artwork::kobalt_zoom_out();
    case int(ControlIcon::LockOpen):
        return artwork::kobalt_lock_open();
    case int(ControlIcon::Lotus):
        return artwork::phosphor_flower_lotus();
    case int(ControlIcon::TextB):
        return artwork::phosphor_text_b();
    case int(ControlIcon::Refresh):
        return artwork::phosphor_arrow_clockwise();
    case int(ControlIcon::HardwareButtons):
        return artwork::kobalt_hardware_buttons();
    case int(ControlIcon::HandTap):
        return artwork::phosphor_hand_tap();
    case int(ControlIcon::ChapterTree):
        return artwork::phosphor_tree_view();
    case int(ControlIcon::Gauge):
        return artwork::phosphor_gauge();
    case int(ControlIcon::ClockCountdown):
        return artwork::phosphor_clock_countdown();
    case int(ControlIcon::Cpu):
        return artwork::phosphor_cpu();
    case int(ControlIcon::EyeClosed):
        return artwork::phosphor_eye_closed();
    case int(ControlIcon::MoonStars):
        return artwork::phosphor_moon_stars();
    case int(ControlIcon::Palette):
        return artwork::phosphor_palette();
    case int(ControlIcon::Percent):
        return artwork::phosphor_percent();
    case int(ControlIcon::TextT):
        return artwork::phosphor_text_t();
    case int(ControlIcon::TextTSlash):
        return artwork::phosphor_text_t_slash();
    case int(ControlIcon::BookStart):
        return artwork::kobalt_book_start();
    case int(ControlIcon::BookEnd):
        return artwork::kobalt_book_end();
    case int(ControlIcon::Hourglass):
        return artwork::kobalt_hourglass();
    case int(ControlIcon::Ruler):
        return artwork::phosphor_ruler();
    case int(ControlIcon::BluetoothOff):
        return artwork::phosphor_bluetooth_slash();
    case int(ControlIcon::BoldSquare): {
        static const auto shape = artwork::kobalt_bold_square();
        return shape;
    }
    case int(ControlIcon::Camera):
        return artwork::phosphor_camera();
    case int(ControlIcon::Power):
        return artwork::phosphor_power();
    case int(ControlIcon::ExpandPanel):
        return artwork::kobalt_expand_panel();
    case int(ControlIcon::CollapsePanel):
        return artwork::kobalt_collapse_panel();
    case int(ControlIcon::WikipediaSearch):
        return artwork::kobalt_wikipedia_search();
    case int(ControlIcon::SearchOptions):
        return artwork::kobalt_search_options();
    case int(ControlIcon::Battery):
        return artwork::kobalt_battery();
    case int(FeatureIcon::MyWords):
        return artwork::kobalt_my_words();
    default:
        return {};
    }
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

void paintBatteryBolt(QPainter &painter, const QPointF &center, qreal scale, const QColor &ink,
                      const QColor &paper)
{
    static const auto bolt = artwork::indicators_charging_bolt();
    QTransform placement;
    placement.translate(center.x(), center.y());
    placement.scale(scale, scale);
    placement.translate(-bolt.canvas / 2, -bolt.canvas / 2);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(paper, 2 * scale));
    painter.setBrush(ink);
    painter.drawPath(placement.map(bolt.path));
    painter.restore();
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
            && icon != ControlIcon::SearchOptions && icon != ControlIcon::WifiHigh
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
