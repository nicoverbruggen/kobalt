#include "reader_ui.h"
#include "app/reader/settings/sleep_gallery.h"
#include "app/reader/sleep/sleep_screen.h"
#include "ui/style/scale.h"
#include <QTest>

using namespace kobalt;

void ReaderUiTests::sleepProgressFigures_data()
{
    QTest::addColumn<bool>("ring");
    QTest::newRow("bookmark") << false;
    QTest::newRow("ring") << true;
}

// Both progress figures show tenths, including when a battery update redraws them.
void ReaderUiTests::sleepProgressFigures()
{
    QFETCH(bool, ring);
    ui::setDensity(300);
    QImage background(1072, 1448, QImage::Format_RGB32);
    background.fill(Qt::white);
    sleep::Snapshot shot;
    shot.design = ring ? sleep::Design::Ring : sleep::Design::Bookmark;
    shot.percent = 42;
    shot.dimPage = false;
    // Check the digits independently of the ring's arc.
    const auto figure = ring ? QRect(320, 550, 432, 210)
                             : reader::sleepScreenCardRect(background.size(), false, shot.tile);
    for (auto status : { reader::SleepStatus::Sleeping, reader::SleepStatus::PoweredOff }) {
        shot.percentTenths = 421;
        const auto first = reader::sleepDesignImage(background, shot, 61, status);
        shot.percentTenths = 424;
        QVector<QImage> underlay;
        auto second = reader::sleepDesignImage(background, shot, 61, status, &underlay);
        QVERIFY(first.copy(figure) != second.copy(figure));
        if (ring) {
            // The arc changes even while the whole percentage stays at 42.
            const QRect arc(600, 890, 180, 120);
            QVERIFY(first.copy(arc) != second.copy(arc));
        }
        if (status == reader::SleepStatus::Sleeping) {
            reader::repaintSleepStatus(second, underlay, shot, 62, reader::SleepStatus::Charging);
            QCOMPARE(second,
                     reader::sleepDesignImage(background, shot, 62, reader::SleepStatus::Charging));
        }
    }
}

void ReaderUiTests::customSleepPreview_data()
{
    QTest::addColumn<bool>("split");
    QTest::newRow("split") << true;
    QTest::newRow("late-overlay") << false;
}

// A custom tile keeps both backgrounds and redraws an overlay decoded after opening.
void ReaderUiTests::customSleepPreview()
{
    QFETCH(bool, split);
    ui::setDensity(300);
    const QSize size(1072, 1448);
    reader::SleepGallery gallery(nullptr, { { sleep::Design::Custom } }, sleep::Design::Custom, {},
                                 size);
    gallery.resize(size);
    sleep::Custom custom;
    custom.same = !split;
    custom.sleep = { sleep::Mode::Overlay, sleep::Design::Cover };
    custom.off = { sleep::Mode::Cover, sleep::Design::Cover };
    gallery.setCustom(custom);
    QImage cover(size, QImage::Format_RGB32), overlay(size, QImage::Format_RGB32);
    cover.fill(QColor(48, 48, 48));
    overlay.fill(QColor(200, 200, 200));
    gallery.setCover(cover);
    if (split)
        gallery.setOverlay(overlay);
    gallery.show();
    auto *grid = gallery.findChild<QWidget *>("sleepGalleryGrid");
    QVERIFY(grid && grid->isVisible());
    // The first preview occupies the top-left cell of the two-by-two grid.
    auto preview = grid->grab().toImage();
    const QPoint upper(preview.width() / 5, preview.height() / 8);
    const QPoint lower(preview.width() * 3 / 10, preview.height() / 4);
    if (!split) {
        QVERIFY(preview.pixelColor(upper) != overlay.pixelColor(0, 0));
        gallery.setOverlay(overlay);
        preview = grid->grab().toImage();
    }
    QCOMPARE(preview.pixelColor(upper), overlay.pixelColor(0, 0));
    QCOMPARE(preview.pixelColor(lower), split ? cover.pixelColor(0, 0) : overlay.pixelColor(0, 0));
    if (split) {
        // An empty wallpaper folder and a book without a cover both show the dimmed page.
        QImage page(size, QImage::Format_RGB32);
        page.fill(QColor(160, 160, 160));
        gallery.setPage(page);
        gallery.setCover({});
        custom.sleep.backdrop = sleep::Mode::Wallpaper;
        gallery.setCustom(custom);
        preview = grid->grab().toImage();
        reader::dimSleepPage(page, false);
        QCOMPARE(preview.pixelColor(upper), page.pixelColor(0, 0));
        QCOMPARE(preview.pixelColor(lower), page.pixelColor(0, 0));
    }
}
