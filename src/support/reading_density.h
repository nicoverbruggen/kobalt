#pragma once
#include <QtGlobal>
#include <QSize>
#include <atomic>

namespace kobalt {
// The reading screen's pixels per inch. The engine lays out text in device
// pixels, so reading sizes convert here. Each host sets it from its screen;
// the interface keeps its own copy for UI sizes.
inline std::atomic<int> readingPpi{ 300 };

// A screen whose short edge is under 3.4 inches uses the phone layout in
// either orientation. Phones and the BOOX Palma (2.75 inches) do; the six-inch
// Kobo Clara (3.57 inches) and larger e-readers do not.
inline bool isPhoneScreen(QSize screen, int ppi)
{
    const int narrow = qMin(screen.width(), screen.height());
    return ppi > 0 && narrow > 0 && qint64(narrow) * 100 < qint64(ppi) * 340;
}

// The current window is narrower, or shorter, than a six-inch e-reader's
// short edge. Unlike isPhoneScreen, these follow the orientation: a phone in
// landscape is short but not narrow.
inline bool isNarrowWidth(int width, int ppi)
{
    return ppi > 0 && qint64(width) * 100 < qint64(ppi) * 340;
}

inline bool isShortHeight(int height, int ppi)
{
    return isNarrowWidth(height, ppi);
}

// Reading sizes are designed at 300 ppi, like the UI, and keep their physical
// size on other screens.
inline int readingPixels(int design)
{
    return qRound(design * readingPpi.load() / 300.0);
}

inline int defaultFontPixels()
{
    return qRound(11 * readingPpi.load() / 72.0);
}

inline int minimumFontPixels()
{
    return qRound(6 * readingPpi.load() / 72.0);
}

inline int maximumFontPixels()
{
    return qRound(48 * readingPpi.load() / 72.0);
}

// Page margins in design pixels at 300 ppi.
inline constexpr int defaultSideMarginDesign = 48;
inline constexpr int defaultVerticalMarginDesign = 21;
inline constexpr int marginStep = 3;
inline constexpr int marginDragStep = 12;

// Use the full screen before reserving space for the header, footer or cutouts.
// Round down once, in slider steps, so rotation keeps the same endpoint.
inline int maximumMarginDesign(QSize screen)
{
    const int edge = qMax(0, qMin(screen.width(), screen.height()));
    return int(qint64(edge) * 300 / (4 * readingPpi.load() * marginStep)) * marginStep;
}

inline int defaultMarginPixels()
{
    return readingPixels(defaultSideMarginDesign);
}

// Fit the requested margins after the header and footer take their space.
// Reserve three typical lines, using the same line estimate as sliceSize().
inline int verticalMarginLimitPixels(int bodyHeight, int fontPixels, int spacing)
{
    const int textHeight = qRound(3 * 1.2 * fontPixels * spacing / 100.0);
    return qMax(0, (bodyHeight - textHeight) / 2);
}

inline int maximumLegacyColumnSpacingPixels()
{
    return readingPixels(120);
}

inline int defaultVerticalMarginPixels(int sideMargin)
{
    return qMin(sideMargin, readingPixels(defaultVerticalMarginDesign));
}

// The text size control counts half points, so a size reads the same on every
// screen: 21 is 10.5 pt, 44 pixels at 300 ppi. The range stays inside the pixel
// limits above on every density.
inline constexpr int minimumHalfPoints = 12, maximumHalfPoints = 96;

inline int halfPointPixels(int halfPoints)
{
    return qRound(halfPoints * readingPpi.load() / 144.0);
}

inline int pixelHalfPoints(int pixels)
{
    return qRound(pixels * 144.0 / readingPpi.load());
}

// The margin control counts 300 ppi pixels.
inline int marginDesign(int pixels)
{
    return qRound(pixels * 300.0 / readingPpi.load());
}

// At 167 ppi both 267 and 268 units render as 149 pixels. Prefer the
// selectable step when it gives the same pixels, including at the limit.
inline int sliderMarginDesign(int pixels)
{
    const int design = marginDesign(pixels);
    const int step = qRound(double(design) / marginStep) * marginStep;
    return readingPixels(step) == pixels ? step : design;
}
} // namespace kobalt
