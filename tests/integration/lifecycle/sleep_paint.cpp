#include "platform/api/reader_refresh.h"
#include "suite.h"
#include "ui/style/widget_theme.h"
#include "fixture.h"
#include "render/sleep_paint.h"
#include <QPainter>

using namespace lifecycle;

void ReaderLifecycleTests::sleepScreenDimsOnlyItsOwnedPage_data()
{
    QTest::addColumn<int>("ppi");
    QTest::addColumn<bool>("dark");
    for (int ppi : { 212, 300 }) {
        QTest::newRow(qPrintable(QString::number(ppi) + "-light")) << ppi << false;
        QTest::newRow(qPrintable(QString::number(ppi) + "-dark")) << ppi << true;
    }
}

void ReaderLifecycleTests::sleepScreenDimsOnlyItsOwnedPage()
{
    QFETCH(int, ppi);
    QFETCH(bool, dark);
    const int previous = ui::density();
    ui::setDensity(ppi);
    QImage page(1072, 1448, QImage::Format_RGB32);
    page.fill(dark ? QColor(48, 48, 48) : QColor(Qt::white));
    const auto original = page;
    const auto frame = reader::sleepScreenImage(page, "42% read", "37 min to go", dark);
    QCOMPARE(page, original);
    QCOMPARE(frame.size(), page.size());
    QVERIFY(qGray(frame.pixel(1000, 200)) < qGray(page.pixel(1000, 200)));
    QVERIFY(frame != reader::sleepScreenImage(page, "42% read", {}, dark));
    QVERIFY(reader::sleepScreenImage({}, "42% read", {}, dark).isNull());
    for (const int percent : { 0, 67, 100 }) {
        QCOMPARE(reader::sleepScreenImage(page, "42% read", "37 min to go", dark, percent,
                                          reader::SleepStatus::Sleeping),
                 frame);
    }
    const auto charging = reader::sleepScreenImage(page, "42% read", "37 min to go", dark, 67,
                                                   reader::SleepStatus::Charging);
    const auto charged = reader::sleepScreenImage(page, "42% read", "37 min to go", dark, 67,
                                                  reader::SleepStatus::Charged);
    QVERIFY(charging != charged);
    QVERIFY(charging != frame && charged != frame);
    QVERIFY(charged
            != reader::sleepScreenImage(page, "42% read", "37 min to go", dark, 100,
                                        reader::SleepStatus::Charged));
    QVERIFY(charging
            != reader::sleepScreenImage(page, "42% read", "37 min to go", dark, 23,
                                        reader::SleepStatus::Charging));
    QVERIFY(charging
            != reader::sleepScreenImage(page, "42% read", "37 min to go", dark, -1,
                                        reader::SleepStatus::Charging));
    QCOMPARE(reader::sleepStatusText(reader::SleepStatus::Sleeping),
             strings::get("sleep.sleeping"));
    QCOMPARE(reader::sleepStatusText(reader::SleepStatus::Charging),
             strings::get("sleep.charging"));
    QCOMPARE(reader::sleepStatusText(reader::SleepStatus::Charged), strings::get("sleep.charged"));
    ui::setDensity(previous);
}

void ReaderLifecycleTests::sleepTilesRepaintOnlyTheirArea_data()
{
    QTest::addColumn<int>("ppi");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("tileIndex");
    for (const int ppi : { 212, 300 }) {
        for (const auto tile : sleep::tiles) {
            const auto name = QString::number(ppi) + "-" + sleep::value(tile);
            QTest::newRow(qPrintable(name + "-light")) << ppi << false << int(tile);
            QTest::newRow(qPrintable(name + "-dark")) << ppi << true << int(tile);
        }
    }
}

void ReaderLifecycleTests::sleepTilesRepaintOnlyTheirArea()
{
    QFETCH(int, ppi);
    QFETCH(bool, dark);
    QFETCH(int, tileIndex);
    const auto tile = sleep::Tile(tileIndex);
    const int previous = ui::density();
    ui::setDensity(ppi);
    for (const QSize size : { QSize(1072, 1448), QSize(1448, 1072) }) {
        QImage page(size, QImage::Format_RGB32);
        page.fill(QColor(150, 150, 150));
        const auto paint = [&](const QImage &background, reader::SleepStatus status, bool dim,
                               int percent = 42, int battery = 67) {
            return reader::sleepScreenImage(background, "42% read", "3 h 37 min to go", dark,
                                            battery, status, dim, tile, percent);
        };
        const auto area = reader::sleepScreenCardRect(size, true, tile);
        const auto sleeping = paint(page, reader::SleepStatus::Sleeping, true);
        const auto charging = paint(page, reader::SleepStatus::Charging, true);
        const auto charged = paint(page, reader::SleepStatus::Charged, true, 42, 100);
        const auto poweredOff = paint(page, reader::SleepStatus::PoweredOff, true);
        if (tile == sleep::Tile::None) {
            QVERIFY(area.isEmpty());
            QVERIFY(sleeping != page);
            QCOMPARE(charging, sleeping);
            QCOMPARE(charged, sleeping);
            QCOMPARE(poweredOff, sleeping);
            QCOMPARE(paint(page, reader::SleepStatus::Sleeping, false), page);
            continue;
        }
        QVERIFY(QRect(QPoint(), size).contains(area));
        QVERIFY(sleeping != charging);
        QVERIFY(sleeping != poweredOff);
        if (tile == sleep::Tile::Bookmark) {
            const QPoint fill = area.topLeft() + QPoint(area.width() / 2, 1);
            const QPoint outline = area.topLeft() + QPoint(0, 1);
            QCOMPARE(sleeping.pixelColor(fill), ui::themeColors(dark).sleepPaper);
            QCOMPARE(sleeping.pixelColor(outline), ui::themeColors(dark).ink);
            QCOMPARE(charging.pixelColor(fill), ui::themeColors(dark).sleepPaper);
            QCOMPARE(poweredOff.pixelColor(fill), ui::themeColors(true).paper);

            const int captionTop = ui::metrics::sleep::ribbonTop;
            const int captionHeight =
                    ui::interfaceLineHeight(ui::captionFont(ui::metrics::sleep::captionText));
            const QRect aboveCaption(area.left(), area.top(), area.width(), captionTop);
            const QRect belowCaption = area.adjusted(0, captionTop + captionHeight, 0, 0);
            QVERIFY(charging.copy(aboveCaption) != sleeping.copy(aboveCaption));
            QVERIFY(charged.copy(aboveCaption) != sleeping.copy(aboveCaption));
            QCOMPARE(charging.copy(belowCaption), sleeping.copy(belowCaption));
            QCOMPARE(charged.copy(belowCaption), sleeping.copy(belowCaption));
        }
        // A battery update refreshes only the tile's area, so nothing outside it may change.
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                if (!area.contains(x, y) && charging.pixel(x, y) != sleeping.pixel(x, y))
                    QFAIL(qPrintable(QString("tile changed %1,%2 outside its area").arg(x).arg(y)));
            }
        }
        // A battery update paints over the retained frame and must give the
        // same pixels as painting the new status once.
        QCOMPARE(paint(charging, reader::SleepStatus::Sleeping, false), sleeping);
        QCOMPARE(paint(sleeping, reader::SleepStatus::Charging, false), charging);
        QCOMPARE(paint(charging, reader::SleepStatus::Charged, false, 42, 100), charged);
        if (tile == sleep::Tile::Card)
            QCOMPARE(paint(page, reader::SleepStatus::Sleeping, true, 90), sleeping);
        else
            QVERIFY(paint(page, reader::SleepStatus::Sleeping, true, 90) != sleeping);
        // Snapshots saved without a percentage still paint.
        QVERIFY(!paint(page, reader::SleepStatus::Sleeping, true, -1).isNull());
        const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            const auto name = QString("%1/%2-%3-%4-%5")
                                      .arg(capture, sleep::value(tile))
                                      .arg(ppi)
                                      .arg(dark ? "dark" : "light")
                                      .arg(size.width() > size.height() ? "landscape" : "portrait");
            QVERIFY(sleeping.save(name + "-sleeping.png"));
            QVERIFY(charging.save(name + "-charging.png"));
            QVERIFY(charged.save(name + "-charged.png"));
            QVERIFY(poweredOff.save(name + "-powered-off.png"));
        }
    }
    ui::setDensity(previous);
}

void ReaderLifecycleTests::sleepPillOmitsUnknownProgress()
{
    sleep::Snapshot shot;
    shot.design = sleep::Design::Pill;
    shot.mode = sleep::Mode::Plain;
    shot.dimPage = false;
    QImage paper(480, 640, QImage::Format_RGB32);
    paper.fill(Qt::white);
    for (auto status : { reader::SleepStatus::Sleeping, reader::SleepStatus::Charging }) {
        const auto pillWidth = [&](int percent) {
            shot.percent = percent;
            const auto image = reader::sleepDesignImage(paper, shot, 67, status);
            QRect ink;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixel(x, y) != paper.pixel(x, y))
                        ink |= QRect(x, y, 1, 1);
            return ink.width();
        };
        const int unknown = pillWidth(-1);
        QVERIFY(unknown > 0);
        QVERIFY2(unknown < pillWidth(0), "Unknown progress still occupies the percentage field");
    }
}

void ReaderLifecycleTests::sleepDesignsRepaintOnlyTheirStatus_data()
{
    QTest::addColumn<int>("designIndex");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("longMetadata");
    QTest::addColumn<bool>("privateBook");
    QTest::addColumn<int>("place");
    const int standard = int(sleep::Place::Default);
    for (const auto design : sleep::designs) {
        // Custom reaches the painters as the status it chose.
        if (sleep::tiled(design) || design == sleep::Design::Stock
            || design == sleep::Design::Custom)
            continue;
        QTest::newRow(qPrintable(sleep::value(design) + "-light"))
                << int(design) << false << false << false << standard;
        QTest::newRow(qPrintable(sleep::value(design) + "-dark"))
                << int(design) << true << false << false << standard;
        for (bool dark : { false, true })
            QTest::newRow(qPrintable(sleep::value(design) + (dark ? "-long-dark" : "-long-light")))
                    << int(design) << dark << true << false << standard;
        for (bool dark : { false, true })
            QTest::newRow(
                    qPrintable(sleep::value(design) + (dark ? "-private-dark" : "-private-light")))
                    << int(design) << dark << false << true << standard;
        // Every other place of a status that moves, with long metadata.
        for (const auto place : sleep::places(design))
            if (place != sleep::defaultPlace(design))
                QTest::newRow(qPrintable(sleep::value(design) + "-" + sleep::value(place)))
                        << int(design) << false << true << false << int(place);
    }
}

// The gallery's newer designs: a battery change may alter only their status
// areas, and repainting those areas gives the pixels of a fresh screen.
void ReaderLifecycleTests::sleepDesignsRepaintOnlyTheirStatus()
{
    QFETCH(int, designIndex);
    QFETCH(bool, dark);
    QFETCH(bool, longMetadata);
    QFETCH(bool, privateBook);
    QFETCH(int, place);
    const auto design = sleep::Design(designIndex);
    const int previous = ui::density();
    ui::setDensity(300);
    // A stand-in cover: pale paper with dark title bars, in the sample book's shape.
    // Review captures can pass a real cover instead.
    QImage cover(600, 851, QImage::Format_RGB32);
    cover.fill(QColor(236, 230, 218));
    const QImage supplied(qEnvironmentVariable("KOBALT_SLEEP_CAPTURE_COVER"));
    if (!supplied.isNull())
        cover = supplied.convertToFormat(QImage::Format_RGB32);
    else {
        QPainter painter(&cover);
        painter.fillRect(QRect(70, 180, 430, 90), QColor(30, 26, 22));
        painter.fillRect(QRect(70, 290, 460, 90), QColor(30, 26, 22));
        painter.fillRect(QRect(70, 600, 400, 12), QColor(60, 54, 48));
    }
    for (const QSize size : { QSize(1072, 1448), QSize(1448, 1072) }) {
        sleep::Snapshot shot;
        shot.design = design;
        shot.privateBook = privateBook;
        shot.mode = sleep::backdrop(design);
        shot.tile = sleep::Tile::None;
        shot.place = sleep::Place(place);
        shot.dimPage = false;
        shot.dark = dark;
        shot.percent = 42;
        shot.progress = "42% read";
        shot.remaining = "3 h 37 min to go";
        shot.details.title = "Trevelyan’s Type Tester";
        shot.details.author = "Nicholas Farbridge";
        shot.details.chapter = "A Decimal Point Misplaced";
        shot.details.clock = "22:14";
        shot.details.left = "3 h 37 min";
        shot.details.todayMilliseconds = 34 * 60000;
        if (longMetadata) {
            shot.details.title = QString("A remarkably long book title ").repeated(80);
            shot.details.chapter = QString("A chapter with a long name ").repeated(80);
            shot.details.author = QString("An author with many names ").repeated(80);
            shot.details.greeting = QString::fromUtf8("Sweet dreams 🌙 ").repeated(20);
        }
        QImage backdrop;
        if (shot.mode == sleep::Mode::Cover) {
            backdrop = sleep::coverBackground(cover, size);
            shot.coverArea = sleep::coverArea(cover.size(), size);
        } else {
            backdrop = QImage(size, QImage::Format_RGB32);
            backdrop.fill(Qt::white);
        }
        if (privateBook) {
            backdrop.fill(shot.mode == sleep::Mode::Cover ? Qt::black : Qt::white);
            shot.coverArea = {};
        }
        QVector<QImage> underlay;
        const auto paint = [&](reader::SleepStatus status, QVector<QImage> *saved = nullptr) {
            return reader::sleepDesignImage(backdrop, shot, 67, status, saved);
        };
        const auto sleeping = paint(reader::SleepStatus::Sleeping, &underlay);
        const auto charging = paint(reader::SleepStatus::Charging);
        const auto charged =
                reader::sleepDesignImage(backdrop, shot, 100, reader::SleepStatus::Charged);
        const auto poweredOff = paint(reader::SleepStatus::PoweredOff);
        QVERIFY(sleeping != backdrop);
        QVERIFY(sleeping != charging);
        QVERIFY(sleeping != poweredOff);
        const auto areas = reader::sleepStatusAreas(size, shot);
        QVERIFY(!areas.isEmpty());
        // Night's battery line is empty while asleep. Its saved background
        // includes the stars, ready for the next charging update.
        if (design == sleep::Design::Night) {
            QVERIFY(!underlay.isEmpty());
            QCOMPARE(underlay.first(), sleeping.copy(areas.first()));
            auto withoutUnderlay = sleeping;
            reader::repaintSleepStatus(withoutUnderlay, {}, shot, 67,
                                       reader::SleepStatus::Charging);
            QCOMPARE(withoutUnderlay, charging);
        }
        QRegion region;
        for (const auto &area : areas) {
            QVERIFY(QRect(QPoint(), size).contains(area));
            region += area;
        }
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x)
                if (!region.contains(QPoint(x, y)) && charging.pixel(x, y) != sleeping.pixel(x, y))
                    QFAIL(qPrintable(QString("%1 changed %2,%3 outside its status")
                                             .arg(sleep::value(design))
                                             .arg(x)
                                             .arg(y)));
        auto repainted = sleeping;
        const auto refreshed = reader::repaintSleepStatus(repainted, underlay, shot, 67,
                                                          reader::SleepStatus::Charging);
        QVERIFY(!refreshed.isEmpty());
        QVERIFY(region.boundingRect() == refreshed);
        QCOMPARE(repainted, charging);
        reader::repaintSleepStatus(repainted, underlay, shot, 100, reader::SleepStatus::Charged);
        QCOMPARE(repainted, charged);
        reader::repaintSleepStatus(repainted, underlay, shot, 67, reader::SleepStatus::Sleeping);
        QCOMPARE(repainted, sleeping);
        // Night shows the reader's own greeting while asleep, if one is set.
        QImage greeted;
        if (design == sleep::Design::Night) {
            auto custom = shot;
            custom.details.greeting = "Sweet dreams";
            greeted = reader::sleepDesignImage(backdrop, custom, 67, reader::SleepStatus::Sleeping);
            QVERIFY(greeted != sleeping);
            QCOMPARE(reader::sleepDesignImage(backdrop, custom, 67, reader::SleepStatus::Charging),
                     charging);
        }
        const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            const auto name =
                    QString(longMetadata ? "%1/design-long-%2-%3-%4" : "%1/design-%2-%3-%4")
                            .arg(capture, sleep::value(design))
                            .arg(dark ? "dark" : "light")
                            .arg(size.width() > size.height() ? "landscape" : "portrait");
            QVERIFY(sleeping.save(name + "-sleeping.png"));
            QVERIFY(charging.save(name + "-charging.png"));
            QVERIFY(poweredOff.save(name + "-powered-off.png"));
            if (!greeted.isNull())
                QVERIFY(greeted.save(name + "-greeting.png"));
        }
    }
    ui::setDensity(previous);
}

void ReaderLifecycleTests::sleepMetadataStaysInsideItsLayout_data()
{
    QTest::addColumn<int>("designIndex");
    QTest::addColumn<QString>("metadata");
    for (const auto design : { sleep::Design::Caption, sleep::Design::Widgets, sleep::Design::Ring,
                               sleep::Design::Letter }) {
        QTest::newRow(qPrintable(sleep::value(design) + "-words"))
                << int(design) << QString("A very long book and chapter title ").repeated(80);
        QTest::newRow(qPrintable(sleep::value(design) + "-unbroken"))
                << int(design) << (QString(500, QLatin1Char('W')) + " another word");
        QTest::newRow(qPrintable(sleep::value(design) + "-unicode"))
                << int(design)
                << QString::fromUtf8("書名 العربية é 👩🏽‍🚀 ").repeated(100);
        QTest::newRow(qPrintable(sleep::value(design) + "-whitespace"))
                << int(design) << QString("Title\n\tSubtitle\rChapter ").repeated(100);
        QTest::newRow(qPrintable(sleep::value(design) + "-markup"))
                << int(design) << QString("<b>Literal & title %2 %3</b> ").repeated(100);
        QTest::newRow(qPrintable(sleep::value(design) + "-huge"))
                << int(design) << QString(100000, QLatin1Char('W'));
    }
}

void ReaderLifecycleTests::sleepMetadataStaysInsideItsLayout()
{
    QFETCH(int, designIndex);
    QFETCH(QString, metadata);
    const auto design = sleep::Design(designIndex);
    for (const QSize size : { QSize(1072, 1448), QSize(1448, 1072) }) {
        const QSizeF frame = QSizeF(1072, 1448).scaled(size, Qt::KeepAspectRatio);
        const qreal x = (size.width() - frame.width()) / 2;
        const qreal y = (size.height() - frame.height()) / 2;
        QRect allowed;
        switch (design) {
        case sleep::Design::Caption:
            allowed = QRectF(x, y + frame.height() * .54, frame.width(), frame.height() * .46)
                              .toAlignedRect();
            break;
        case sleep::Design::Widgets:
            allowed = QRectF(x, y + frame.height() * .24, frame.width(), frame.height() * .70)
                              .toAlignedRect();
            break;
        case sleep::Design::Ring:
            allowed = QRectF(x + frame.width() * .28, y + frame.height() * .52, frame.width() * .44,
                             frame.height() * .10)
                              .toAlignedRect();
            break;
        default:
            allowed = QRectF(x, y + frame.height() * .20, frame.width(), frame.height() * .54)
                              .toAlignedRect();
            break;
        }
        for (bool dark : { false, true }) {
            sleep::Snapshot shot;
            shot.design = design;
            shot.dark = dark;
            shot.dimPage = false;
            shot.percent = 42;
            // Compare two titled layouts. An absent title intentionally
            // centres Ring's percentage instead of reserving its title area.
            shot.details.title = "Title";
            shot.details.chapter = "Chapter";
            shot.details.author = "Author";
            shot.details.left = "3 h 37 min";
            QImage backdrop(size, QImage::Format_RGB32);
            backdrop.fill(Qt::black);
            const auto reference =
                    reader::sleepDesignImage(backdrop, shot, 67, reader::SleepStatus::Charging);
            shot.details.title = metadata;
            shot.details.chapter = metadata;
            shot.details.author = metadata;
            const auto actual =
                    reader::sleepDesignImage(backdrop, shot, 67, reader::SleepStatus::Charging);
            QVERIFY(actual != reference);
            const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
            if (!capture.isEmpty()) {
                QVERIFY(QDir().mkpath(capture));
                QVERIFY(actual.save(QString("%1/long-%2-%3-%4-%5.png")
                                            .arg(capture, sleep::value(design),
                                                 QString::fromLatin1(QTest::currentDataTag()))
                                            .arg(dark ? "dark" : "light")
                                            .arg(size.width())));
            }
            for (int row = 0; row < size.height(); ++row)
                for (int col = 0; col < size.width(); ++col)
                    if (!allowed.contains(col, row)
                        && actual.pixel(col, row) != reference.pixel(col, row))
                        QFAIL(qPrintable(QString("Metadata overwrote reserved content at %1,%2")
                                                 .arg(col)
                                                 .arg(row)));
        }
    }
}

void ReaderLifecycleTests::sleepTitlesRenderVietnamese()
{
    const auto title = QString::fromUtf8("Đất nước");
    const auto marked = title + QChar(0x200e); // Left-to-right mark in book metadata.
    QCOMPARE(ui::brandFontForText(48, title).family(), QStringLiteral("Libron"));
    QCOMPARE(ui::brandFontForText(48, marked).family(), QStringLiteral("Libron"));
    QCOMPARE(ui::brandFontForText(48, "Book").family(), ui::brandFont(48).family());
    QImage backdrop(1072, 1448, QImage::Format_RGB32);
    backdrop.fill(Qt::black);
    for (auto design : { sleep::Design::Caption, sleep::Design::Widgets }) {
        sleep::Snapshot shot;
        shot.design = design;
        const auto render = [&](const QString &value) {
            shot.details.title = value;
            return reader::sleepDesignImage(backdrop, shot, 67, reader::SleepStatus::Sleeping);
        };
        const auto composed = render(title);
        const auto capture = qEnvironmentVariable("KOBALT_SLEEP_TILE_CAPTURE_ROOT");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            QVERIFY(composed.save(capture + "/vietnamese-" + sleep::value(design) + ".png"));
        }
        QCOMPARE(render(marked), composed);
        QCOMPARE(render(title.normalized(QString::NormalizationForm_D)), composed);
        QVERIFY(render(QString::fromUtf8("Đắt nước")) != composed);
    }
}

void ReaderLifecycleTests::sleepLetterPreservesLiteralPlaceholders()
{
    sleep::Snapshot shot;
    shot.design = sleep::Design::Letter;
    shot.percent = 42;
    shot.dimPage = false;
    QImage backdrop(1072, 1448, QImage::Format_RGB32);
    backdrop.fill(Qt::white);
    const auto empty = reader::sleepDesignImage(backdrop, shot, 67, reader::SleepStatus::Sleeping);
    shot.details.title = "%3";
    const auto literal =
            reader::sleepDesignImage(backdrop, shot, 67, reader::SleepStatus::Sleeping);
    QVERIFY2(literal != empty,
             "A title containing %3 must not disappear as a template placeholder");
}

// The reader hands off its portrait direction without changing its reading layout.
void ReaderLifecycleTests::sleepHandoffKeepsPortraitDirection_data()
{
    QTest::addColumn<int>("readingOrientation");
    QTest::addColumn<bool>("privateBook");
    QTest::addColumn<bool>("followReading");
    for (auto orientation : { Qt::PortraitOrientation, Qt::InvertedPortraitOrientation,
                              Qt::LandscapeOrientation, Qt::InvertedLandscapeOrientation }) {
        for (bool privateBook : { false, true }) {
            for (bool followReading : { false, true }) {
                QTest::newRow(qPrintable(QString("%1-private-%2-follow-%3")
                                                 .arg(int(orientation))
                                                 .arg(privateBook)
                                                 .arg(followReading)))
                        << int(orientation) << privateBook << followReading;
            }
        }
    }
}

void ReaderLifecycleTests::sleepHandoffKeepsPortraitDirection()
{
    QFETCH(int, readingOrientation);
    QFETCH(bool, privateBook);
    QFETCH(bool, followReading);
    auto *screen = QGuiApplication::primaryScreen();
    const auto original = screen->orientation();
    const auto turn = [screen](Qt::ScreenOrientation value) {
        QWindowSystemInterface::handleScreenOrientationChange(screen, value);
        QWindowSystemInterface::flushWindowSystemEvents();
    };
    const auto restore = qScopeGuard([&] { turn(original); });
    turn(Qt::ScreenOrientation(readingOrientation));
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(
            paths.preferences(),
            { { sleep::designKey, "letter" }, { sleep::followOrientationKey, followReading } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const bool landscape = readingOrientation == Qt::LandscapeOrientation
            || readingOrientation == Qt::InvertedLandscapeOrientation;
    host.open(fixture(), landscape ? QSize(1448, 1072) : QSize(1072, 1448));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    const auto readingSize = page->size();
    QCOMPARE(readingSize.width() > readingSize.height(), landscape);
    const auto readingPage = host.session()->page();
    host.book()->setHideBookOnSleepScreen(privateBook);
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    const auto expectedOrientation = followReading ? Qt::ScreenOrientation(readingOrientation)
            : readingOrientation == Qt::InvertedPortraitOrientation
            ? Qt::InvertedPortraitOrientation
            : Qt::PortraitOrientation;
    QCOMPARE(state->orientation, expectedOrientation);
    QCOMPARE(state->image.size(),
             landscape && !followReading ? readingSize.transposed() : readingSize);
    turn(Qt::PortraitOrientation);
    QCOMPARE(host.window()->powerScreenSnapshot().orientation, expectedOrientation);
    turn(Qt::ScreenOrientation(readingOrientation));
    host.window()->wakeReader();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QCOMPARE(page->size(), readingSize);
    QCOMPARE(host.session()->page(), readingPage);
}

void ReaderLifecycleTests::sleepClassifiesReaderOverlay()
{
    QVERIFY(sleep::needsImageCleanup({}, false));
    QImage frame(240, 320, QImage::Format_RGB32);
    for (bool dark : { false, true }) {
        frame.fill(dark ? Qt::black : Qt::white);
        QPainter p(&frame);
        p.setPen(dark ? Qt::white : Qt::black);
        for (int y = 15; y < frame.height(); y += 16)
            p.drawText(5, y, QStringLiteral("An ordinary page of text."));
        p.end();
        QVERIFY(!sleep::needsImageCleanup(frame, false));
        QVERIFY(!sleep::needsImageCleanup(frame, true));
    }
    frame.fill(Qt::white);
    QPainter p(&frame);
    p.fillRect(0, 0, 60, 80, Qt::red);
    p.end();
    QVERIFY(sleep::needsImageCleanup(frame, true));
    QVERIFY(!sleep::needsImageCleanup(frame, false));
    QPainter photo(&frame);
    QLinearGradient tones(0, 0, 120, 160);
    tones.setColorAt(0, Qt::black);
    tones.setColorAt(1, Qt::white);
    photo.fillRect(0, 0, 120, 160, tones);
    photo.end();
    QVERIFY(sleep::needsImageCleanup(frame, false));
}

void ReaderLifecycleTests::sleepRefreshUsesDisplayedContent()
{
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(), { { sleep::designKey, "letter" } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.colorDisplay = [] { return true; };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *viewer = static_cast<ImageViewer *>(host.window()->findChild<QWidget *>("imageViewer"));
    QVERIFY(page && viewer);
    auto content = PageContent{};
    content.images.known = content.colours.known = true;
    content.textOnly = true;
    setPageContent(page->image, content);
    page->refreshContent();
    QVERIFY(!page->needsImageCleanup(true));
    const auto handoff = [&](bool clean, bool externalScreenVisible = false) {
        const int before = state->presented;
        host.window()->sleepReader(externalScreenVisible);
        host.window()->sleepViewReady();
        QCOMPARE(state->presented, before + 1);
        QCOMPARE(state->clean, clean);
        QVERIFY(!kobalt::platform::handoffRefresh(host.window()).sleepCleanPending);
        host.window()->wakeReader();
        QTRY_VERIFY(host.window()->readyForPresentation());
    };
    handoff(false);
    handoff(true, true);
    content.textOnly = false;
    content.images.rectangles = { page->image.rect() };
    setPageContent(page->image, content);
    page->refreshContent();
    QVERIFY(page->needsImageCleanup(false));
    // A queued text frame has not replaced the illustration yet.
    content.images.rectangles.clear();
    content.textOnly = true;
    setPageContent(page->image, content);
    handoff(true);
    setPageContent(page->image, content);
    page->refreshContent();
    page->setSavedHighlights({ { { QRect(20, 20, 80, 20) }, QStringLiteral("yellow") } });
    QVERIFY(page->needsImageCleanup(true));
    QVERIFY(!page->needsImageCleanup(false));
    page->setSavedHighlights({});
    viewer->open();
    viewer->setImage(page->image);
    handoff(true);
    QVERIFY(!viewer->isVisible());
}

void ReaderLifecycleTests::sleepBackdropsUsePortrait()
{
    for (const auto mode :
         { sleep::Mode::Cover, sleep::Mode::Page, sleep::Mode::Overlay, sleep::Mode::Plain }) {
        sleep::Snapshot shot;
        shot.mode = mode;
        shot.orientation = Qt::LandscapeOrientation;
        shot.image = QImage(1448, 1072, QImage::Format_RGB32);
        shot.image.fill(Qt::red);
        shot.coverArea = QRect(400, 0, 648, 1072);
        const auto original = shot.image;
        reader::portraitSleepSnapshot(shot);
        QCOMPARE(shot.orientation, Qt::PortraitOrientation);
        QCOMPARE(shot.image.size(), QSize(1072, 1448));
        QCOMPARE(original.size(), QSize(1448, 1072));
        QCOMPARE(shot.image.pixelColor(536, 724),
                 mode == sleep::Mode::Plain ? QColor(Qt::white) : QColor(Qt::red));
        if (mode == sleep::Mode::Page || mode == sleep::Mode::Overlay)
            QCOMPARE(shot.image.pixelColor(0, 0), QColor(Qt::white));
        const auto portrait = shot.image;
        reader::portraitSleepSnapshot(shot);
        QCOMPARE(shot.image, portrait);
    }

    // With no wallpaper, the preview gets the original landscape page while
    // the sleep screen dims the page after fitting it into portrait.
    QImage page(1448, 1072, QImage::Format_RGB32);
    page.fill(Qt::gray);
    for (bool dark : { false, true }) {
        sleep::Snapshot shot;
        shot.mode = sleep::Mode::Wallpaper;
        shot.design = sleep::Design::Cover;
        shot.dark = dark;
        shot.dimPage = false;
        QImage preview(page.size().transposed(), QImage::Format_RGB32);
        preview.fill(Qt::red);
        QPainter painter(&preview);
        reader::paintSleepPreview(painter, QRectF(preview.rect()), preview.size(), {}, page, {},
                                  shot);
        painter.end();

        shot.image = page;
        shot.dimPage = true;
        reader::portraitSleepSnapshot(shot);
        QCOMPARE(preview,
                 reader::sleepDesignImage(shot.image, shot, -1, reader::SleepStatus::Sleeping));
    }

    for (auto mode : { sleep::Mode::Cover, sleep::Mode::Overlay }) {
        sleep::Snapshot shot;
        shot.mode = mode;
        shot.design = mode == sleep::Mode::Cover ? sleep::Design::Cover : sleep::Design::Overlay;
        shot.tile = sleep::Tile::None;
        shot.dark = false;
        shot.dimPage = false;
        QImage overlay;
        if (mode == sleep::Mode::Overlay) {
            overlay = QImage(536, 724, QImage::Format_ARGB32);
            overlay.fill(Qt::transparent);
            QPainter logo(&overlay);
            logo.fillRect(236, 64, 64, 32, Qt::black);
        }
        QImage preview(page.size().transposed(), QImage::Format_RGB32);
        preview.fill(Qt::red);
        QPainter painter(&preview);
        reader::paintSleepPreview(painter, QRectF(preview.rect()), preview.size(), {}, page,
                                  overlay, shot);
        painter.end();

        // Mirror SleepController::backdrop before capture converts to portrait.
        shot.image = page;
        shot.dimPage = overlay.isNull();
        if (!overlay.isNull()) {
            reader::dimSleepPage(shot.image, false);
            sleep::drawOverlay(shot.image, overlay);
        }
        reader::portraitSleepSnapshot(shot);
        const auto actual =
                reader::sleepDesignImage(shot.image, shot, -1, reader::SleepStatus::Sleeping);
        QCOMPARE(preview.pixel(536, 160), actual.pixel(536, 160));
        if (mode == sleep::Mode::Overlay) {
            // The center of the logo lies inside the fitted page.
            QCOMPARE(qGray(actual.pixel(536, 414)), 0);
            QCOMPARE(preview.pixel(536, 414), actual.pixel(536, 414));
        }
    }
}

void ReaderLifecycleTests::sleepSnapshotMatchesTheDisplayedPage_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void ReaderLifecycleTests::sleepSnapshotMatchesTheDisplayedPage()
{
    QFETCH(bool, dark);
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(), { { "dark_mode", dark } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    page->bookmarked = true;
    page->refreshContent();
    page->mark({ QRect(30, 40, 120, 25) });
    page->revealLinks({ QRect(60, 100, 180, 30) });
    const auto displayed = page->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const auto snapshot = page->snapshot();
    QCOMPARE(snapshot, displayed);
    QCOMPARE(page->snapshot(), snapshot);
}

void ReaderLifecycleTests::sleepSnapshotReplacesEachClockWithoutChangingTheReadingPage_data()
{
    QTest::addColumn<int>("ppi");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("slot");
    for (int ppi : { 212, 300 })
        for (bool dark : { false, true })
            for (int slot = 0; slot < headerfooter::slotCount; ++slot)
                QTest::newRow(qPrintable(QString("%1-%2-%3").arg(ppi).arg(dark).arg(slot)))
                        << ppi << dark << slot;
}

void ReaderLifecycleTests::sleepSnapshotReplacesEachClockWithoutChangingTheReadingPage()
{
    QFETCH(int, ppi);
    QFETCH(bool, dark);
    QFETCH(int, slot);

    struct RestoreDensity
    {
        int value = ui::density();

        ~RestoreDensity() { ui::setDensity(value); }
    } restore;

    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    page.resize(800, 1100);
    auto palette = page.palette();
    palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    page.setPalette(palette);
    page.setFont(ui::chromeFont(24));
    page.chrome.slotFields.fill(headerfooter::Field::Nothing);
    page.chrome.slotFields[slot] = headerfooter::Field::Time;
    const int other = headerfooter::footerSlot(slot) ? 1 : 4;
    page.chrome.slotFields[other] = headerfooter::Field::BookPage;
    page.slotContents[other].text = "3 / 12";
    page.slotContents[slot].text = "09:00";
    page.image = QImage(page.width(), page.height() - page.topHeight() - page.bottomHeight(),
                        QImage::Format_RGB32);
    page.image.fill(Qt::gray);
    page.refreshContent();
    const auto reading = page.snapshot();
    const auto sleeping = page.snapshot(true);
    QVERIFY(sleeping != reading);
    QCOMPARE(page.snapshot(), reading);
    QCOMPARE(page.slotContents[slot].text, QString("09:00"));
    const QRect body(0, page.topHeight(), page.width(), page.image.height());
    QCOMPARE(sleeping.copy(body), reading.copy(body));
    const QRect otherStrip = headerfooter::footerSlot(slot)
            ? QRect(0, 0, page.width(), page.topHeight())
            : QRect(0, page.height() - page.bottomHeight(), page.width(), page.bottomHeight());
    QCOMPARE(sleeping.copy(otherStrip), reading.copy(otherStrip));
    page.slotContents[slot].text = "23:59";
    page.refreshContent();
    QCOMPARE(page.snapshot(true), sleeping);
    QVERIFY(page.snapshot() != reading);
    page.chrome.slotFields[slot] = headerfooter::Field::BookTitle;
    page.slotContents[slot] = {};
    page.refreshContent();
    const auto blank = page.snapshot();
    QVERIFY(sleeping != blank);
    QCOMPARE(page.snapshot(true), blank);
}
