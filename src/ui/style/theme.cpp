#include "theme.h"
#include "metrics.h"
#include "fonts.h"
#include <QHash>
#include <QPainter>
#include <QVariant>
#include <algorithm>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#  include <private/qwidget_p.h>
#endif

namespace kobalt::ui {
const ThemeColors &themeColors(bool dark, const QString &palette)
{
    static const ThemeColors light = [] {
        ThemeColors colors;
        colors.paper = QColor(Qt::white);
        colors.ink = QColor(Qt::black);
        colors.secondaryInk = QColor(0x333333);
        colors.disabledInk = QColor(0x999999);
        colors.divider = QColor(0xb8b8b8);
        colors.outline = QColor(0x666666);
        colors.pressedPaper = QColor(0xdddddd);
        colors.swipeCaptionInk = QColor(0x666666);
        colors.lightHintPaper = QColor(0xe6e6e6);
        colors.sleepPaper = QColor(Qt::white);
        colors.overviewPaper = QColor(0xf1f1f1);
        colors.openingTrack = QColor(0xd3d3d3);
        colors.modalFade = colors.paper;
        colors.modalFade.setAlpha(90);
        colors.modalPattern = QColor(85, 85, 85, 150);
        colors.sleepDim = QColor(0, 0, 0, 40);
        return colors;
    }();
    static const ThemeColors night = [] {
        ThemeColors colors;
        colors.paper = QColor(Qt::black);
        colors.ink = QColor(Qt::white);
        colors.secondaryInk = QColor(0xcccccc);
        colors.disabledInk = QColor(0x999999);
        colors.divider = QColor(0x666666);
        colors.outline = QColor(0xbbbbbb);
        colors.pressedPaper = QColor(0x333333);
        colors.swipeCaptionInk = QColor(0xaaaaaa);
        colors.lightHintPaper = QColor(0x222222);
        colors.sleepPaper = QColor(0x202020);
        colors.overviewPaper = QColor(0x242424);
        colors.openingTrack = QColor(0x2c2c2c);
        colors.modalFade = colors.paper;
        colors.modalFade.setAlpha(90);
        colors.modalPattern = QColor(170, 170, 170, 150);
        colors.sleepDim = QColor(0, 0, 0, 40);
        return colors;
    }();
    const auto tinted = [](ThemeColors colors, QColor paper, QColor ink, QColor secondary,
                           QColor divider, QColor disabled, QColor pressed) {
        colors.paper = paper;
        colors.ink = ink;
        colors.secondaryInk = colors.outline = secondary;
        colors.divider = divider;
        colors.disabledInk = disabled;
        colors.pressedPaper = pressed;
        colors.lightHintPaper = colors.pressedPaper;
        colors.overviewPaper = colors.lightHintPaper;
        colors.swipeCaptionInk = colors.secondaryInk;
        colors.openingTrack = colors.divider;
        colors.modalFade = colors.paper;
        colors.modalFade.setAlpha(90);
        return colors;
    };
    static const auto blueDay =
            tinted(light, "#f8fbff", "#183758", "#3d6082", "#9bbad6", "#6986a1", "#d9e9f8");
    static const auto blueNight =
            tinted(night, "#101d2c", "#e6f2ff", "#b8d5ef", "#496e92", "#819db7", "#294661");
    static const auto sageDay =
            tinted(light, "#f8faf6", "#253d30", "#46604e", "#acbcae", "#697e6d", "#e0e9de");
    static const auto sageNight =
            tinted(night, "#171f19", "#edf3ea", "#bfd0be", "#536b59", "#91a693", "#304235");
    static const auto sepiaDay =
            tinted(light, "#fcf9f1", "#403428", "#685443", "#c9bba6", "#827362", "#eee5d5");
    static const auto sepiaNight =
            tinted(night, "#231e19", "#f5ede0", "#d5c4ac", "#71624e", "#a99a86", "#44392d");
    if (palette == "blue")
        return dark ? blueNight : blueDay;
    if (palette == "sage")
        return dark ? sageNight : sageDay;
    if (palette == "sepia")
        return dark ? sepiaNight : sepiaDay;
    return dark ? night : light;
}

QString interfacePalette(const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget()) {
        const auto value = widget->property("kobalt_palette");
        if (value.isValid())
            return value.toString();
    }
    return {};
}

const ThemeColors &themeColors(const QWidget *widget)
{
    return themeColors(darkTheme(widget), interfacePalette(widget));
}

namespace {
QRectF pixelAlignedRect(const QPainter &painter, const QRectF &rect)
{
    const auto transform = painter.deviceTransform();
    if (transform.type() > QTransform::TxScale || transform.m11() <= 0 || transform.m22() <= 0)
        return rect;
    const QRectF device = transform.mapRect(rect);
    const QRectF aligned(qRound(device.left()), qRound(device.top()),
                         qMax(1, qRound(device.right()) - qRound(device.left())),
                         qMax(1, qRound(device.bottom()) - qRound(device.top())));
    return transform.inverted().mapRect(aligned);
}

// Qt 6 keeps the new sheet of a widget whose subtree is not polished yet and
// styles the widget when it is first polished. Qt 5.2 polishes the widget and
// its whole subtree at once whenever an ancestor already has a sheet, and
// again when the widgets are shown, so each sheet of a new panel costs a full
// pass. Store the sheet the way Qt 6 does instead.
// Qt 5.2 caches each parsed sheet until the next repolish, and its polish
// does not drop that copy as Qt 6 does. A widget that already has a sheet may
// have a parsed copy, so a changed sheet still takes the repolish.
void applyStyleSheet(QWidget *widget, const QString &style)
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const auto polished = [](QWidget *candidate) {
        return static_cast<QWidgetPrivate *>(QObjectPrivate::get(candidate))->polished != nullptr;
    };
    auto *d = static_cast<QWidgetPrivate *>(QObjectPrivate::get(widget));
    if (d->extra && d->extra->style && d->extra->style->inherits("QStyleSheetStyle")
        && d->extra->styleSheet.isEmpty() && !polished(widget)) {
        const auto children = widget->findChildren<QWidget *>();
        if (std::none_of(children.begin(), children.end(), polished)) {
            d->extra->styleSheet = style;
            return;
        }
    }
#endif
    widget->setStyleSheet(style);
}
} // namespace

void paintEdges(QPainter &painter, const QRect &rect, Edges edges, const QColor &ink, int width)
{
    if (rect.isEmpty() || width <= 0 || !edges)
        return;
    const QRectF bounds(rect);
    // Snap both boundaries of each strip. Rounding its width separately can
    // extend the rule under adjacent opaque widgets at fractional scales.
    const auto fill = [&](const QRectF &strip) {
        painter.fillRect(pixelAlignedRect(painter, strip), ink);
    };
    if (edges.testFlag(Qt::TopEdge))
        fill(QRectF(bounds.left(), bounds.top(), bounds.width(), width));
    if (edges.testFlag(Qt::BottomEdge))
        fill(QRectF(bounds.left(), bounds.bottom() - width, bounds.width(), width));
    if (edges.testFlag(Qt::LeftEdge))
        fill(QRectF(bounds.left(), bounds.top(), width, bounds.height()));
    if (edges.testFlag(Qt::RightEdge))
        fill(QRectF(bounds.right() - width, bounds.top(), width, bounds.height()));
}

void paintButtonShape(QPainter &painter, const QRect &rect, const QColor &paper, const QColor &fill,
                      const QColor &border)
{
    painter.fillRect(rect, paper);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(border, metrics::control::border));
    painter.setBrush(fill);
    const qreal inset = int(metrics::control::border) / 2.0;
    painter.drawRoundedRect(pixelAlignedRect(painter, rect).adjusted(inset, inset, -inset, -inset),
                            metrics::control::buttonRadius, metrics::control::buttonRadius);
    painter.restore();
}

bool darkTheme(const QWidget *widget)
{
    for (auto *ancestor = widget; ancestor; ancestor = ancestor->parentWidget()) {
        const auto theme = ancestor->property("reader_dark");
        if (theme.isValid())
            return theme.toBool();
    }
    return false;
}

bool softerDividers(const QWidget *widget)
{
    for (; widget; widget = widget->parentWidget()) {
        const auto value = widget->property(softerDividersProperty);
        if (value.isValid())
            return value.toBool();
    }
    return false;
}

static QColor themeDivider(const ThemeColors &colors, bool softer)
{
    const auto &line = colors.divider;
    if (!softer)
        return line;
    const auto &paper = colors.paper;
    return QColor((2 * line.red() + paper.red() + 1) / 3,
                  (2 * line.green() + paper.green() + 1) / 3,
                  (2 * line.blue() + paper.blue() + 1) / 3);
}

QColor dividerColor(const QWidget *widget)
{
    return themeDivider(themeColors(widget), softerDividers(widget));
}

QColor sectionColor(const QWidget *widget)
{
    return themeColors(widget).pressedPaper;
}

QColor noteColor(const QWidget *widget)
{
    return themeColors(widget).secondaryInk;
}

QColor labelInk(const QWidget *widget, QPalette::ColorRole role)
{
    // In light a disabled label keeps plain ink under its opacity, because a
    // lighter grey is dithered on e-ink. Style sheets give disabled buttons
    // the disabled ink, and whether that reaches the palette depends on when
    // Qt polishes the widget, so light does not read it. Dark uses the palette.
    if (widget->isEnabled() || darkTheme(widget))
        return widget->palette().color(role);
    return themeColors(widget).ink;
}

void paintHeaderRules(QPainter &painter, const QWidget *view)
{
    painter.fillRect(0, metrics::chrome::statusHeight - metrics::control::border, view->width(),
                     metrics::control::border, view->palette().color(QPalette::Mid));
    painter.fillRect(0, metrics::chrome::headerHeight() - metrics::chrome::heavyRule, view->width(),
                     metrics::chrome::heavyRule, view->palette().color(QPalette::WindowText));
}

void readerStyle(QWidget *widget, const QString &source)
{
    widget->setProperty("reader_style", source);
    const bool dark = darkTheme(widget);
    // The sheet depends only on the source, the theme and the fonts that the
    // source names. On Kobo, building it costs about as much as setting it, and
    // a book opening builds the same few sources hundreds of times.
    static const char *const placeholders[] = { "@ui-font-family@", "@ui-caption-family@",
                                                "@header-footer-font@" };
    QString families[3];
    for (int index = 0; index < 3; ++index)
        if (source.contains(QLatin1String(placeholders[index])))
            families[index] = (index == 0           ? interfaceFont()
                                       : index == 1 ? chromeFont()
                                                    : headerFooterFont())
                                      .family();
    const auto palette = interfacePalette(widget);
    const bool softer = softerDividers(widget);
    const auto key = palette + QString(dark ? "1\n" : "0\n") + families[0] + '\n' + families[1]
            + '\n' + families[2] + (softer ? "\n1\n" : "\n0\n") + source;
    static QHash<QString, QString> sheets;
    auto sheet = sheets.constFind(key);
    if (sheet == sheets.constEnd()) {
        // Sources that name a book font can keep adding entries.
        if (sheets.size() >= 512)
            sheets.clear();
        const auto &colors = themeColors(dark, palette);
        auto style = QString("QPushButton{border-radius:%1px;} ")
                             .arg(int(metrics::control::buttonRadius));
        style += source.contains('{') ? source : QString("*{%1}").arg(source);
        const auto escapedFamily = [](QString name) {
            name.replace('\\', "\\\\");
            name.replace('\"', "\\\"");
            name.replace('\'', "\\'");
            return name;
        };
        style.replace(placeholders[0], escapedFamily(families[0]));
        style.replace(placeholders[1], escapedFamily(families[1]));
        style.replace(placeholders[2], "\"" + escapedFamily(families[2]) + "\"");
        style += " QPushButton:disabled,QPushButton:checked:disabled,QPushButton:pressed:disabled{"
                 "color:palette(mid);background:palette(window);border-color:palette(midlight);}";
        style.replace("palette(window-text)", colors.ink.name());
        style.replace("palette(window)", colors.paper.name());
        style.replace("palette(midlight)", colors.pressedPaper.name());
        style.replace("palette(mid)", colors.disabledInk.name());
        style.replace("palette(light)", themeDivider(colors, softer).name());
        // Captions and notes name palette(placeholder-text). In light they use
        // plain ink, because grey text is dithered on e-ink. Dark uses the
        // secondary ink. Plain ink is also what the light palette gives, so
        // labels that paint from their palette look the same whether Qt
        // applies this sheet before or after the palette.
        style.replace("palette(placeholder-text)",
                      (dark ? colors.secondaryInk : colors.ink).name());
        style.replace("palette(dark)", colors.outline.name());
        style.replace("@swipe-caption-ink@", colors.swipeCaptionInk.name());
        sheet = sheets.insert(key, style);
    }
    if (widget->styleSheet() != *sheet)
        applyStyleSheet(widget, *sheet);
}

QPalette readerPalette(QPalette colors, bool dark, const QString &palette, bool softenDividers)
{
    const auto &theme = themeColors(dark, palette);
    for (const auto role :
         { QPalette::Window, QPalette::Base, QPalette::Button, QPalette::HighlightedText })
        colors.setColor(role, theme.paper);
    for (const auto role :
         { QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::Highlight })
        colors.setColor(role, theme.ink);
    colors.setColor(QPalette::Mid, theme.disabledInk);
    colors.setColor(QPalette::Midlight, theme.pressedPaper);
    colors.setColor(QPalette::Light, themeDivider(theme, softenDividers));
    colors.setColor(QPalette::Dark, theme.outline);
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
    colors.setColor(QPalette::PlaceholderText, theme.secondaryInk);
#endif
    return colors;
}

void applyReaderPalette(QWidget *widget, const QPalette &colors, bool builtInTheme)
{
    const auto source = widget->property("reader_style");
    // A new widget inherits the active theme. Its polished style sheet already
    // owns its caption and disabled text colors. Setting the plain palette now
    // would replace those colors without changing the sheet to apply them again.
    if (!builtInTheme || !source.isValid()) {
        widget->setPalette(colors);
        if (source.isValid())
            readerStyle(widget, source.toString());
    }
    auto styled = widget->palette();
    for (const auto role : {
                 QPalette::Mid,
                 QPalette::Midlight,
                 QPalette::Light,
                 QPalette::Dark,
#if QT_VERSION >= QT_VERSION_CHECK(5, 12, 0)
                 QPalette::PlaceholderText,
#endif
         })
        for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
            styled.setColor(group, role, colors.color(group, role));
    widget->setPalette(styled);
}
} // namespace kobalt::ui
