#include "reader_ui.h"
#include "ui/style/widget_theme.h"
#include "app/reader/views/reading_page.h"
#include "engine/types.h"
#include "hosts/kobo/display/panel_damage.h"
#include "platform/api/reader_refresh.h"
#include "reading/highlight_geometry.h"
#include "tests/support/paint_regions.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/scale.h"
#include <QRegion>
#include <QTest>
#include <functional>

using namespace kobalt;
using test::PaintRegions;

void ReaderUiTests::hidingSelectionMenuKeepsDamageCompact_data()
{
    QTest::addColumn<bool>("barrier");
    QTest::newRow("blocking-with-grip-holes") << true;
    QTest::newRow("nonblocking-card-only") << false;
}

void ReaderUiTests::hidingSelectionMenuKeepsDamageCompact()
{
    QFETCH(bool, barrier);
    // Use a native backing store. A graphics proxy redraws its cached surface
    // and conceals the fragmented exposure caused by circular input holes.
    QWidget owner;
    owner.resize(1264, 1680);
    ReadingPage paper(&owner, [] { });
    paper.setGeometry(owner.rect());
    paper.image = QImage(owner.size(), QImage::Format_RGB32);
    paper.image.fill(Qt::white);
    paper.setAnnotationInputEnabled(true);
    AnnotationGeometry geometry;
    geometry.rectangles = { QRect(200, 500, 120, 30), QRect(900, 1150, 120, 30) };
    geometry.start = { QPoint(200, 500), QPoint(200, 530), QPoint(-1, 0), true };
    geometry.end = { QPoint(1020, 1150), QPoint(1020, 1180), QPoint(1, 0), true };
    paper.setAnnotationHandles(geometry);
    ui::ModalOverlay overlay(&owner);
    overlay.setInputBarrier(barrier);
    overlay.card()->resize(700, 300);
    overlay.anchorTo(QRect(550, 650, 100, 50));
    overlay.setInputExclusions(paper.annotationHandleHitRegion());
    PaintRegions paints;
    paper.installEventFilter(&paints);
    owner.show();
    QVERIFY(QTest::qWaitForWindowExposed(&owner));
    QCoreApplication::processEvents();
    QRegion shownMask;
    for (int repeat = 0; repeat < 2; ++repeat) {
        overlay.show();
        QCoreApplication::processEvents();
        if (barrier)
            QVERIFY(overlay.mask().rectCount() > 20);
        if (repeat == 0)
            shownMask = overlay.mask();
        else
            QCOMPARE(overlay.mask(), shownMask);
        for (const bool start : { true, false }) {
            const auto grip = paper.annotationHandleRect(start).center();
            QCOMPARE(owner.childAt(grip), &paper);
        }
        QVERIFY(overlay.mask().contains(overlay.card()->geometry().center()));
        paints.count = 0;
        paints.painted = {};
        overlay.hide();
        QCoreApplication::processEvents();
        QVERIFY(paints.count > 0);
        const auto damage = panelDamage(&owner, &paper, paints.painted);
        QVERIFY2(damage.size() <= 4,
                 qPrintable(QString("Menu dismissal produced %1 screen-update rectangles")
                                    .arg(damage.size())));
        if (!barrier)
            QVERIFY(shownMask.boundingRect().contains(paints.painted.boundingRect()));
    }
}

// A modal editor and Nickel's keyboard can share one top-level owner.
// A keypress repaints the edited text and the key; they must stay two
// updates, or the page between the dialog and the keyboard flickers.
void ReaderUiTests::keyboardDamageStaysApartFromEditor()
{
    QWidget owner;
    owner.resize(1072, 1448);
    QWidget overlay(&owner);
    overlay.setGeometry(owner.rect());
    QWidget editor(&overlay);
    editor.setGeometry(190, 392, 692, 112);
    QWidget keyboard(&overlay);
    keyboard.setGeometry(0, 905, 1072, 543);
    const QRect key(732, 1135, 95, 95);
    const QRegion painted = QRegion(editor.geometry()) + key;
    QCOMPARE(panelDamage(&owner, nullptr, painted).size(), 1);
    const auto damage = panelDamage(&owner, nullptr, painted, keyboard.geometry());
    QCOMPARE(damage.size(), 2);
    QVERIFY(damage.contains(editor.geometry()));
    QVERIFY(damage.contains(key));
}

void ReaderUiTests::annotationDamageBatchesLogicalUpdate_data()
{
    variants();
}

void ReaderUiTests::annotationDamageBatchesLogicalUpdate()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const int originalDensity = ui::density();

    struct Restore
    {
        int value;

        ~Restore() { ui::setDensity(value); }
    } restore{ originalDensity };

    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    page.resize(600, 800);
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    page.image = QImage(600, 700, QImage::Format_RGB32);
    page.image.fill(dark ? Qt::black : Qt::white);
    page.refreshContent();
    page.show();
    QCoreApplication::processEvents();
    PaintRegions paints;
    page.installEventFilter(&paints);
    QVector<QRect> lines;
    for (int i = 0; i < 6; ++i) {
        lines.append(QRect(30, 70 + i * 45, 480 - i * 20, 25));
    }
    page.annotate(lines, {});
    QTRY_VERIFY(paints.count > 0);
    QCOMPARE(paints.count, 1);
    QCOMPARE(paints.painted.rectCount(), 1);
    QVERIFY(paints.painted.contains(lines.first().translated(0, page.topHeight())));
    QVERIFY(paints.painted.contains(lines.last().translated(0, page.topHeight())));
    const QVector<HighlightGeometry> blue{ { lines, "blue" } };
    const QVector<HighlightGeometry> pink{ { lines.mid(0, 3), "pink" }, { lines.mid(3), "green" } };
    const QVector<std::function<void()>> changes{
        [&] { page.annotate(lines.mid(0, 2), {}, lines.mid(3)); },
        [&] { page.annotate(lines, {}); },
        [&] { page.annotate({}, lines); },
        [&] { page.setSavedHighlights(blue); },
        [&] { page.setSavedHighlights(pink); },
        [&] { page.annotate(lines.mid(1, 4), lines); },
        [&] { page.annotate({}, lines); },
        [&] {
            page.setSavedHighlights({});
            page.annotate({}, {});
        }
    };
    for (const auto &change : changes) {
        paints.count = 0;
        paints.painted = {};
        change();
        QTRY_VERIFY(paints.count > 0);
        QCOMPARE(paints.count, 1);
        QCOMPARE(paints.painted.rectCount(), 1);
        QVERIFY(paints.painted.boundingRect().width() < page.width());
        QVERIFY(paints.painted.contains(lines.first().translated(0, page.topHeight())));
        QVERIFY(paints.painted.contains(lines.last().translated(0, page.topHeight())));
    }
    paints.count = 0;
    page.annotate({}, {});
    page.setSavedHighlights({});
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 0);
}

void ReaderUiTests::annotationFrameDamageJoinsRawDamage_data()
{
    variants();
}

void ReaderUiTests::annotationFrameDamageJoinsRawDamage()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const int density = ui::density();

    struct Restore
    {
        int density;

        ~Restore() { ui::setDensity(density); }
    } restore{ density };

    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    page.resize(600, 800);
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    page.image = QImage(600, 700, QImage::Format_RGB32);
    page.image.fill(dark ? Qt::black : Qt::white);
    page.refreshContent();
    page.show();
    QCoreApplication::processEvents();
    const QImage plain = page.snapshot();
    PaintRegions paints;
    page.installEventFilter(&paints);
    const QVector<QRect> lines{ { 30, 70, 450, 25 }, { 30, 300, 420, 25 } };
    const QVector<HighlightGeometry> blue{ { lines, "blue" } };
    page.installAnnotationFrame({}, blue);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 0);
    page.preparedFrom = page.image.cacheKey();
    page.preparedDamage = {};
    page.refreshContent(true, true);
    QCOMPARE(paints.count, 1);
    QVERIFY(paints.painted.contains(lines.first().translated(0, page.topHeight())));
    QVERIFY(paints.painted.contains(lines.last().translated(0, page.topHeight())));
    QVERIFY(page.snapshot() != plain);
    QVERIFY(platform::pageRefreshContent(page.window()).containsColour);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 1);
    paints.count = 0;
    paints.painted = {};
    page.installAnnotationFrame(lines, {});
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 0);
    page.preparedFrom = page.image.cacheKey();
    page.preparedDamage = QRect(520, 500, 20, 20);
    page.refreshContent(true, true);
    QCOMPARE(paints.count, 1);
    QVERIFY(paints.painted.contains(QRect(520, 500, 20, 20).translated(0, page.topHeight())));
    QVERIFY(paints.painted.contains(lines.last().translated(0, page.topHeight())));
    QVERIFY(!platform::pageRefreshContent(page.window()).containsColour);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 1);
    paints.count = 0;
    page.installAnnotationFrame({}, {});
    page.refreshContent(true, true);
    QCOMPARE(paints.count, 1);
    QCOMPARE(page.snapshot(), plain);
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 1);
}
