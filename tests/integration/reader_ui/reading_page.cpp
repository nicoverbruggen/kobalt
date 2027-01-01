#include <QPushButton>
#include "reader_ui.h"
#include "platform/api/reader_refresh.h"
#include "app/reader/settings/controls/slot_map.h"
#include "app/reader/views/reading_page.h"
#include "hosts/android/boox_frame_queue.h"
#include "hosts/android/boox_refresh.h"
#include "reading/header_footer.h"
#include "support/strings.h"
#include "tests/support/paint_regions.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QDir>
#include <QPainter>
#include <QScopeGuard>
#include <QTest>
#include <QtMath>

using namespace kobalt;
using test::PaintRegions;

// Only an isolated count correction can wait for the next strip redraw.
void ReaderUiTests::chapterCountRepaint()
{
    ReadingPage page(nullptr, [] { });
    page.resize(900, 1200);
    page.setFont(ui::headerFooterFont());
    page.chrome = headerfooter::presetLayout(headerfooter::Preset::Default);
    page.image = QImage(page.size(), QImage::Format_RGB32);
    page.image.fill(Qt::white);
    auto &count = page.slotContents[3].text;
    count = QStringLiteral("32");
    page.refreshContent();
    const auto estimate = page.footerImage();
    QVERIFY(!estimate.isNull());
    count = QStringLiteral("19");
    page.deferChapterCount = true;
    page.refreshContent();
    QCOMPARE(page.footerImage(), estimate);
    QCOMPARE(count, QStringLiteral("19"));
    page.refreshStrips();
    const auto exact = page.footerImage();
    QVERIFY(exact != estimate);
    count = QStringLiteral("18");
    page.slotContents[5].text = QStringLiteral("11%");
    page.deferChapterCount = true;
    page.refreshContent();
    QVERIFY(page.footerImage() != exact);
    const auto both = page.footerImage();
    page.refreshStrips();
    QCOMPARE(page.footerImage(), both);
}

void ReaderUiTests::pagePaintsPaperAroundBody_data()
{
    variants();
}

void ReaderUiTests::pagePaintsPaperAroundBody()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    page.resize(400, 600);
    page.slotContents[0].text = "09:00";
    page.slotContents[4].text = "2 / 10";
    page.refreshContent();
    const auto paper = ui::themeColors(dark).paper;
    const int top = page.topHeight(), bottom = page.bottomHeight();
    QVERIFY(top > 0 && bottom > 0);
    const QSize body(page.width(), page.height() - top - bottom);
    const ReaderRefreshPage &refreshPage = page;
    QVERIFY(refreshPage.bodyImage().isNull());
    const auto blank = page.snapshot();
    const auto sleeping = page.snapshot(true);
    QCOMPARE(blank.pixelColor(0, top), paper);
    QCOMPARE(sleeping.pixelColor(0, top), paper);

    const auto checkBody = [&](QImage image) {
        page.image = image;
        page.refreshContent();
        const auto captured = refreshPage.bodyImage();
        QCOMPARE(captured, image);
        QCOMPARE(captured.cacheKey(), image.cacheKey());
        QCOMPARE(refreshPage.imageKey(), image.cacheKey());
        for (const bool sleep : { false, true }) {
            // The old paint order put opaque paper under the body. The
            // empty page supplies the same header and footer for each case.
            auto expected = sleep ? sleeping : blank;
            QPainter painter(&expected);
            painter.drawImage(0, top, image);
            painter.end();
            QCOMPARE(page.snapshot(sleep), expected);
        }
    };
    for (const auto format : { QImage::Format_RGB32, QImage::Format_RGBX8888 }) {
        QImage image(body, format);
        image.fill(QColor(137, 85, 63));
        checkBody(image);
    }
    QImage shortBody(body - QSize(3, 5), QImage::Format_RGB32);
    shortBody.fill(Qt::red);
    checkBody(shortBody);
    QImage translucent(body, QImage::Format_ARGB32_Premultiplied);
    translucent.fill(QColor(23, 120, 180, 104));
    checkBody(translucent);
    QImage retina(body, QImage::Format_RGB32);
    retina.fill(Qt::blue);
    retina.setDevicePixelRatio(2);
    checkBody(retina);

    QImage opaque(body, QImage::Format_RGB32);
    opaque.fill(Qt::green);
    checkBody(opaque);
    // Keep a sentinel outside a clipped, mirrored widget render. The
    // clip crosses both strips and the body.
    QImage actual(page.size() + QSize(14, 16), QImage::Format_RGB32);
    actual.fill(Qt::magenta);
    auto expected = actual;
    const auto prepare = [&](QPainter &painter) {
        painter.translate(page.width() + 7, 8);
        painter.scale(-1, 1);
        painter.setClipRect(23, 3, page.width() / 2, page.height() - 6);
    };
    {
        QPainter painter(&expected);
        prepare(painter);
        painter.drawImage(0, 0, page.snapshot());
    }
    {
        QPainter painter(&actual);
        prepare(painter);
        page.render(&painter);
    }
    QCOMPARE(actual, expected);

    page.reflowLayout.margins = QMargins(22, 25, 22, 25);
    page.setViewportTransition(true);
    const auto transition = page.snapshot();
    QCOMPARE(transition.pixelColor(0, top), paper);
    QVERIFY(transition.copy(0, top, body.width(), body.height())
            != blank.copy(0, top, body.width(), body.height()));
    page.image = {};
    page.refreshContent();
    QCOMPARE(page.snapshot(), transition);
}

// Checks that strip changes leave the reading body unpainted, strip captures match full-page crops and a rejected BOOX frame retries unchanged.
void ReaderUiTests::readingStripChangesLeaveBodyUnpainted_data()
{
    variants();
}

void ReaderUiTests::readingStripChangesLeaveBodyUnpainted()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    page.setFont(ui::headerFooterFont());
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    auto colors = page.palette();
    colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    page.setPalette(colors);
    page.resize(400, 600);
    page.image = QImage(400, 480, QImage::Format_RGB32);
    page.image.fill(Qt::white);
    page.slotContents[0].text = "09:04";
    page.slotContents[3].text = "24 left";
    page.slotContents[5].text = "11.4%";
    page.refreshContent();
    page.show();
    QCoreApplication::processEvents();
    PaintRegions paints;
    page.installEventFilter(&paints);
    // Jost draws 4 and 5 at different ink widths, but they must occupy one cell.
    for (const auto &change :
         { qMakePair(0, QStringLiteral("09:05")), qMakePair(3, QStringLiteral("25 left")),
           qMakePair(5, QStringLiteral("11.5%")) }) {
        const bool footer = headerfooter::footerSlot(change.first);
        const int pixels = footer ? page.footerTextPixels() : page.headerTextPixels();
        const auto font = ui::headerFooterFont(pixels);
        const auto advance = [&font](const QString &text) {
            return ui::interfaceTextWidth(text, font, ui::TextDigits::Tabular);
        };
        const int digit = advance(QStringLiteral("4"));
        QCOMPARE(digit, advance(QStringLiteral("5")));
        QCOMPARE(advance(page.slotContents[change.first].text), advance(change.second));
        paints.painted = {};
        page.slotContents[change.first].text = change.second;
        page.refreshContent();
        QCoreApplication::processEvents();
        QVERIFY(!paints.painted.isEmpty());
        QVERIFY(paints.painted.boundingRect().width() <= digit);
        QVERIFY(!paints.painted.intersects(
                QRect(0, page.topHeight(), page.width(),
                      page.height() - page.topHeight() - page.bottomHeight())));
    }
    QVERIFY(!platform::isPageTurnRefresh(&page));
    paints.painted = {};
    page.refreshContent();
    QCoreApplication::processEvents();
    QVERIFY(paints.painted.isEmpty());
    for (const auto size : { QSize(400, 600), QSize(600, 400) }) {
        page.resize(size);
        for (const auto &stripSize : { QStringLiteral("small"), QStringLiteral("large") }) {
            page.chrome.headerSize = page.chrome.footerSize = headerfooter::legacySize(stripSize);
            for (const bool bookmarked : { false, true }) {
                page.bookmarked = bookmarked;
                page.refreshContent();
                const auto frame = page.snapshot();
                QCOMPARE(page.stripSnapshot(false),
                         frame.copy(0, 0, page.width(), page.topHeight()));
                QCOMPARE(page.stripSnapshot(true),
                         frame.copy(0, page.height() - page.bottomHeight(), page.width(),
                                    page.bottomHeight()));
            }
        }
    }
    android::BooxRefreshPolicy policy;
    const auto damage = QRegion(page.rect());
    QVERIFY(policy.prepare(&page, &page, &page, damage, [](const auto &) { return true; }));
    page.slotContents[0].text = "10:01";
    page.image = page.image.copy();
    page.refreshContent(true);
    page.setProperty("boox_text_frame", true);
    android::RefreshFrame rejected;
    QVERIFY(!policy.prepare(&page, &page, &page, damage, [&](const auto &frame) {
        rejected = frame;
        return false;
    }));
    QVERIFY(page.property("boox_text_frame").toBool());
    android::RefreshFrame accepted;
    QVERIFY(policy.prepare(&page, &page, &page, damage, [&](const auto &frame) {
        accepted = frame;
        return true;
    }));
    QCOMPARE(accepted.screenPixels, rejected.screenPixels);
    QCOMPARE(accepted.textPixels, rejected.textPixels);
    QVERIFY(!accepted.textPixels.isEmpty());

    // Strong applies to the changed body even on a turn away from an image.
    const auto body = accepted.textPixels;
    page.slotContents[0].text = "10:02";
    page.image = QImage(page.width(), page.height() - page.topHeight() - page.bottomHeight(),
                        QImage::Format_RGB32);
    page.image.fill(Qt::black);
    page.refreshContent(true, false, PageTurnRefreshStrength::Strong);
    page.refreshContent(); // The reader's follow-up can precede the canvas paint.
    page.setProperty("boox_text_frame", false);
    QVERIFY(!policy.prepare(&page, &page, &page, damage, [&](const auto &frame) {
        rejected = frame;
        return false;
    }));
    QCOMPARE(rejected.strongPixels, body);
    QVERIFY(policy.prepare(&page, &page, &page, damage, [&](const auto &frame) {
        accepted = frame;
        return true;
    }));
    QVERIFY(!accepted.clean);
    QVERIFY(accepted.textPixels.isEmpty());
    QCOMPARE(accepted.strongPixels, body);
    const auto strips = accepted.screenPixels - body;
    QVERIFY(!strips.isEmpty());

    const QRect mark(18, 18, 12, 12);
    page.mark({ mark });
    android::RefreshFrame uiFrame;
    QVERIFY(policy.prepare(&page, &page, &page, mark.translated(0, page.topHeight()),
                           [&](const auto &frame) {
                               uiFrame = frame;
                               return true;
                           }));
    QVERIFY(uiFrame.strongPixels.isEmpty());
    QVERIFY(uiFrame.textPixels.isEmpty());
    page.mark({});

    // Retrying a rejected strong update keeps GC separate from the strip update.
    android::BooxFrameQueue queue;
    QVERIFY(!queue.prepare(accepted, [](const auto &) { return false; }));
    QVector<android::RefreshFrame> submitted;
    auto submit = [&](const auto &frame) {
        submitted.append(frame);
        return true;
    };
    for (int index = 0; index <= strips.rectCount() && queue.pending(); ++index)
        QVERIFY(queue.present(submit));
    QVERIFY(!queue.pending());
    QVERIFY(submitted.size() > 1);
    QCOMPARE(submitted.first().strongPixels, body);
    QCOMPARE(submitted.first().screenPixels, body);
    QVERIFY(!submitted.first().clean);
    QRegion submittedStrips;
    for (int index = 1; index < submitted.size(); ++index) {
        const auto &frame = submitted[index];
        QVERIFY(frame.strongPixels.isEmpty());
        QVERIFY(!frame.clean);
        submittedStrips += frame.screenPixels;
    }
    QCOMPARE(submittedStrips, strips);

    // Only the replacement toolbar owns the refresh decision during a rebuild.
    QWidget previousControls(&page);
    previousControls.setObjectName("readingMenuControlsTop");
    page.setRefreshControls(&previousControls);
    QVERIFY(page.isRefreshToolbar(&previousControls));
    previousControls.show();
    QWidget controls(&page);
    controls.hide();
    page.setRefreshControls(&controls);
    QVERIFY(!page.isRefreshToolbar(&previousControls));
    QVERIFY(page.isRefreshToolbar(&controls));

    // A canvas paint can be larger than a changed part of the body on a text turn.
    const QPoint pixel(70, 70);
    page.image.setPixelColor(pixel, Qt::white);
    page.refreshContent(true, false, PageTurnRefreshStrength::Strong);
    page.setProperty("boox_text_frame", true);
    QVERIFY(policy.prepare(&page, &page, &page, damage, [&](const auto &frame) {
        accepted = frame;
        return true;
    }));
    QCOMPARE(accepted.strongPixels,
             QRegion(QRect(body.boundingRect().topLeft() + pixel, QSize(1, 1))));
    QVERIFY(accepted.textPixels.isEmpty());

    accepted.clean = true;
    submitted.clear();
    QVERIFY(queue.prepare(accepted, submit));
    QCOMPARE(submitted.size(), 1);
    QVERIFY(submitted.first().clean);
    QVERIFY(submitted.first().strongPixels.isEmpty());
    QVERIFY(!queue.pending());

    // Opening the controls before a Strong text turn paints uses the UI waveform.
    page.image.setPixelColor(pixel + QPoint(1, 0), Qt::white);
    page.refreshContent(true, false, PageTurnRefreshStrength::Strong);
    page.setProperty("boox_text_frame", true);
    controls.show();
    QVERIFY(policy.prepare(&page, &page, &page, damage, [&](const auto &frame) {
        accepted = frame;
        return true;
    }));
    QVERIFY(accepted.strongPixels.isEmpty());
    QVERIFY(accepted.textPixels.isEmpty());
    QVERIFY(page.pendingStrongPageTurnDamage().isEmpty());
    controls.hide();

    page.chrome.slotFields.fill(headerfooter::Field::Nothing);
    for (const bool progress : { true, false }) {
        page.chrome.progressBar = progress;
        page.refreshContent();
        QVERIFY(page.stripSnapshot(false).isNull());
        if (progress)
            QCOMPARE(page.stripSnapshot(true),
                     page.snapshot().copy(0, page.height() - page.bottomHeight(), page.width(),
                                          page.bottomHeight()));
        else
            QVERIFY(page.stripSnapshot(true).isNull());
    }
}

// The page and the slot preview keep independent strip sizes at every interface text size.
void ReaderUiTests::stripSizesIgnoreInterfaceText()
{
    using namespace headerfooter;
    const auto restore = qScopeGuard([ppi = ui::density(), percent = ui::interfaceTextSize()] {
        ui::setDensity(ppi);
        ui::setInterfaceTextSize(percent);
    });
    for (int ppi : { 300, 212 }) {
        ui::setDensity(ppi);
        ui::setInterfaceTextSize(100);
        ReadingPage page(nullptr, [] { });
        // Empty slots show an interface label that follows the interface text size.
        for (int slot = 0; slot < headerfooter::slotCount; ++slot)
            page.slotContents[slot].text = headerfooter::footerSlot(slot) ? "42%" : "09:04";
        reader::SlotMap preview(nullptr);
        preview.resize(ui::px(900), preview.sizeHint().height());
        preview.show();
        for (int size = smallSize; size <= maximumSize; ++size) {
            page.chrome.headerSize = size;
            page.chrome.footerSize = maximumSize + smallSize - size;
            preview.setSlots(page.chrome, page.slotContents);
            const auto sample = preview.grab().toImage();
            for (int percent = 105; percent <= ui::maximumInterfaceTextSize; percent += 5) {
                ui::setInterfaceTextSize(percent);
                QCOMPARE(page.headerTextPixels(), ui::px(page.chrome.headerSize));
                QCOMPARE(page.footerTextPixels(), ui::px(page.chrome.footerSize));
                preview.setSlots(page.chrome, page.slotContents);
                QCOMPARE(preview.grab().toImage(), sample);
            }
            ui::setInterfaceTextSize(100);
        }
    }
}

// Checks that chapter page counts stay complete in every strip slot when a long chapter title must be shortened.
void ReaderUiTests::chapterPageSurvivesLongTitles_data()
{
    variants();
}

void ReaderUiTests::chapterPageSurvivesLongTitles()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const int previousDensity = ui::density();

    struct Restore
    {
        int density;

        ~Restore() { ui::setDensity(density); }
    } restore{ previousDensity };

    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    page.resize(ui::px(500), ui::px(700));
    page.setFont(ui::headerFooterFont());
    page.image = QImage(page.size(), QImage::Format_RGB32);
    page.image.fill(dark ? Qt::black : Qt::white);
    auto palette = page.palette();
    palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    page.setPalette(palette);
    page.chrome.progressBar = false;
    reader::SlotMap preview(nullptr);
    preview.setPalette(palette);
    preview.resize(ui::px(1000), preview.sizeHint().height());
    preview.show();
    headerfooter::Values values;
    values.chapter =
            QStringLiteral("A techjogok munkavállalói jogok: a Para és a tuvlapok ").repeated(4);
    values.chapterPage = 123;
    values.chapterPages = 456;
    for (const auto &size : { QStringLiteral("small"), QStringLiteral("large") }) {
        page.chrome.headerSize = page.chrome.footerSize = headerfooter::legacySize(size);
        for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
            page.chrome.slotFields.fill(headerfooter::Field::Nothing);
            page.slotContents = {};
            page.chrome.slotFields[slot] = headerfooter::Field::ChapterAndPage;
            const auto content =
                    headerfooter::content(headerfooter::Field::ChapterAndPage, values, slot % 2);
            page.slotContents[slot] = content;
            auto font = page.font();
            font.setPixelSize(slot < 3 ? page.headerTextPixels() : page.footerTextPixels());
            const int ribbon = slot < 3
                    ? qRound(page.width() * .036) + ui::metrics::reading::headerTextGap
                    : 0;
            const int room = page.width() - 2 * ui::metrics::reading::headerSide
                    - (slot % 3 == 1           ? 2 * ribbon
                               : slot % 3 == 2 ? ribbon
                                               : 0);
            const int pixels = font.pixelSize();
            const auto fitted = ui::headerFooterText(content, font, room);
            const auto width = [&font](const QString &text) {
                return ui::interfaceTextWidth(text, font, ui::TextDigits::Tabular);
            };
            QVERIFY(fitted.endsWith(content.position));
            QVERIFY(fitted.contains(QChar(0x2026)));
            QVERIFY(width(fitted) <= room);
            const auto ellipsisAndPage = strings::get("reader.chapter_position")
                                                 .arg(QString(QChar(0x2026)), content.position);
            QCOMPARE(ui::headerFooterText(content, font, width(ellipsisAndPage)), ellipsisAndPage);
            QCOMPARE(ui::headerFooterText(content, font, width(content.position)),
                     content.position);
            QCOMPARE(font.pixelSize(), pixels);
            QCOMPARE(ui::headerFooterText(content, font, width(content.text)), content.text);
            page.refreshContent();
            const auto actual = page.snapshot();
            const auto captures = qEnvironmentVariable("KOBALT_CAPTURE_HEADER_FOOTER");
            if (!captures.isEmpty()) {
                QVERIFY(QDir().mkpath(captures));
                const auto band = slot < 3 ? page.headerTextRect() : page.footerTextRect();
                QVERIFY(actual.copy(band).save(captures
                                               + QString("/strip-%1-%2-%3-%4.png")
                                                         .arg(dark ? "dark" : "light")
                                                         .arg(ppi)
                                                         .arg(size)
                                                         .arg(slot)));
            }
            // A plain field with the complete page suffix must produce the same pixels.
            page.slotContents[slot] = {};
            page.slotContents[slot].text = fitted;
            page.refreshContent();
            QCOMPARE(actual, page.snapshot());

            reader::SlotContents contents{};
            contents[slot] = content;
            preview.setSlots(page.chrome, contents);
            auto *cell = preview.cell(slot);
            const int inset = ui::metrics::list::lineInset;
            const int previewRoom = cell->width()
                    - (slot % 3 == 0 ? int(ui::metrics::reading::headerSide) : inset)
                    - (slot % 3 == 2 ? int(ui::metrics::reading::headerSide) : inset);
            const auto previewImage = cell->grab().toImage();
            contents[slot] = {};
            contents[slot].text = ui::headerFooterText(content, font, previewRoom);
            QVERIFY(contents[slot].text.endsWith(content.position));
            preview.setSlots(page.chrome, contents);
            QCOMPARE(previewImage, cell->grab().toImage());
        }
    }
    auto font = ui::headerFooterFont(24);
    for (const auto &title :
         { QStringLiteral("第一章　とても長い章の名前").repeated(20),
           QStringLiteral("A title containing · 9 of 10 · and more text ").repeated(10) }) {
        values.chapter = title;
        const auto content =
                headerfooter::content(headerfooter::Field::ChapterAndPage, values, false);
        const auto fitted = ui::headerFooterText(content, font, ui::px(250));
        QVERIFY(fitted.endsWith(content.position));
        QVERIFY(ui::interfaceTextWidth(fitted, font) <= ui::px(250));
    }
    // When even the position is too wide, keep both numbers and the estimate marker.
    values.title = values.chapter;
    values.pages = values.chapterPages = 3375;
    for (int current : { 999, 1000 }) {
        values.page = values.chapterPage = current;
        for (bool estimate : { true, false }) {
            values.pagesEstimated = values.chapterPagesEstimated = estimate;
            const auto compact = QString::number(current) + (estimate ? "/~3375" : "/3375");
            const int room = ui::interfaceTextWidth(compact, font, ui::TextDigits::Tabular);
            using headerfooter::Field;
            for (auto field : { Field::TitleAndPage, Field::ChapterAndPage, Field::BookPage,
                                Field::ChapterPage }) {
                const auto content = headerfooter::content(field, values, true);
                QCOMPARE(ui::headerFooterText(content, font, room), compact);
                auto narrow = font;
                QCOMPARE(ui::headerFooterText(content, narrow, room * 3 / 4), compact);
                QVERIFY(ui::interfaceTextWidth(compact, narrow, ui::TextDigits::Tabular)
                        <= room * 3 / 4);
            }
        }
    }
}

void ReaderUiTests::centeredPageCounts_data()
{
    QTest::addColumn<bool>("footer");
    QTest::addColumn<bool>("preview");
    QTest::newRow("header") << false << false;
    QTest::newRow("footer") << true << false;
    QTest::newRow("header-preview") << false << true;
    QTest::newRow("footer-preview") << true << true;
}

// Empty sides leave room for the center count even after clearing a margin-aligned field.
void ReaderUiTests::centeredPageCounts()
{
    using namespace headerfooter;
    QFETCH(bool, footer);
    QFETCH(bool, preview);
    const auto restore = qScopeGuard([ppi = ui::density()] { ui::setDensity(ppi); });
    ui::setDensity(300);
    ReadingPage page(nullptr, [] { });
    page.resize(720, 1600);
    page.setFont(ui::headerFooterFont());
    page.stripPageMargin = 180;
    page.bookmarked = true;
    page.reflowLayout.margins = QMargins(180, 0, 180, 0);
    auto &layout = page.chrome;
    layout.headerSize = layout.footerSize = preview ? 36 : 40;
    layout.progressBar = false;
    layout.slotFields.fill(Field::Nothing);
    const int center = footer ? 4 : 1, right = center + 1;
    layout.slotFields[center] = Field::TitleAndPage;
    Values values;
    values.title = QStringLiteral("A very long book title ").repeated(5);
    values.page = 1000;
    values.pages = 3375;
    values.pagesEstimated = true;
    auto &count = page.slotContents[center];
    count = content(Field::TitleAndPage, values, true);
    reader::SlotMap map(nullptr);
    map.resize(page.width(), map.sizeHint().height());
    map.setBodyLayout(page.reflowLayout);
    map.show();
    const auto render = [&] {
        if (preview) {
            map.setSlots(layout, page.slotContents);
            return map.grab().toImage();
        }
        page.refreshContent();
        return page.stripSnapshot(footer);
    };
    const auto reference = render();
    layout.alignToMargin[right] = true;
    const auto aligned = render();
    const auto captures = qEnvironmentVariable("KOBALT_CAPTURE_HEADER_FOOTER");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        QVERIFY(aligned.save(captures + "/center-" + QTest::currentDataTag() + ".png"));
    }
    if (preview) {
        auto *cell = map.cell(center);
        const auto font = ui::headerFooterFont(layout.headerSize);
        const int room = cell->width() - 2 * ui::metrics::list::lineInset;
        QVERIFY(room >= ui::interfaceTextWidth(count.position, font, ui::TextDigits::Tabular));
        for (int slot = center - 1; slot <= right; ++slot) {
            auto *target = map.cell(slot);
            QVERIFY(target->width() >= ui::metrics::chrome::compactCellWidth);
            QCOMPARE(map.childAt(target->geometry().center()), target);
        }
    }
    QCOMPARE(aligned, reference);
    layout.slotFields[right] = Field::Time;
    QCOMPARE(render(), reference);
    // Leave room for the clock and check that even its final digit is visible.
    page.stripPageMargin = 48;
    page.reflowLayout.margins = QMargins(48, 0, 48, 0);
    map.setBodyLayout(page.reflowLayout);
    values.time = "09:04";
    page.slotContents[right] = content(Field::Time, values, false);
    const auto populated = render();
    values.time = "09:05";
    page.slotContents[right] = content(Field::Time, values, false);
    const auto changed = render();
    const QRect side(480, 0, 240, populated.height());
    QVERIFY(changed.copy(side) != populated.copy(side));
    layout.alignToMargin[right] = false;
    QVERIFY(render() != changed);
    layout.slotFields[right] = Field::Nothing;
    page.slotContents[right] = {};
    layout.alignToMargin[right] = true;
    page.stripPageMargin = 180;
    page.reflowLayout.margins = QMargins(180, 0, 180, 0);
    map.setBodyLayout(page.reflowLayout);
    page.resize(1600, 720);
    map.resize(page.width(), map.height());
    QCOMPARE(render().width(), page.width());
    page.resize(720, 1600);
    map.resize(page.width(), map.height());
    QCOMPARE(render(), reference);
    if (preview) {
        layout.headerEnabled = layout.footerEnabled = false;
        render();
        QVERIFY(map.cell(center)->isHidden());
        layout.headerEnabled = layout.footerEnabled = true;
    } else {
        page.setStripTextHidden(true);
        QVERIFY(render() != reference);
        page.setStripTextHidden(false);
    }
    QCOMPARE(render(), reference);

    if (footer || preview)
        return;
    // A live battery change refreshes just the strips. The ribbon must move with them.
    page.stripPageMargin = 48;
    layout.slotFields[right] = Field::BatteryWarning;
    values.battery = 19;
    page.slotContents[right] = content(Field::BatteryWarning, values, false);
    render();
    const auto warningRibbon = page.ribbonRect();
    values.battery = 20;
    page.slotContents[right] = content(Field::BatteryWarning, values, false);
    page.refreshStrips();
    QVERIFY(warningRibbon != page.ribbonRect());
    const auto cleared = page.stripSnapshot(false);
    const auto full = render();

    // A long right-hand value is shortened to make room for the center.
    layout.alignToMargin[right] = false;
    layout.slotFields[right] = Field::Author;
    values.author = QStringLiteral("A very long author name");
    page.slotContents[right] = content(Field::Author, values, false);
    const auto marked = render();
    if (!captures.isEmpty()) {
        QVERIFY(cleared.save(captures + "/battery-cleared.png"));
        QVERIFY(marked.save(captures + "/long-author.png"));
    }
    const QRect middle(240, 0, 240, marked.height());
    QCOMPARE(marked.copy(middle), page.headerImage().copy(middle));
    QCOMPARE(cleared, full);

    // Replacing a wide clock with a lock must not let the count grow under the ribbon.
    layout.slotFields[center] = Field::Time;
    layout.slotFields[right] = Field::TitleAndPage;
    values.time = "10:25 PM";
    page.slotContents[center] = content(Field::Time, values, false);
    page.slotContents[right] = content(Field::TitleAndPage, values, true);
    render();
    const auto band = page.headerTextRect();
    const auto ribbon = page.ribbonRect().intersected(band);
    const auto awake = page.snapshot().copy(band);
    const auto sleeping = page.snapshot(true).copy(band);
    page.bookmarked = false;
    render();
    const auto plain = page.snapshot(true).copy(band);
    if (!captures.isEmpty()) {
        QVERIFY(sleeping.save(captures + "/sleep.png"));
        QVERIFY(plain.save(captures + "/sleep-plain.png"));
    }
    QVERIFY(sleeping.copy(middle) != awake.copy(middle));
    QVERIFY(sleeping.copy(ribbon) != plain.copy(ribbon));
    QCOMPARE(sleeping.copy(side), awake.copy(side));
    auto blank = plain.copy(ribbon);
    blank.fill(plain.pixel(0, 0));
    QCOMPARE(plain.copy(ribbon), blank);

    // A custom header can use a long title on the right with no middle field.
    layout.slotFields[center] = Field::Nothing;
    page.slotContents[center] = {};
    layout.slotFields[right] = Field::BookTitle;
    values.title = QStringLiteral("The Strange Case of Dr Jekyll and Mr Hyde");
    page.slotContents[right] = content(Field::BookTitle, values, false);
    page.bookmarked = true;
    render();
    const auto reserved = page.ribbonRect().intersected(page.headerTextRect());
    QVERIFY(!reserved.isEmpty());
    // headerImage contains the slots before the ribbon is painted over them.
    const auto underRibbon = page.headerImage().copy(reserved);
    auto paper = underRibbon;
    paper.fill(page.headerImage().pixel(0, 0));
    QCOMPARE(underRibbon, paper);
}

void ReaderUiTests::pageCountBesideLongTitle_data()
{
    variants();
}

// A title opposite a page count gets the space left after the count and the gap.
void ReaderUiTests::pageCountBesideLongTitle()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const auto restore = qScopeGuard([density = ui::density()] { ui::setDensity(density); });
    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    ui::WidgetTheme::setDark(&page, dark);
    page.resize(ui::px(1072), ui::px(1448));
    page.setFont(ui::headerFooterFont());
    auto palette = page.palette();
    palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    page.setPalette(palette);
    using headerfooter::Field;
    page.chrome.slotFields = { Field::ChapterPage, Field::Nothing, Field::Chapter,
                               Field::BookTitle,   Field::Nothing, Field::BookPage };
    headerfooter::Values values;
    values.title = values.chapter =
            QStringLiteral("A history of the world in a hundred objects ").repeated(4);
    values.page = values.chapterPage = 162;
    values.pages = values.chapterPages = 483;
    for (int slot = 0; slot < headerfooter::slotCount; ++slot)
        page.slotContents[slot] =
                headerfooter::content(page.chrome.slotFields[slot], values, false);
    page.refreshStrips();
    const auto header = page.headerImage();
    const auto footer = page.footerImage();
    const auto captures = qEnvironmentVariable("KOBALT_CAPTURE_HEADER_FOOTER");
    if (!captures.isEmpty()) {
        QVERIFY(QDir().mkpath(captures));
        const auto suffix = QString("-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi);
        QVERIFY(header.save(captures + "/header" + suffix));
        QVERIFY(footer.save(captures + "/footer" + suffix));
    }

    // Pre-fit only the titles. The counts must paint exactly as they do with room to spare.
    for (int slot : { 2, 3 }) {
        auto font = page.font();
        font.setPixelSize(slot == 2 ? page.headerTextPixels() : page.footerTextPixels());
        const int gap = ui::metrics::reading::headerTextGap;
        const int ribbon = slot == 2 ? qRound(page.width() * .036) + gap : 0;
        const int count = qCeil(ui::halfSpacedWidth(font, page.slotContents[slot == 2 ? 0 : 5].text,
                                                    ui::TextDigits::Tabular));
        const int room = page.width() - 2 * ui::metrics::reading::headerSide - gap - ribbon - count;
        auto &title = page.slotContents[slot];
        title.text = ui::headerFooterText(title, font, room);
        QVERIFY(title.text.endsWith(QChar(0x2026)));
    }
    page.refreshStrips();
    QCOMPARE(footer, page.footerImage());
    QCOMPARE(header, page.headerImage());

    // The same digits must sit on the same row in a title with descenders and in a count.
    page.chrome.progressBar = false;
    page.chrome.slotFields = { Field::BookTitle, Field::Time, Field::BookPage,
                               Field::Chapter,   Field::Time, Field::ChapterPage };
    reader::SlotMap preview(nullptr);
    preview.setPalette(palette);
    preview.resize(page.width(), preview.sizeHint().height());
    preview.show();
    for (int first : { 0, 3 }) {
        page.slotContents[first].text = "162 gyp";
        page.slotContents[first + 1].text = "162";
        page.slotContents[first + 2].text = "162 / 162";
    }
    for (const int size : { 24, 26, 48 }) {
        page.chrome.headerSize = size;
        page.chrome.footerSize = headerfooter::maximumSize + headerfooter::smallSize - size;
        preview.setSlots(page.chrome, page.slotContents);
        page.refreshStrips();
        for (bool bottom : { false, true }) {
            const auto &strip = bottom ? page.footerImage() : page.headerImage();
            auto font = page.font();
            font.setPixelSize(bottom ? page.footerTextPixels() : page.headerTextPixels());
            const int side = ui::metrics::reading::headerSide;
            const int width = ui::interfaceTextWidth("162", font, ui::TextDigits::Tabular);
            const auto sample = [&](int x) { return strip.copy(x, 0, width, strip.height()); };
            const auto center = sample((strip.width() - width) / 2);
            const int baseline = (strip.height() - ui::interfaceLineHeight(font)) / 2
                    + ui::interfaceLineAscent(font);
            QImage expected(center.size(), center.format());
            expected.fill(palette.color(QPalette::Window));
            QPainter painter(&expected);
            painter.setFont(font);
            painter.setPen(palette.color(QPalette::WindowText));
            ui::drawTextAtBaseline(painter, 0, baseline, "162", ui::headerFooterTextWeight(),
                                   ui::TextDigits::Tabular);
            painter.end();
            QCOMPARE(center, expected);
            QCOMPARE(sample(side), center);
            QCOMPARE(sample(strip.width() - side - width), center);

            auto *cell = preview.cell(bottom ? 3 : 0);
            const int top = bottom ? cell->height() - strip.height() : 0;
            const int inset = ui::metrics::control::border * 2;
            const auto shown = cell->grab().toImage().convertToFormat(strip.format());
            QCOMPARE(shown.copy(side, top + inset, width, strip.height() - 2 * inset),
                     center.copy(0, inset, width, strip.height() - 2 * inset));
        }
    }
    // A temporary footer message uses the same centered line as a regular field.
    page.chrome.slotFields[3] = page.chrome.slotFields[5] = Field::Nothing;
    page.slotContents[3] = page.slotContents[5] = {};
    page.slotContents[4].text = "Saving";
    page.refreshStrips();
    const auto message = page.footerImage();
    page.notice = "Saving";
    page.refreshStrips();
    QCOMPARE(page.footerImage(), message);
}

void ReaderUiTests::batteryTextAlignment_data()
{
    variants();
}

void ReaderUiTests::batteryTextAlignment()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const int previousDensity = ui::density();

    struct Restore
    {
        int density;

        ~Restore() { ui::setDensity(density); }
    } restore{ previousDensity };

    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    page.resize(ui::px(800), ui::px(1000));
    page.image = QImage(page.size(), QImage::Format_RGB32);
    const auto paper = dark ? Qt::black : Qt::white;
    page.image.fill(paper);
    auto palette = page.palette();
    palette.setColor(QPalette::Window, paper);
    palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    page.setPalette(palette);
    page.chrome.slotFields.fill(headerfooter::Field::Nothing);
    page.chrome.slotFields[2] = page.chrome.slotFields[5] = headerfooter::Field::BatteryPercent;
    page.chrome.progressBar = false;
    const auto inkBounds = [dark](const QImage &image, QRect area) {
        QRect ink;
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                if (dark ? qGray(image.pixel(x, y)) > 128 : qGray(image.pixel(x, y)) < 128)
                    ink = ink.united(QRect(x, y, 1, 1));
        return ink;
    };
    ui::BatteryIndicator status(nullptr);
    status.setPalette(ui::readerPalette(status.palette(), dark));
    status.setFont(ui::interfaceFont(ui::metrics::panel::batteryText));
    for (int scale : { 1, 2 }) {
        for (int percent : { -1, 9, 50, 100 }) {
            for (bool charging : { false, true }) {
                status.setStatus(percent, charging);
                QImage image(status.size() * scale, QImage::Format_RGB32);
                image.setDevicePixelRatio(scale);
                image.fill(paper);
                QPainter painter(&image);
                status.render(&painter);
                painter.end();
                const int split = (status.width() - ui::metrics::panel::batteryIconSize) * scale;
                const auto text = inkBounds(image, QRect(0, 0, split, image.height()));
                const auto icon =
                        inkBounds(image, QRect(split, 0, image.width() - split, image.height()));
                QVERIFY(!text.isEmpty() && !icon.isEmpty());
                const auto context = QString("status %1 charging=%2 scale=%3 text=%4,%5 icon=%6,%7")
                                             .arg(percent)
                                             .arg(charging)
                                             .arg(scale)
                                             .arg(text.top())
                                             .arg(text.height())
                                             .arg(icon.top())
                                             .arg(icon.height())
                                             .toUtf8();
                QVERIFY2(qAbs(text.top() + text.bottom() - icon.top() - icon.bottom()) <= 2 * scale,
                         context.constData());
                const auto capture = qEnvironmentVariable("KOBALT_STATUS_BATTERY_CAPTURE");
                if (!capture.isEmpty()) {
                    QVERIFY(QDir().mkpath(capture));
                    QVERIFY(image.save(capture
                                       + QString("/status-%1-%2-%3x-%4-%5.png")
                                                 .arg(dark ? "dark" : "light")
                                                 .arg(ppi)
                                                 .arg(scale)
                                                 .arg(percent)
                                                 .arg(charging ? "charging" : "battery")));
                }
            }
        }
    }
    for (const auto &family : { QStringLiteral("Libron"), QStringLiteral("Ancizar Serif"),
                                ui::chromeFont(24).family() }) {
        auto font = ui::headerFooterFont(24);
        font.setFamily(family);
        page.setFont(font);
        int previousIconHeight = 0, smallIconHeight = 0;
        for (const int size : { 24, 26, 28, 48 }) {
            page.chrome.headerSize = page.chrome.footerSize = size;
            const int step = (size - 24) / 2;
            QCOMPARE(page.topHeight(), ui::px(size == 26 ? 48 : 48 + step * 4));
            QCOMPARE(page.bottomHeight(), ui::px(size == 26 ? 48 : 48 + step * 4));
            QCOMPARE(page.headerTextPixels(), ui::px(24 + step * 2));
            QCOMPARE(page.footerTextPixels(), ui::px(24 + step * 2));
            int iconHeight = 0;
            int textHeights[2] = {};
            for (int percent : { 9, 50, 100 }) {
                headerfooter::Values values;
                values.deviceStatus = true;
                values.battery = percent;
                page.slotContents[2] = page.slotContents[5] =
                        headerfooter::content(headerfooter::Field::BatteryPercent, values, false);
                page.refreshContent();
                const auto image = page.snapshot();
                for (bool footer : { false, true }) {
                    const auto band = footer ? page.footerTextRect() : page.headerTextRect();
                    const int pixels = footer ? page.footerTextPixels() : page.headerTextPixels();
                    const int iconLeft = page.width() - ui::metrics::reading::headerSide
                            - qCeil(ui::batteryWidth(qRound(pixels * .75)));
                    const auto text = inkBounds(image,
                                                QRect(0, band.top(),
                                                      iconLeft - ui::metrics::reading::batteryGap,
                                                      band.height()));
                    const auto icon = inkBounds(
                            image,
                            QRect(iconLeft, band.top(), page.width() - iconLeft, band.height()));
                    QVERIFY(!text.isEmpty() && !icon.isEmpty());
                    const auto context = QString("%1 %2 %3 footer=%4 text=%5,%6 icon=%7,%8")
                                                 .arg(family)
                                                 .arg(size)
                                                 .arg(percent)
                                                 .arg(footer)
                                                 .arg(text.top())
                                                 .arg(text.height())
                                                 .arg(icon.top())
                                                 .arg(icon.height())
                                                 .toUtf8();
                    QVERIFY2(qAbs(text.top() + text.bottom() - icon.top() - icon.bottom()) <= 2,
                             context.constData());
                    QVERIFY2(qAbs(text.height() - icon.height()) <= 3, context.constData());
                    if (textHeights[footer])
                        QVERIFY2(qAbs(text.height() - textHeights[footer]) <= 1,
                                 context.constData());
                    textHeights[footer] = text.height();
                    if (!footer) {
                        if (iconHeight)
                            QCOMPARE(icon.height(), iconHeight);
                        iconHeight = icon.height();
                    }
                }
            }
            QVERIFY(iconHeight >= previousIconHeight);
            if (size == 24)
                smallIconHeight = iconHeight;
            if (size >= 28)
                QVERIFY(iconHeight > smallIconHeight);
            previousIconHeight = iconHeight;
        }
    }
}
