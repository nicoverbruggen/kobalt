#pragma once
#include <QWidget>
#include "metrics.h"

class QPainter;

namespace kobalt::ui {
// Fixed UI colors. Book content, annotation tints and native host controls have
// their own color policies. Selected controls exchange paper and ink.
// disabledLabel is the solid color of a disabled control's label and icon.
// disabledInk is a gray for rules and borders; the palette's Mid role holds it.
struct ThemeColors
{
    QColor paper, ink, secondaryInk, disabledInk, disabledLabel, divider, outline, pressedPaper;
    QColor swipeCaptionInk, lightHintPaper, sleepPaper, overviewPaper, openingTrack;
    QColor modalFade, modalPattern, sleepDim;
};

const ThemeColors &themeColors(bool dark, const QString &palette = {});
QString interfacePalette(const QWidget *widget);
const ThemeColors &themeColors(const QWidget *widget);
using Edges = QFlags<Qt::Edge>;
// These components use public Qt Widgets APIs shared by Qt 5 and Qt 6.
// Their parent owns the widgets. Reader actions and firmware hooks stay outside.
void paintEdges(QPainter &painter, const QRect &rect, Edges edges, const QColor &ink,
                int width = metrics::control::border);
void paintButtonShape(QPainter &painter, const QRect &rect, const QColor &paper, const QColor &fill,
                      const QColor &border);
// The reader may be embedded in a desktop or fixture window with its own theme.
bool darkTheme(const QWidget *widget);
inline constexpr auto softerDividersProperty = "kobalt_softer_dividers";
bool softerDividers(const QWidget *widget);
// Light dividers between rows and grey secondary text follow the reader theme.
QColor dividerColor(const QWidget *widget);
QColor sectionColor(const QWidget *widget);
QColor noteColor(const QWidget *widget);
// The label ink of a control that paints from its palette role. A disabled
// control paints its label and icon solid in the theme's disabled label color.
QColor labelInk(const QWidget *widget, QPalette::ColorRole role = QPalette::WindowText);
// The status rule and the heavy lower rule of a view that uses the header geometry.
void paintHeaderRules(QPainter &painter, const QWidget *view);
// The reader's paper, ink and gray roles in light or dark mode.
QPalette readerPalette(QPalette base, bool dark, const QString &palette = {},
                       bool softenDividers = false);
// Sets the palette, then the colors of the widget's look; see look.h.
void applyReaderPalette(QWidget *widget, const QPalette &colors);
} // namespace kobalt::ui
