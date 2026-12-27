#include "reader_ui.h"
#include "app/library/library_view.h"
#include "library/library_store.h"
#include "engine/types.h"
#include "hosts/android/canvas_refresh.h"
#include "hosts/android/services.h"
#include "hosts/shared/start_screen.h"
#include "hosts/shared/window_geometry.h"
#include "tests/support/host_presentation.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QDialog>
#include <QStackedLayout>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <memory>

using namespace kobalt;

// Checks BOOX app canvases: Library and opening frames, retries after rejected submissions, and pause and resume.
void ReaderUiTests::booxAppCanvases_data()
{
    variants();
}

void ReaderUiTests::booxAppCanvases()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    ui::setDensity(ppi);
    // At 2x density, the top inset belongs to the window, outside the reader.
    {
        shell::WidgetCanvas canvas(nullptr);
        canvas.resize(400, 600);
        canvas.setEdgeRules(10);
        auto *content = new QWidget;
        content->resize(800, 1160);
        canvas.setContent(content);
        canvas.setSceneRect(content->rect());
        canvas.setTransform(QTransform::fromScale(0.5, 0.5));
        canvas.show();
        QCOMPARE(android::keyboardBounds(content, QRect(0, 820, 800, 380), 2),
                 QRect(0, 800, 800, 380));
        // A 420 dpi phone reports the keyboard in pixels. Keep the fractional
        // origin until the last conversion, even if an inset arrives later.
        constexpr qreal ratio = 2.625;
        canvas.setTransform(QTransform::fromScale(1 / ratio, 1 / ratio));
        const QRect pixels(0, 1049, 1050, 526);
        QCOMPARE(android::keyboardBounds(content, pixels, ratio), QRect(0, 1022, 1050, 527));
        canvas.setEdgeRules(8);
        QCOMPARE(android::keyboardBounds(content, pixels, ratio), QRect(0, 1028, 1050, 526));
        QVERIFY(android::keyboardBounds(content, {}, 2).isEmpty());
    }
    QTemporaryDir directory;
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    bool available = false;
    bool targetAvailable = true;
    int rejected = 0;
    QVector<android::RefreshFrame> frames;
    shell::StartScreen start(test::makeHostPresentation, store, {}, nullptr, {},
                             QGraphicsItem::NoCache);
    start.setDark(dark);
    start.resize(600, 800);
    auto attach = [&](shell::WidgetCanvas *canvas) {
        new android::CanvasRefresh(
                canvas, [&] { return available; },
                [&](const auto &frame) {
                    if (!targetAvailable) {
                        ++rejected;
                        return false;
                    }
                    frames.append(frame);
                    return available;
                });
        // The windowless platform does not activate an Android activity.
        qApp->applicationStateChanged(Qt::ApplicationActive);
    };
    attach(start.libraryCanvas());
    start.show();
    QTest::qWait(30);
    QVERIFY(frames.isEmpty());
    available = true;
    start.libraryCanvas()->viewport()->repaint();
    QTRY_VERIFY(!frames.isEmpty());
    QVERIFY(frames.last().clean);
    QVERIFY(frames.last().textPixels.isEmpty());
    frames.clear();
    start.libraryCanvas()->viewport()->repaint(QRect(20, 20, 30, 30));
    QCOMPARE(frames.size(), 1);
    QVERIFY(!frames.first().clean);
    QVERIFY(!frames.first().text);
    // Loading progress uses the same Surface transport, including a second open.
    for (int cycle = 0; cycle < 2; ++cycle) {
        start.showOpening();
        auto *opening = start.openingCanvas();
        QVERIFY(opening);
        attach(opening);
        QCoreApplication::processEvents();
        frames.clear();
        opening->viewport()->repaint();
        QVERIFY(!frames.isEmpty());
        QVERIFY(!frames.last().text);
        QVERIFY(frames.last().textPixels.isEmpty());
        QCOMPARE(opening->content->size(), opening->pixelSize());
        auto *dialog = opening->content->findChild<QDialog *>("opening");
        QVERIFY(dialog);
        QVERIFY(!dialog->isWindow());
        QVERIFY(!dialog->windowHandle());
        QCOMPARE(dialog->geometry(), opening->content->rect());
        for (const auto *name : { "openingBrand", "openingLabel", "openingProgress" }) {
            const auto *item = dialog->findChild<QWidget *>(name);
            QVERIFY(item);
            QVERIFY(dialog->rect().contains(item->geometry()));
        }
        frames.clear();
        start.setProgress(70, OpeningStage::Ready);
        QTRY_VERIFY(!frames.isEmpty());
        for (const auto &frame : frames) {
            QVERIFY(!frame.text);
            QVERIFY(frame.textPixels.isEmpty());
        }
        frames.clear();
        start.showLibrary();
        QTRY_VERIFY(!frames.isEmpty());
        QVERIFY(frames.first().clean);
        QTest::qWait(80);
        QCOMPARE(std::count_if(frames.begin(), frames.end(),
                               [](const auto &frame) { return frame.clean; }),
                 1);
    }
    // The Surface can disappear while Android restores the system bars.
    // Its return must retry the clean frame without requiring another tap.
    for (bool backgrounded : { false, true }) {
        start.hide();
        QCoreApplication::processEvents();
        frames.clear();
        rejected = 0;
        targetAvailable = false;
        start.show();
        QTRY_VERIFY(rejected > 0);
        QTest::qWait(100);
        QVERIFY(frames.isEmpty());
        if (backgrounded) {
            // Keep the canvas visible, as Android can do while suspended.
            qApp->applicationStateChanged(Qt::ApplicationInactive);
            const int beforePause = rejected;
            start.libraryCanvas()->viewport()->repaint(QRect(20, 20, 30, 30));
            const bool stopped = rejected == beforePause;
            targetAvailable = true;
            start.libraryCanvas()->viewport()->repaint(QRect(20, 20, 30, 30));
            const bool held = frames.isEmpty();
            qApp->applicationStateChanged(Qt::ApplicationActive);
            QVERIFY(stopped);
            QVERIFY(held);
        } else {
            targetAvailable = true;
        }
        QTRY_COMPARE_WITH_TIMEOUT(frames.size(), 1, 1000);
        QVERIFY(frames.first().clean);
        QTest::qWait(100);
        QCOMPARE(frames.size(), 1);
        start.libraryCanvas()->viewport()->repaint(QRect(20, 20, 30, 30));
        QCOMPARE(frames.size(), 2);
        QVERIFY(!frames.last().clean);
    }
    // Damage first received while inactive must also reach the Surface on resume.
    frames.clear();
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    start.libraryCanvas()->viewport()->repaint(QRect(20, 20, 30, 30));
    const bool queued = frames.isEmpty();
    qApp->applicationStateChanged(Qt::ApplicationActive);
    QVERIFY(queued);
    QTRY_COMPARE_WITH_TIMEOUT(frames.size(), 1, 1000);
    QVERIFY(!frames.first().clean);
    // A rejected text frame must keep its mode without assigning REGAL
    // to unrelated UI damage that arrives before the Surface recovers.
    frames.clear();
    rejected = 0;
    targetAvailable = false;
    auto *canvas = start.libraryCanvas();
    canvas->content->setProperty("boox_text_frame", true);
    canvas->viewport()->repaint(QRect(20, 20, 30, 30));
    QVERIFY(rejected > 0);
    canvas->viewport()->repaint(QRect(100, 100, 30, 30));
    QVERIFY(frames.isEmpty());
    targetAvailable = true;
    QTRY_COMPARE_WITH_TIMEOUT(frames.size(), 2, 1000);
    QVERIFY(frames.first().text);
    QVERIFY(!frames.first().clean);
    QCOMPARE(frames.first().textPixels, frames.first().screenPixels);
    QVERIFY(!frames.last().text);
    QVERIFY(!frames.last().clean);
    QVERIFY(frames.last().textPixels.isEmpty());
    QVERIFY((frames.first().screenPixels & frames.last().screenPixels).isEmpty());
    QTest::qWait(100);
    QCOMPARE(frames.size(), 2);
}

// Checks the reader-to-Library handoff with one clean reveal, including when the status bar stays hidden.
void ReaderUiTests::booxLibraryHandoff_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("ppi");
    QTest::addColumn<bool>("hiddenStatusBar");
    for (bool dark : { false, true })
        for (int ppi : { 300, 212 }) {
            const auto name = QString("%1-%2").arg(dark ? "dark" : "light").arg(ppi);
            QTest::newRow(qPrintable(name)) << dark << ppi << false;
        }
    QTest::newRow("hidden-status-bar") << false << 300 << true;
}

void ReaderUiTests::booxLibraryHandoff()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    QFETCH(bool, hiddenStatusBar);
    ui::setDensity(ppi);
    QTemporaryDir directory;
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    QVector<android::RefreshFrame> frames;
    QWidget window;
    auto *layout = new QStackedLayout(&window);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *reader = new QWidget;
    reader->setAutoFillBackground(true);
    auto palette = reader->palette();
    palette.setColor(QPalette::Window, QColor(80, 90, 100));
    reader->setPalette(palette);
    auto *start = new shell::StartScreen(test::makeHostPresentation, store, {}, nullptr, {},
                                         QGraphicsItem::NoCache);
    start->setDark(dark);
    layout->addWidget(reader);
    layout->addWidget(start);
    window.resize(600, 800);
    window.show();
    QCoreApplication::processEvents();
    new android::CanvasRefresh(
            start->libraryCanvas(), [] { return true; },
            [&](const auto &frame) {
                frames.append(frame);
                return true;
            });
    shell::SurfaceHandoff handoff(window);
    const auto previous = window.grab().toImage();
    QVector<android::RefreshFrame> heldFrames;
    handoff.hold([&](shell::WidgetCanvas *surface) {
        new android::CanvasRefresh(
                surface, [] { return true; },
                [&](const auto &frame) {
                    heldFrames.append(frame);
                    return true;
                },
                false);
    });
    QVERIFY(!heldFrames.isEmpty());
    for (const auto &frame : heldFrames)
        QVERIFY(!frame.clean);
    // Reader deletion can precede asynchronous resource cleanup.
    delete reader;
    start->showLibrary();
    QCoreApplication::processEvents();
    QVERIFY(handoff.active());
    QVERIFY(window.updatesEnabled());
    QVERIFY(frames.isEmpty());
    QCOMPARE(window.grab().toImage(), previous);
    QVERIFY(!handoff.present(false));
    // Android reports final content bounds before Qt applies its insets.
    const auto ratio = window.devicePixelRatioF();
    const QSize expected(qRound(window.width() * ratio), qRound((window.height() - 85) * ratio));
    QVERIFY(!shell::contentFitsSurface(window, expected));
    QVERIFY(!shell::contentFitsSurface(window, {}));
    using Step = shell::LibraryHandoffStep;
    const auto limit = shell::libraryGeometryLimitMs;
    QCOMPARE(shell::libraryHandoffStep(false, limit - 1, window.contentsRect().size(), {}),
             Step::Wait);
    // Android can restore only the bottom bar. Use those insets at the deadline.
    window.setContentsMargins(0, hiddenStatusBar ? 0 : 44, 0, 41);
    QVERIFY(shell::contentFitsSurface(window, expected) == !hiddenStatusBar);
    const auto content = window.contentsRect().size();
    const auto step =
            shell::libraryHandoffStep(!hiddenStatusBar, hiddenStatusBar ? limit : 0, content, {});
    QCOMPARE(step, hiddenStatusBar ? Step::Present : Step::Prepare);
    if (!hiddenStatusBar)
        QCOMPARE(shell::libraryHandoffStep(true, 16, content, content), Step::Present);
    layout->activate();
    QCoreApplication::processEvents();
    QVERIFY(frames.isEmpty());
    QCOMPARE(window.grab().toImage().pixelColor(window.width() / 2, window.height() / 2),
             previous.pixelColor(window.width() / 2, window.height() / 2));
    layout->setCurrentWidget(start);
    QVERIFY(handoff.present(true));
    QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty(), 1000);
    QVERIFY(frames.first().clean);
    QCOMPARE(start->geometry(), window.contentsRect());
    QCOMPARE(start->library()->size(), start->libraryCanvas()->pixelSize());
    QTest::qWait(80);
    const int count = frames.size();
    QVERIFY(!handoff.present(true));
    QTest::qWait(80);
    QCOMPARE(frames.size(), count);
}
