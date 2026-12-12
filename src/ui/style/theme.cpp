#include "theme.h"
#include "ui/style/widget_theme.h"
#include "metrics.h"
#include "fonts.h"
#include "look.h"
#include <QPainter>
#include <QVariant>
#include <algorithm>

namespace kobalt::ui {
const ThemeColors &themeColors(bool dark, const QString &palette)
{
    static const ThemeColors light = [] {
        ThemeColors colors;
        colors.paper = QColor(Qt::white);
        colors.ink = QColor(Qt::black);
        colors.secondaryInk = QColor(0x333333);
        colors.disabledInk = QColor(0x999999);
        // Exact levels of the 16-level e-ink grays, so they are not dithered.
        colors.disabledLabel = QColor(0x888888);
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
        colors.disabledLabel = QColor(0x555555);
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
    // The disabled label color lies between the secondary ink and the paper,
    // with the contrast against the paper of the neutral theme's.
    const auto tinted = [](ThemeColors colors, QColor paper, QColor ink, QColor secondary,
                           QColor divider, QColor disabled, QColor disabledLabel, QColor pressed) {
        colors.paper = paper;
        colors.ink = ink;
        colors.secondaryInk = colors.outline = secondary;
        colors.divider = divider;
        colors.disabledInk = disabled;
        colors.disabledLabel = disabledLabel;
        colors.pressedPaper = pressed;
        colors.lightHintPaper = colors.pressedPaper;
        colors.overviewPaper = colors.lightHintPaper;
        colors.swipeCaptionInk = colors.secondaryInk;
        colors.openingTrack = colors.divider;
        colors.modalFade = colors.paper;
        colors.modalFade.setAlpha(90);
        return colors;
    };
    static const auto blueDay = tinted(light, "#f8fbff", "#183758", "#3d6082", "#9bbad6", "#6986a1",
                                       "#6e88a2", "#d9e9f8");
    static const auto blueNight = tinted(night, "#101d2c", "#e6f2ff", "#b8d5ef", "#496e92",
                                         "#819db7", "#516578", "#294661");
    static const auto sageDay = tinted(light, "#f8faf6", "#253d30", "#46604e", "#acbcae", "#697e6d",
                                       "#76897b", "#e0e9de");
    static const auto sageNight = tinted(night, "#171f19", "#edf3ea", "#bfd0be", "#536b59",
                                         "#91a693", "#5b665b", "#304235");
    static const auto sepiaDay = tinted(light, "#fcf9f1", "#403428", "#685443", "#c9bba6",
                                        "#827362", "#918273", "#eee5d5");
    static const auto sepiaNight = tinted(night, "#231e19", "#f5ede0", "#d5c4ac", "#71624e",
                                          "#a99a86", "#6d6356", "#44392d");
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
        const auto theme = WidgetTheme::local(ancestor);
        if (theme != WidgetTheme::Mode::Inherit)
            return theme == WidgetTheme::Mode::Dark;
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
    // A disabled label takes the theme's color, not the palette's, because
    // whether a look's disabled ink reaches the palette depends on when Qt
    // polishes the widget. Both colors are exact e-ink grays, so it is solid.
    if (!widget->isEnabled())
        return themeColors(widget).disabledLabel;
    return widget->palette().color(role);
}

void paintHeaderRules(QPainter &painter, const QWidget *view)
{
    painter.fillRect(0, metrics::chrome::statusHeight - metrics::control::border, view->width(),
                     metrics::control::border, view->palette().color(QPalette::Mid));
    painter.fillRect(0, metrics::chrome::headerHeight() - metrics::chrome::heavyRule, view->width(),
                     metrics::chrome::heavyRule, view->palette().color(QPalette::WindowText));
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

void applyReaderPalette(QWidget *widget, const QPalette &colors)
{
    widget->setPalette(colors);
    // The reset sheet under Nickel rewrites the gray roles of every widget it
    // gives a solid background; see look.cpp. Restore the theme's.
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
    // The look's own colors go over the theme's.
    restyle(widget);
}
} // namespace kobalt::ui
