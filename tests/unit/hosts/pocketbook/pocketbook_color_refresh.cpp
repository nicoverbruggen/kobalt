#include "hosts/pocketbook/qpa/color_refresh.h"
#include <QColor>

using pocketbook::paintForRefresh;
using pocketbook::RefreshBand;

static void check(const QVarLengthArray<RefreshBand, 3> &actual,
                  std::initializer_list<RefreshBand> expected)
{
    if (actual.size() != qsizetype(expected.size()))
        qFatal("Unexpected number of refresh submissions");
    int i = 0;
    for (const auto &band : expected) {
        if (actual[i].area != band.area || actual[i].hq != band.hq)
            qFatal("Wrong refresh rectangle or HQ mode at submission %d", i);
        ++i;
    }
}

static void pageTurns(bool sideways)
{
    // Simulate an RGB panel with an unaligned header and footer. Rotate both
    // the damage and the book labels into physical coordinates for landscape.
    auto region = [=](int top, int height) {
        return sideways ? QRect(top, 0, height, 96) : QRect(0, top, 96, height);
    };
    const QRect screen = region(0, 144), body = region(13, 118);
    const QRect header = region(0, 16), text = region(16, 112), footer = region(128, 16);
    QImage panel(screen.size(), QImage::Format_RGB888);
    panel.fill(Qt::white);
    const QColor blue("#183758");
    auto turn = [&](QColor title, QColor ink, QColor count) {
        return paintForRefresh(panel, screen, false, body, sideways, [&] {
            panel.fill(Qt::white);
            panel.setPixelColor(region(12, 1).center(), title);
            panel.setPixelColor(text.center(), ink);
            panel.setPixelColor(region(131, 1).center(), count);
        });
    };
    check(turn(Qt::black, Qt::black, Qt::black), { { screen, false } });
    check(turn(blue, Qt::black, blue), { { header, true }, { text, false }, { footer, true } });
    check(turn(blue, Qt::black, blue), { { header, true }, { text, false }, { footer, true } });
    // A changed page count should not flash the body or touch the title.
    const auto damage = region(23, 116);
    check(paintForRefresh(panel, damage, false, body, sideways,
                          [&] { panel.setPixelColor(region(132, 1).center(), blue); }),
          { { region(23, 105), false }, { region(128, 11), true } });
    check(turn(blue, Qt::red, blue), { { screen, true } });
    check(turn(blue, Qt::black, blue), { { screen, true } });
    check(turn(blue, Qt::black, blue), { { header, true }, { text, false }, { footer, true } });
    // A scheduled cleanup has no body split. Clearing the theme needs HQ once.
    check(paintForRefresh(panel, screen, false, {}, sideways, [] { }), { { screen, true } });
    check(turn(Qt::black, Qt::black, Qt::black),
          { { header, true }, { text, false }, { footer, true } });
    check(turn(Qt::black, Qt::black, Qt::black), { { screen, false } });
    check(turn(Qt::black, Qt::red, Qt::black),
          { { header, false }, { text, true }, { footer, false } });
    check(paintForRefresh(panel, screen, true, body, sideways, [] { }), { { screen, true } });
}

int main()
{
    pageTurns(false);
    pageTurns(true);
    // Five RGB pixels use 15 bytes. Padding must not count as a colored pixel.
    QImage panel(5, 3, QImage::Format_RGB888);
    panel.fill(Qt::white);
    panel.scanLine(0)[15] = 123;
    const QRect corner(4, 2, 1, 1);
    auto repaint = [&](const QRect &area, QColor ink, bool hq) {
        check(paintForRefresh(panel, area, false, {}, false,
                              [&] { panel.setPixelColor(area.topLeft(), ink); }),
              { { area, hq } });
    };
    repaint(panel.rect(), QColor(128, 128, 128), false);
    repaint(corner, QColor(245, 255, 255), false);
    repaint(corner, QColor(255, 244, 255), true);
    repaint(QRect(0, 0, 4, 3), Qt::black, false);
    repaint(corner, Qt::white, true);
    repaint(corner, Qt::black, false);
    check(paintForRefresh(panel, panel.rect(), true, {}, false, [] { }),
          { { panel.rect(), true } });
    QImage mono(5, 3, QImage::Format_Grayscale8);
    bool painted = false;
    check(paintForRefresh(mono, mono.rect(), true, {}, false, [&] { painted = true; }),
          { { mono.rect(), false } });
    if (!painted)
        qFatal("Monochrome framebuffer must paint");
}
