#include "reader_ui.h"
#include "input_helpers.h"
#include "app/reader/panels/choice_screen.h"
#include "app/reader/navigation/chapter_contents.h"
#include "app/reader/panels/choice.h"
#include "app/reader/views/reading_page.h"
#include "ui/controls/paging.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/sliders/range_slider.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/input/hold_timer.h"
#include "ui/input/tap_filter.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include <QVBoxLayout>
#include <QTextEdit>
#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QTouchEvent>
#include <QtGui/private/qeventpoint_p.h>
#include <memory>

using namespace kobalt;
using test::Canvas;
using test::pointerEvent;

// Checks chapter-list swipes through the canvas: forward, backward and wrapped paging without selecting a row.
void ReaderUiTests::pagedListSwipes_data()
{
    variants();
}

void ReaderUiTests::pagedListSwipes()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    auto *chapters = new ChapterContents(nullptr);
    kobalt::ui::WidgetTheme::setDark(chapters, dark);
    Canvas canvas(chapters, QSize(ui::px(1072), ui::px(1448)));
    canvas.resize(536, 724);
    canvas.show();
    QVector<Choice> choices;
    for (int i = 0; i < 60; ++i)
        choices.append(
                { QString("Chapter %1").arg(i), QString::number(i), QString("chapter%1").arg(i) });
    int selected = 0;
    chapters->selected = [&](const QString &) { ++selected; };

    struct RowShows : QObject
    {
        QHash<QObject *, QRect> firstBounds;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (event->type() == QEvent::ShowToParent && !firstBounds.contains(object))
                if (auto *row = dynamic_cast<ui::ListRow *>(object))
                    firstBounds.insert(row, row->geometry());
            return false;
        }
    } shows;

    qApp->installEventFilter(&shows);
    chapters->showChapters("Test book", choices, {});
    qApp->removeEventFilter(&shows);
    QCoreApplication::processEvents();
    auto *counter = chapters->findChild<QLabel *>("contentsPage");
    auto *next = chapters->findChild<QPushButton *>("contentsNext");
    auto *previous = chapters->findChild<QPushButton *>("contentsPrevious");
    QVERIFY(counter && next && previous);
    const auto first = counter->text();
    auto *row = chapters->findChild<QPushButton *>("chapter0");
    QVERIFY(row && row->isVisible());
    QCOMPARE(shows.firstBounds.value(row), row->geometry());
    auto swipe = [&](bool forward) {
        const QPoint center = row->mapTo(chapters, row->rect().center());
        const QPoint travel(ui::px(160), 0);
        const auto from = canvas.mapFromScene(center + (forward ? travel : -travel));
        const auto to = canvas.mapFromScene(center + (forward ? -travel : travel));
        QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(canvas.viewport(), to);
        QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, to);
        QCoreApplication::processEvents();
    };
    swipe(true);
    const auto second = counter->text();
    QVERIFY(second != first);
    QCOMPARE(selected, 0);
    swipe(false);
    QCOMPARE(counter->text(), first);
    QCOMPARE(selected, 0);
    QVERIFY(click(canvas, previous));
    const auto last = counter->text();
    QVERIFY(last != first && last != second);
    swipe(true);
    QCOMPARE(counter->text(), first);
    QVERIFY(click(canvas, next));
    QCOMPARE(counter->text(), second);
    swipe(false);
    QCOMPARE(counter->text(), first);
    QVERIFY(click(canvas, row));
    QCOMPARE(selected, 1);
}

// Checks that disclosure taps toggle groups and disclosure swipes only page the list.
void ReaderUiTests::pagedChapterGroups_data()
{
    variants();
}

void ReaderUiTests::pagedChapterGroups()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    auto *chapters = new ChapterContents(nullptr);
    kobalt::ui::WidgetTheme::setDark(chapters, dark);
    Canvas canvas(chapters, QSize(ui::px(1072), ui::px(1448)));
    canvas.resize(536, 724);
    canvas.show();
    QVector<Choice> choices;
    for (int i = 0; i < 60; ++i)
        choices.append({ QString::number(i),
                         QString::number(i),
                         QString("chapter%1").arg(i),
                         {},
                         i % 2,
                         i });
    int selected = 0;
    chapters->selected = [&](const QString &) { ++selected; };
    chapters->showChapters("Groups", choices, "chapter0", ChapterGroups::All);
    QCoreApplication::processEvents();
    auto *leaf = chapters->findChild<QPushButton *>("chapter1");
    QVERIFY(leaf);
    QCOMPARE(leaf->x(), 0);
    QCOMPARE(leaf->width(), chapters->width());
    const auto leafPoint =
            canvas.mapFromScene(leaf->mapTo(chapters, QPoint(ui::px(10), leaf->height() / 2)));
    QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, leafPoint);
    QVERIFY(leaf->isDown());
    const auto pressed = leaf->grab().toImage();
    QCOMPARE(pressed.pixelColor(2, 2), ui::themeColors(leaf).pressedPaper);
    QCOMPARE(pressed.pixelColor(leaf->width() - 3, 2), ui::themeColors(leaf).pressedPaper);
    QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, leafPoint);
    QCOMPARE(selected, 1);
    selected = 0;
    auto disclosure = [&] { return chapters->findChild<QPushButton *>("chapter0Toggle"); };
    QVERIFY(disclosure() && disclosure()->isChecked());
    QVERIFY(click(canvas, disclosure()));
    QVERIFY(!disclosure()->isChecked());
    QCOMPARE(chapters->currentPage(), 0);
    QCOMPARE(selected, 0);
    QVERIFY(click(canvas, disclosure()));
    QVERIFY(disclosure()->isChecked());
    const auto from = canvas.mapFromScene(disclosure()->geometry().center());
    const auto to = from + QPoint(160, 0);
    QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(canvas.viewport(), to);
    QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QCoreApplication::processEvents();
    QVERIFY(chapters->currentPage() > 0);
    QCOMPARE(selected, 0);
    QVERIFY(click(canvas, chapters->findChild<QPushButton *>("contentsNext")));
    QCOMPARE(chapters->currentPage(), 0);
    QVERIFY(disclosure()->isChecked());
    QVERIFY(click(canvas, chapters->findChild<QPushButton *>("chapter0")));
    QCOMPARE(selected, 1);
}

// Checks that list swipes respect nested pagers, disabled arrows, small or vertical moves, held rows and gesture controls.
void ReaderUiTests::pagedSwipesRespectControls()
{
    ui::setDensity(300);
    QWidget host;
    host.resize(1000, 1000);
    ui::PagerBar outer(&host, "outer");
    outer.setGeometry(0, 900, 1000, 100);
    outer.setPage(0, 3);
    QWidget nested(&host);
    nested.setGeometry(0, 0, 1000, 800);
    ui::PagerBar inner(&nested, "inner");
    inner.setGeometry(0, 700, 1000, 100);
    inner.setPage(0, 2);

    struct SwipeRow final : ui::ListRow, ui::WidgetTraits
    {
        explicit SwipeRow(QWidget *parent) : ListRow(parent), WidgetTraits(this) { }

        int changes = 0;

        bool event(QEvent *event) override
        {
            if (event->type() == changeEventType())
                ++changes;
            return ListRow::event(event);
        }
    };

    SwipeRow row(&nested);
    row.setGeometry(0, 0, 1000, 120);
    ui::SettingSlider slider(&nested, 0, 100, 1);
    slider.setGeometry(0, 150, 1000, 100);
    QLineEdit entry(&nested);
    entry.setGeometry(0, 300, 1000, 100);
    ui::RangeSlider limits(&nested, 0, 100);
    limits.setGeometry(0, 450, 1000, 100);
    host.show();
    QCoreApplication::processEvents();
    QSignalSpy outerTurns(outer.next, &QPushButton::clicked);
    QSignalSpy innerTurns(inner.next, &QPushButton::clicked);
    QSignalSpy clicks(&row, &QPushButton::clicked);
    auto drag = [&](QWidget *widget, QPoint delta, ulong duration = 100) {
        const QPoint start(700, 50);
        pointerEvent(widget, QEvent::MouseButtonPress, 1000, start);
        pointerEvent(widget, QEvent::MouseMove, 1050, start + delta);
        pointerEvent(widget, QEvent::MouseButtonRelease, 1000 + duration, start + delta);
    };
    drag(&row, { -300, 0 });
    QCOMPARE(innerTurns.count(), 1);
    QCOMPARE(outerTurns.count(), 0);
    QCOMPARE(clicks.count(), 0);
    QVERIFY(!row.isDown());
    // Disabled arrows consume the swipe without activating a list entry.
    inner.next->setEnabled(false);
    drag(&row, { -300, 0 });
    QCOMPARE(innerTurns.count(), 1);
    QCOMPARE(clicks.count(), 0);
    inner.next->setEnabled(true);
    drag(&row, { -5, 0 });
    drag(&row, { -100, 200 });
    // An explicit false differs from an unset trait, but repeating it is a no-op.
    QCOMPARE(row.changes, 0);
    row.setPreservesHold(false);
    QCOMPARE(row.changes, 1);
    row.setPreservesHold(false);
    QCOMPARE(row.changes, 1);
    row.setPreservesHold(true);
    drag(&row, { -300, 0 }, 700);
    row.setPreservesHold(false);
    QCOMPARE(row.changes, 3);
    drag(&slider, { -300, 0 });
    QVERIFY(slider.value() > 0);
    drag(&limits, { -300, 0 });
    QVERIFY(limits.high() > 0 && limits.high() < 50);
    QCOMPARE(innerTurns.count(), 1);
    drag(&entry, { -300, 0 });
    QCOMPARE(innerTurns.count(), 1);
    row.setOwnsSwipes(true);
    drag(&row, { -300, 0 });
    QCOMPARE(innerTurns.count(), 1);
    row.setOwnsSwipes(false);
    pointerEvent(&row, QEvent::MouseButtonPress, 1000, { 700, 50 });
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(&row, &cancel);
    pointerEvent(&row, QEvent::MouseButtonRelease, 1100, { 400, 50 });
    QCOMPARE(innerTurns.count(), 1);
    inner.hide();
    drag(&row, { -300, 0 });
    QCOMPARE(outerTurns.count(), 1);
    // Ownership covers descendants. A hold belongs only to its receiver.
    QPushButton child(&row);
    child.setGeometry(row.rect());
    child.show();
    row.setOwnsSwipes(true);
    drag(&child, { -300, 0 });
    QCOMPARE(outerTurns.count(), 1);
    row.setOwnsSwipes(false);
    row.setPreservesHold(true);
    drag(&child, { -300, 0 }, 700);
    QCOMPARE(outerTurns.count(), 2);

    // Hiding and reopening the pager cancels the gesture in progress.
    inner.show();
    pointerEvent(&child, QEvent::MouseButtonPress, 1000, { 700, 50 });
    inner.hide();
    inner.show();
    pointerEvent(&child, QEvent::MouseButtonRelease, 1100, { 400, 50 });
    QCOMPARE(innerTurns.count(), 1);
    drag(&child, { -300, 0 });
    QCOMPARE(innerTurns.count(), 2);
    QCOMPARE(outerTurns.count(), 2);
}

// Checks font-cell swipes, default-font holds and delayed held drags, without selecting a font during a swipe.
void ReaderUiTests::pagedFontSwipesKeepHolds()
{
    ui::setDensity(300);
    QWidget host;
    host.resize(1072, 1448);
    ChoiceScreen picker(&host);
    picker.setFontGeometry(QRect(0, 0, host.width(), picker.fontPanelHeight()));
    QVector<Choice> choices;
    for (int i = 0; i < 40; ++i)
        choices.append({ QString("Font %1").arg(i), "Libron", QString("font%1").arg(i) });
    int selections = 0, defaults = 0;
    picker.selected = [&](const QString &) { ++selections; };
    picker.defaultRequested = [&](const QString &, bool) { ++defaults; };
    host.show();
    picker.showChoices("Fonts", choices, {}, ChoiceScreen::Mode::Fonts);
    QCoreApplication::processEvents();
    auto *counter = picker.findChild<QLabel *>("fontPagerPage");
    auto *cell = picker.findChild<QPushButton *>("font0");
    auto *previous = picker.findChild<QPushButton *>("fontPagerPrevious");
    QVERIFY(counter && counter->isVisible() && cell && cell->isVisible() && previous);
    const auto first = counter->text();
    const auto center = cell->rect().center();
    const QPoint travel(80, 0);
    pointerEvent(cell, QEvent::MouseButtonPress, 1000, center + travel);
    pointerEvent(cell, QEvent::MouseMove, 1050, center - travel);
    pointerEvent(cell, QEvent::MouseButtonRelease, 1100, center - travel);
    QVERIFY(counter->text() != first);
    QCOMPARE(selections, 0);
    QCOMPARE(defaults, 0);
    previous->click();
    QCOMPARE(counter->text(), first);
    pointerEvent(cell, QEvent::MouseButtonPress, 2000, center);
    pointerEvent(cell, QEvent::MouseButtonRelease, 2700, center);
    QCOMPARE(defaults, 1);
    QCOMPARE(selections, 0);
    QCOMPARE(counter->text(), first);
    // A held drag is consumed even when the event queue delayed the hold.
    pointerEvent(cell, QEvent::MouseButtonPress, 3000, center + travel);
    pointerEvent(cell, QEvent::MouseButtonRelease, 3700, center - travel);
    QCOMPARE(defaults, 1);
    QCOMPARE(selections, 0);
    QCOMPARE(counter->text(), first);
}

void ReaderUiTests::pageTurnTapFilter()
{
    ui::TapFilter filter;
    QVERIFY(filter.accept(1000, 0));
    QVERIFY(!filter.accept(1130, 5000)); // A queued tap is still only 130 ms later.
    QVERIFY(!filter.accept(1199, 5100));
    QVERIFY(filter.accept(1200, 5101)); // Ignored taps do not extend the window.
    QVERIFY(filter.accept(2200, 5102)); // Widely spaced queued taps remain valid.
    QVERIFY(!filter.accept(2100, 5103)); // Reject stale input.
    ui::TapFilter wrap;
    QVERIFY(wrap.accept(0xffffffc0u, 0));
    QVERIFY(!wrap.accept(0x41u, 10));
    QVERIFY(wrap.accept(0x88u, 20)); // Exactly 200 ms across source-clock wrap.
    ui::TapFilter fallback;
    QVERIFY(fallback.accept(0, 0));
    QVERIFY(!fallback.accept(0, 199));
    QVERIFY(fallback.accept(0, 200));
    QVERIFY(fallback.accept(8000, 400));
    QVERIFY(!fallback.accept(0, 500)); // Mixed input uses delivery time.
}

void ReaderUiTests::pageTurnFilterSeparatesInputClocks()
{
    ui::TapFilter filter;
    using Clock = ui::InputClock;
    // Recorded Libra timestamps after suspension: touch includes time
    // asleep, while page buttons use a clock that excludes it.
    QVERIFY(filter.accept(4778052, 0, Clock::Pointer));
    QVERIFY(filter.accept(1233250, 930, Clock::Key));
    QVERIFY(!filter.accept(1233380, 5000, Clock::Key)); // Queued duplicate.
    QVERIFY(filter.accept(1236767, 6000, Clock::Key));
    QVERIFY(!filter.accept(4789322, 6100, Clock::Pointer)); // Mixed duplicate.
    QVERIFY(filter.accept(4789322, 6300, Clock::Pointer));
    QVERIFY(filter.accept(1245159, 7962, Clock::Key));
}

void ReaderUiTests::holdSourceTime_data()
{
    QTest::addColumn<quint32>("pressed");
    QTest::addColumn<quint32>("released");
    QTest::addColumn<bool>("due");
    QTest::newRow("short") << quint32(1000) << quint32(1085) << false;
    QTest::newRow("before-deadline") << quint32(1000) << quint32(1549) << false;
    QTest::newRow("deadline") << quint32(1000) << quint32(1550) << true;
    QTest::newRow("hold") << quint32(1000) << quint32(2000) << true;
    QTest::newRow("wrapped") << quint32(0xfffffff0u) << quint32(0x3d8u) << true;
    QTest::newRow("backwards") << quint32(1000) << quint32(900) << false;
    QTest::newRow("missing-press") << quint32(0) << quint32(10085) << false;
    QTest::newRow("missing-release") << quint32(0xfffff000u) << quint32(0) << false;
}

void ReaderUiTests::holdSourceTime()
{
    QFETCH(quint32, pressed);
    QFETCH(quint32, released);
    QFETCH(bool, due);
    ui::HoldTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(550);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(), QPointF(), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(), QPointF(), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    press.setTimestamp(pressed);
    release.setTimestamp(released);
    timer.start(&press);
    QCOMPARE(timer.finish(&release), due);
    QVERIFY(!timer.finish(&release));
    timer.start(&press);
    timer.stop();
    QVERIFY(!timer.finish(&release));
    timer.start(&press);
    timer.stopTimeout();
    QCOMPARE(timer.finish(&release), due);
    timer.start(&press);
    timer.stopTimeout();
    timer.stop();
    QVERIFY(!timer.finish(&release));
}

static void pageContact(ReadingPage &page, const QPointingDevice *device, bool down,
                        quint32 timestamp, QPoint point)
{
    if (!device) {
        pointerEvent(&page, down ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease, timestamp,
                     point);
        return;
    }
    QEventPoint contact(0, down ? QEventPoint::Pressed : QEventPoint::Released, point,
                        page.mapToGlobal(point));
    QMutableEventPoint::setPosition(contact, point);
    QTouchEvent event(down ? QEvent::TouchBegin : QEvent::TouchEnd, device, Qt::NoModifier,
                      { contact });
    event.setTimestamp(timestamp);
    QApplication::sendEvent(&page, &event);
}

// The timer can run before a queued release. Replay both orders without sleeping.
void ReaderUiTests::holdReleaseTime_data()
{
    QTest::addColumn<bool>("touch");
    QTest::addColumn<bool>("select");
    QTest::addColumn<quint32>("down");
    QTest::addColumn<quint32>("up");
    QTest::addColumn<bool>("timeout");
    QTest::addColumn<bool>("tap");
    for (bool touch : { false, true }) {
        for (bool select : { false, true }) {
            const auto prefix =
                    QByteArray(touch ? "touch-" : "mouse-") + (select ? "selection-" : "hold-");
            const auto row = [&](const char *name, quint32 down, quint32 up, bool timeout,
                                 bool tap) {
                QTest::newRow((prefix + name).constData())
                        << touch << select << down << up << timeout << tap;
            };
            row("short", 10000, 10085, true, true);
            row("before-threshold", 10000, 11499, true, true);
            row("threshold", 10000, 11500, true, false);
            row("queued-hold", 10000, 11500, false, false);
            row("missing-press", 0, 10085, false, true);
            row("no-clock", 0, 0, true, false);
            row("wrapped-tap", 0xfffffff0u, 69, true, true);
        }
    }
}

void ReaderUiTests::holdReleaseTime()
{
    QFETCH(bool, touch);
    QFETCH(bool, select);
    QFETCH(quint32, down);
    QFETCH(quint32, up);
    QFETCH(bool, timeout);
    QFETCH(bool, tap);
    ReadingPage page(nullptr, [] { });
    page.resize(600, 800);
    page.setLongPressDuration(1500);
    page.setAnnotationInputEnabled(select);
    int taps = 0, holds = 0, starts = 0, finishes = 0;
    page.tapped = [&](QPoint) { ++taps; };
    page.held = [&](QPoint) { ++holds; };
    page.annotationDragStarted = [&](QPoint, int) {
        ++starts;
        return true;
    };
    page.annotationDragFinished = [&](ReadingPage::DragEnd reason) {
        ++finishes;
        if (reason == ReadingPage::DragEnd::Released)
            ++holds;
    };
    const QPoint point(500, 400);
    const std::unique_ptr<QPointingDevice> device(touch ? QTest::createTouchDevice() : nullptr);
    pageContact(page, device.get(), true, down, point);
    auto *timer = page.findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(timer && timer->isActive());
    if (timeout) {
        QTimerEvent event(timer->id());
        QCoreApplication::sendEvent(timer, &event);
        QVERIFY(!timer->isActive());
        QCOMPARE(starts, int(select));
    }
    pageContact(page, device.get(), false, up, point);
    QCOMPARE(taps, int(tap));
    QCOMPARE(holds, int(!tap));
    QCOMPARE(starts, finishes);

    // A busy reader can decline to start the preview. Only a hold is consumed.
    if (select && timeout) {
        page.annotationDragStarted = [](QPoint, int) { return false; };
        pageContact(page, device.get(), true, down, point);
        QTimerEvent event(timer->id());
        QCoreApplication::sendEvent(timer, &event);
        pageContact(page, device.get(), false, up, point);
        QCOMPARE(taps, 2 * int(tap));
        QCOMPARE(starts, finishes);
    }
}

// Checks that invalidating a hold target preserves duration, movement and cancellation rules for both input paths.
void ReaderUiTests::holdInvalidatedTarget_data()
{
    QTest::addColumn<bool>("touch");
    QTest::addColumn<quint32>("pressed");
    QTest::addColumn<quint32>("released");
    QTest::addColumn<QPoint>("travel");
    QTest::addColumn<bool>("cancel");
    QTest::addColumn<int>("taps");
    QTest::addColumn<int>("swipes");
    for (bool touch : { false, true }) {
        const QByteArray prefix = touch ? "touch-" : "pointer-";
        const auto row = [&](const char *name, quint32 press, quint32 release, QPoint travel,
                             bool cancel, int taps, int swipes) {
            QTest::newRow((prefix + name).constData())
                    << touch << press << release << travel << cancel << taps << swipes;
        };
        row("short", 1000, 1499, {}, false, 1, 0);
        row("threshold", 1000, 1500, {}, false, 0, 0);
        row("queued-long", 1000, 1709, {}, false, 0, 0);
        row("wrapped", 0xfffffff0u, 0x2b5u, {}, false, 0, 0);
        row("jitter", 1000, 1709, { 10, 10 }, false, 0, 0);
        row("moved", 1000, 1709, { 50, 0 }, false, 0, 0);
        row("swipe", 1000, 1709, { -180, 0 }, false, 0, 1);
        row("cancel", 1000, 1709, {}, true, 0, 0);
    }
}

// Checks that a stale long hold never navigates or selects old text and that the next hold still works.
void ReaderUiTests::holdInvalidatedTarget()
{
    QFETCH(bool, touch);
    QFETCH(quint32, pressed);
    QFETCH(quint32, released);
    QFETCH(QPoint, travel);
    QFETCH(bool, cancel);
    QFETCH(int, taps);
    QFETCH(int, swipes);
    ui::setDensity(300);
    ReadingPage page(nullptr, [] { });
    page.resize(600, 800);
    int actualTaps = 0, actualSwipes = 0, holds = 0, images = 0;
    page.tapped = [&](QPoint) { ++actualTaps; };
    page.swiped = [&](int) { ++actualSwipes; };
    page.held = [&](QPoint) { ++holds; };
    page.imageHeld = [&](QPoint) {
        ++images;
        return false;
    };
    const std::unique_ptr<QPointingDevice> device(touch ? QTest::createTouchDevice() : nullptr);
    const QPoint point(300, 400);
    pageContact(page, device.get(), true, pressed, point);
    page.invalidateHoldTarget();
    page.invalidateHoldTarget(); // Repeated frame notifications must not change the outcome.
    if (cancel) {
        QTouchEvent event(QEvent::TouchCancel, device.get());
        QApplication::sendEvent(&page, &event);
    }
    pageContact(page, device.get(), false, released, point + travel);
    QCOMPARE(actualTaps, taps);
    QCOMPARE(actualSwipes, swipes);
    QCOMPARE(holds, 0);
    QCOMPARE(images, 0);
    pageContact(page, device.get(), true, 3000, point);
    pageContact(page, device.get(), false, 3709, point);
    QCOMPARE(holds, 1);
    QCOMPARE(images, 1);
    QCOMPARE(actualTaps, taps);
    QCOMPARE(actualSwipes, swipes);
}

// Checks that source time, not a timeout during blocked painting, decides an invalidated hold.
void ReaderUiTests::holdInvalidationStopsTimer()
{
    ReadingPage page(nullptr, [] { });
    page.resize(600, 800);
    int taps = 0, holds = 0;
    page.tapped = [&](QPoint) { ++taps; };
    page.held = [&](QPoint) { ++holds; };
    auto *timer = page.findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(timer);
    QSignalSpy fired(timer, &QTimer::timeout);
    timer->setInterval(20);
    pointerEvent(&page, QEvent::MouseButtonPress, 1000, { 300, 400 });
    page.invalidateHoldTarget();
    QVERIFY(!fired.wait(50));
    pointerEvent(&page, QEvent::MouseButtonRelease, 1010, { 300, 400 });
    QCOMPARE(taps, 1);
    pointerEvent(&page, QEvent::MouseButtonPress, 2000, { 300, 400 });
    page.invalidateHoldTarget();
    pointerEvent(&page, QEvent::MouseButtonRelease, 2030, { 300, 400 });
    QCOMPARE(taps, 1);
    QCOMPARE(holds, 0);

    // The target may also change after the timer fires, with or without a draft.
    page.canPreviewHold = [] { return false; };
    int starts = 0;
    page.annotationDragStarted = [&](QPoint, int) {
        ++starts;
        return true;
    };
    for (bool selection : { false, true }) {
        page.setAnnotationInputEnabled(selection);
        const int before = taps;
        for (ulong duration : { 10u, 30u }) {
            pointerEvent(&page, QEvent::MouseButtonPress, 3000, { 300, 400 });
            QTimerEvent timeout(timer->id());
            QCoreApplication::sendEvent(timer, &timeout);
            page.invalidateHoldTarget();
            pointerEvent(&page, QEvent::MouseButtonRelease, 3000 + duration, { 300, 400 });
            QCOMPARE(taps, before + 1);
            QCOMPARE(holds, 0);
            QCOMPARE(starts, 0);
        }
    }

    // A real hold can start a drag on the first move past the threshold.
    pointerEvent(&page, QEvent::MouseButtonPress, 4000, { 300, 400 });
    QTimerEvent timeout(timer->id());
    QCoreApplication::sendEvent(timer, &timeout);
    pointerEvent(&page, QEvent::MouseMove, 4010, { 301, 400 });
    QCOMPARE(starts, 0);
    pointerEvent(&page, QEvent::MouseMove, 4030, { 390, 400 });
    QCOMPARE(starts, 1);
    pointerEvent(&page, QEvent::MouseButtonRelease, 4040, { 390, 400 });
    QCOMPARE(starts, 1);
}

// Checks that touching a text field gives it focus, and that touching a button leaves it there.
void ReaderUiTests::canvasTouchFocusesTextField()
{
    auto *surface = new QWidget;
    auto *layout = new QVBoxLayout(surface);
    auto *line = new QLineEdit(surface);
    auto *text = new QTextEdit(surface);
    auto *button = new QPushButton("Icon", surface);
    for (QWidget *widget : { static_cast<QWidget *>(line), static_cast<QWidget *>(text),
                             static_cast<QWidget *>(button) })
        layout->addWidget(widget);
    Canvas canvas(surface, { 400, 400 });
    canvas.resize(400, 400);
    canvas.show();
    canvas.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&canvas));
    button->setFocus();
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    const auto touch = [&](QWidget *widget) {
        const QPoint point = canvas.mapFromScene(widget->mapTo(surface, widget->rect().center()));
        for (const auto type : { QEvent::TouchBegin, QEvent::TouchEnd }) {
            QEventPoint contact(
                    0, type == QEvent::TouchBegin ? QEventPoint::Pressed : QEventPoint::Released,
                    point, canvas.viewport()->mapToGlobal(point));
            QMutableEventPoint::setPosition(contact, point);
            QTouchEvent event(type, device.get(), Qt::NoModifier, { contact });
            QApplication::sendEvent(canvas.viewport(), &event);
        }
    };
    touch(line);
    QVERIFY(line->hasFocus());
    touch(text);
    QVERIFY(text->hasFocus());
    touch(button);
    QVERIFY(text->hasFocus());
}

void ReaderUiTests::holdTimerDoesNotRepeatOnRelease()
{
    ui::HoldTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(20);
    QSignalSpy fired(&timer, &QTimer::timeout);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(), QPointF(), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(), QPointF(), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    press.setTimestamp(1000);
    release.setTimestamp(2000);
    timer.start(&press);
    QTRY_COMPARE(fired.size(), 1);
    QVERIFY(!timer.finish(&release));
}

// Checks that clicking or pressing Space on the selected font keeps it checked, and that the help cell never becomes selected.
void ReaderUiTests::fontSelectionDoesNotToggle_data()
{
    variants();
}

void ReaderUiTests::fontSelectionDoesNotToggle()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    host.resize(ui::px(1072), ui::px(1448));
    ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
    ChoiceScreen picker(&host);
    picker.setFontGeometry(QRect(0, 0, host.width(), picker.fontPanelHeight()));
    QString current = "Libron";
    int changes = 0;
    picker.selected = [&](const QString &face) {
        if (face == current)
            return;
        current = face;
        ++changes;
        picker.selectValue(face);
    };
    host.show();
    Choice help{ "Aa", "", "fontHelp" };
    help.placeholder = true;
    picker.showChoices("Font",
                       { { "Publisher Fonts", "", "publisherFont" },
                         { "Libron", "Libron", "libronFont" },
                         help },
                       current, ChoiceScreen::Mode::Fonts);
    auto *libron = picker.findChild<QPushButton *>("libronFont");
    auto *publisher = picker.findChild<QPushButton *>("publisherFont");
    QVERIFY(libron && publisher);
    QVERIFY(libron->isChecked());
    for (int repeat = 0; repeat < 2; ++repeat) {
        QTest::mouseClick(libron, Qt::LeftButton);
        QCOMPARE(current, QString("Libron"));
        QVERIFY(libron->isChecked());
        QVERIFY(!publisher->isChecked());
        QCOMPARE(changes, 0);
    }
    QTest::mouseClick(publisher, Qt::LeftButton);
    QCOMPARE(current, QString());
    QCOMPARE(changes, 1);
    QVERIFY(publisher->isChecked());
    QVERIFY(!libron->isChecked());
    QTest::mouseClick(publisher, Qt::LeftButton);
    QCOMPARE(current, QString());
    QVERIFY(publisher->isChecked());
    QCOMPARE(changes, 1);
    QTest::keyClick(publisher, Qt::Key_Space);
    QVERIFY(publisher->isChecked());
    QCOMPARE(changes, 1);
    QTest::mouseClick(picker.findChild<QPushButton *>("fontHelp"), Qt::LeftButton);
    QVERIFY(publisher->isChecked());
    QVERIFY(!picker.findChild<QPushButton *>("fontHelp")->isChecked());
}

void ReaderUiTests::fontHoldCancellation_data()
{
    variants();
}

void ReaderUiTests::fontHoldCancellation()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    QWidget host;
    host.resize(ui::px(1072), ui::px(1448));
    ui::applyReaderPalette(&host, ui::readerPalette(host.palette(), dark));
    ChoiceScreen picker(&host);
    picker.setFontGeometry(QRect(0, 0, host.width(), picker.fontPanelHeight()));
    int selected = 0, defaults = 0;
    picker.selected = [&](const QString &) { ++selected; };
    QString requestedFace;
    bool instructions = false;
    picker.defaultRequested = [&](const QString &face, bool help) {
        ++defaults;
        requestedFace = face;
        instructions = help;
    };
    host.show();
    picker.showChoices("Font", { { "Libron", "Libron", "holdFont" } }, {},
                       ChoiceScreen::Mode::Fonts);
    QCoreApplication::processEvents();
    auto *cell = picker.findChild<QPushButton *>("holdFont");
    QVERIFY(cell && cell->isVisible());
    const auto point = cell->rect().center();
    pointerEvent(cell, QEvent::MouseButtonPress, 1000, point);
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(cell, &cancel);
    pointerEvent(cell, QEvent::MouseButtonRelease, 2000, point);
    QCOMPARE(selected, 0);
    QCOMPARE(defaults, 0);
    QVERIFY(!cell->isDown());
    pointerEvent(cell, QEvent::MouseButtonPress, 3000, point);
    pointerEvent(cell, QEvent::MouseButtonRelease, 3085, point);
    QCOMPARE(selected, 1);
    QCOMPARE(defaults, 0);
    pointerEvent(cell, QEvent::MouseButtonPress, 4000, point);
    pointerEvent(cell, QEvent::MouseButtonRelease, 5000, point);
    QCOMPARE(selected, 1);
    QCOMPARE(defaults, 1);
    pointerEvent(cell, QEvent::MouseButtonRelease, 5100, point);
    QCOMPARE(defaults, 1);
    Choice help{ "Aa", "", "fontHelp" };
    help.placeholder = true;
    picker.showChoices("Font", { { "Publisher Fonts", "", "publisherFont" }, help }, {},
                       ChoiceScreen::Mode::Fonts);
    cell = picker.findChild<QPushButton *>("publisherFont");
    QVERIFY(cell && cell->isVisible());
    pointerEvent(cell, QEvent::MouseButtonPress, 6000, cell->rect().center());
    pointerEvent(cell, QEvent::MouseButtonRelease, 7000, cell->rect().center());
    QCOMPARE(defaults, 2);
    QVERIFY(requestedFace.isEmpty());
    QVERIFY(!instructions);
    QCOMPARE(selected, 1);
    QTest::mouseClick(picker.findChild<QPushButton *>("fontHelp"), Qt::LeftButton);
    QCOMPARE(defaults, 3);
    QVERIFY(instructions);
    QCOMPARE(selected, 1);
}

void ReaderUiTests::holdCallbackCanDeleteReader()
{
    QPointer<ReadingPage> page = new ReadingPage(nullptr, [] { });
    page->resize(600, 800);
    page->show();
    page->held = [page](QPoint) { delete page.data(); };
    pointerEvent(page, QEvent::MouseButtonPress, 1000, QPoint(300, 400));
    pointerEvent(page, QEvent::MouseButtonRelease, 2000, QPoint(300, 400));
    QVERIFY(!page);
}
