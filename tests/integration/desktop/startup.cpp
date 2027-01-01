#include "app/reader/navigation/return_button.h"
#include "ui/controls/buttons/button.h"
#include "suite.h"
#include "ui/style/widget_theme.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::reading_data()
{
    variants();
}

void DesktopTests::reading()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader);
    QVERIFY(fixture.clockReads.load() > 0);
    QVERIFY(reader->automation().benchmarkState().isEmpty());
    QVERIFY(!reader->automation().benchmarkCommand(1, 0));
    QVERIFY(!reader->automation().benchmarkCommand(3, 0));
    QCOMPARE(kobalt::ui::WidgetTheme::locallyDark(reader), dark);
    const auto bookPages = [&] {
        const auto state = fixture.state();
        return state.value(state.contains("book_fraction") ? "rough_pages" : "pages").toInt();
    };
    QTRY_VERIFY_WITH_TIMEOUT(bookPages() > 2, 30000);
    openPrologueBody(fixture);
    QVERIFY(hasText(reader->findChild<QWidget *>("readingPage")->grab().toImage()));
    QVERIFY(fixture.turnPage(1));
    const auto position = fixture.state().value("position").toString();
    QVERIFY(!position.isEmpty());
    QVERIFY(fixture.click(reader->findChild<QWidget *>("readingPage")));
    auto *exit = reader->findChild<QPushButton *>("readingMenuReturn");
    QTRY_VERIFY(exit->isVisible());
    QVERIFY(dynamic_cast<ui::Button *>(exit));
    QCOMPARE(exit->accessibleName(), strings::get("library.exit_to_library"));
    QVERIFY(exit->width() > int(ui::metrics::chrome::cellWidth));
    QVERIFY(exit->findChildren<QPushButton *>().isEmpty());
    auto *returnTitle = reader->findChild<QLabel *>("readingMenuReturnTitle");
    QVERIFY(returnTitle && returnTitle->isVisible());
    QCOMPARE(returnTitle->text(), strings::get("library.exit_to_library"));
    QCOMPARE(returnTitle->parentWidget(), exit);
    QVERIFY(returnTitle->testAttribute(Qt::WA_TransparentForMouseEvents));
    QCOMPARE(returnTitle->height(), exit->height());
    const auto checkCaption = [dark](QPushButton *button, QLabel *title) {
        QVERIFY(title);
        const auto caption = title->text();
        const auto buttonImage = button->grab().toImage();
        const auto arrow =
                returnInkBounds(buttonImage, QRect(0, 0, title->x(), button->height()), dark);
        const auto textArea = title->contentsRect().translated(title->pos());
        const auto word = returnInkBounds(buttonImage, textArea, dark);
        const auto firstLetter = returnInkBounds(
                buttonImage,
                QRect(textArea.left(), 0, ui::interfaceTextWidth(caption.left(1), title->font()),
                      button->height()),
                dark);
        QVERIFY(!arrow.isEmpty() && !word.isEmpty() && !firstLetter.isEmpty());
        const int expectedGap = qRound(6 * ui::density() / 72.0);
        QVERIFY(qAbs(word.left() - arrow.right() - 1 - expectedGap) <= 2);
        QVERIFY(qAbs(arrow.top() + arrow.bottom() - (button->height() - 1)) <= 1);
        const int capHeight = ui::interfaceInkBounds(QStringLiteral("H"), title->font()).height();
        const int xHeight = ui::interfaceInkBounds(QStringLiteral("x"), title->font()).height();
        const int lift = qRound((capHeight - xHeight) / 8.0);
        QVERIFY2(qAbs(firstLetter.top() + firstLetter.bottom() + 2 * lift - arrow.top()
                      - arrow.bottom())
                         <= 3,
                 qPrintable(QString("%1 capital %2..%3, arrow %4..%5")
                                    .arg(caption)
                                    .arg(firstLetter.top())
                                    .arg(firstLetter.bottom())
                                    .arg(arrow.top())
                                    .arg(arrow.bottom())));
    };
    checkCaption(exit, returnTitle);
    // The button sets the arrow gap from the caption's ink when it is constructed.
    for (const auto &caption : { strings::get("reader.exit"), strings::get("common.back") }) {
        kobalt::reader::ReturnButton button(caption, exit->parentWidget());
        button.resize(button.sizeHint().width(), exit->height());
        button.show();
        checkCaption(&button, button.findChild<QLabel *>("readingMenuReturnTitle"));
    }
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    QVERIFY(canvas);
    const auto point = preset == 2
            ? QPoint(int(ui::metrics::chrome::cellWidth) / 2, exit->height() / 2)
            : returnTitle->mapTo(exit, returnTitle->rect().center());
    const auto target = canvas->mapFromScene(exit->mapTo(reader, point));
    const auto normal = exit->grab().toImage();
    QCOMPARE(normal.pixelColor(5, 5), ui::themeColors(dark).paper);
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, target);
    QTRY_VERIFY(exit->isDown());
    const auto pressed = exit->grab().toImage();
    QCOMPARE(pressed.pixelColor(5, 5), ui::themeColors(dark).ink);
    QCOMPARE(pressed.pixelColor(int(ui::metrics::chrome::cellWidth) + 5, 5),
             ui::themeColors(dark).ink);
    QVERIFY(visibleReturnCaption(pressed, returnTitle, ui::themeColors(dark).paper));
    QCOMPARE(pressed.pixelColor(int(ui::metrics::chrome::cellWidth) - 1, 5),
             ui::themeColors(dark).ink);
    QCOMPARE(pressed.pixelColor(pressed.width() - 1, 5), exit->palette().color(QPalette::Mid));
    QVERIFY(pressed != normal);
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, target);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QCOMPARE(fixture.state().value("position").toString(), position);
    auto *reopened = fixture.window.readerWindow();
    QVERIFY(reopened);
    QVERIFY(fixture.click(reopened->findChild<QWidget *>("readingPage")));
    auto *again = reopened->findChild<QPushButton *>("readingMenuReturn");
    QTRY_VERIFY(again && again->isVisible());
    QVERIFY(again->updatesEnabled());
    QCOMPARE(again->grab().toImage().pixelColor(5, 5), ui::themeColors(dark).paper);
}

// Live polling must not write the explicit checkpoint report.
void DesktopTests::pollingWithoutCheckpoint()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader);
    QTRY_VERIFY(!reader->automation().inspect().value("busy").toBool());
    reader->checkpoint();
    QVERIFY(storage::drainWriterThread());
    QVERIFY(storage::readJson(fixture.paths.stateReport).contains("page"));
    QVERIFY(QFile::remove(fixture.paths.stateReport));
    QSemaphore entered, release;
    storage::RecordWriter blocker;
    const auto unblock = qScopeGuard([&] { release.release(); });
    blocker.post(
            [&] {
                entered.release();
                return release.tryAcquire(1, 5000);
            },
            {});
    QVERIFY(entered.tryAcquire(1, 5000));
    QCOMPARE(fixture.state().value("page"), reader->automation().inspect().value("page"));
    QVERIFY(!blocker.idle());
    release.release();
    QVERIFY(storage::drainWriterThread());
    QVERIFY(!QFile::exists(fixture.paths.stateReport));
}

// Reject missing captures in either direction.
void DesktopTests::hostileCaptureSets()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QJsonObject a{ { "file", "a.png" }, { "sha256", "a" } };
    const QJsonObject b{ { "file", "b.png" }, { "sha256", "b" } };
    QVERIFY(storage::writeJson(dir.filePath("manifest.json"), { { "images", QJsonArray{ a } } }));
    const auto compare = [&](const QJsonArray &images) {
        return test::hostileDifferences(dir.path(), dir.filePath("hostile"), images);
    };
    QVERIFY(compare({ a }).isEmpty());
    QCOMPARE(compare({ a, b }), QStringList{ "b.png: no normal capture" });
    QCOMPARE(compare({}), QStringList{ "a.png: no hostile capture" });
}

// Checks that a book marked finished in the Library reopens at the start and then resumes normally.
void DesktopTests::restartFinishedBooks()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.state().value("page").toInt() > 0);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    start->library()->markBook(QFileInfo(book).absoluteFilePath(), library::Book::Mark::Finished);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("page").toInt(), 0);
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("page").toInt() > 0);
    const auto position = fixture.state().value("position").toString();
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position").toString(), position);
}

void DesktopTests::formattingWarning()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    formattingWarningTour(fixture);
}

void DesktopTests::memoryLimitWarning()
{
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setOverride(2);
    renderingMode::setBuildQuietMilliseconds(0);
    const auto restore = qScopeGuard([quiet] {
        setMemorySampleProvider({});
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    {
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 250 * 1024, 200 * 1024 }; });
        Fixture fixture;
        QVERIFY(fixture.prepared);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationChapters"));
        QVERIFY(!fixture.visible("memoryLimitWarning"));
    }
    {
        Fixture fixture;
        QVERIFY(fixture.prepared);
        memoryLimitWarningTour(fixture);
        // Dismissing the warning persists for this book across reopenings.
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 100 * 1024, 300 * 1024 }; });
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.readerWindow()->close();
        QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 10000);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 10000);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationChapters"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_memory_limited").toBool(),
                                 10000);
        QVERIFY(!fixture.visible("memoryLimitWarning"));

        // Dismissing the warning leaves Navigate in chapter mode.
        QTRY_VERIFY(fixture.state().value("rough_pages").toInt() > 1);
        QVERIFY(fixture.press("navigationSeek"));
        QTRY_VERIFY(fixture.visible("bookPositionIndicator"));
        auto *track = fixture.widget("bookPositionIndicator");
        const QPoint last(track->width() - 2, track->height() / 2);
        const QPoint first(2, track->height() / 2);
        QVERIFY(fixture.click(track, last));
        QTRY_VERIFY(fixture.state().value("chapter_title").toString().startsWith("Epilogue"));
        QVERIFY(fixture.visible("bookPositionIndicator"));
        QVERIFY(fixture.drag(track, last, first));
        QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Title Page"));
        QVERIFY(fixture.visible("bookPositionIndicator"));
    }
}

void DesktopTests::errors()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy failed(&fixture.window, &desktop::Window::bookFailed);
    fixture.window.openBook(fixture.directory.path() + "/missing.epub");
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    fixture.window.openBook(book);
    fixture.window.close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    QVERIFY(!fixture.window.isVisible());
}

void DesktopTests::features()
{
    cancelledAppearancePreview();
    if (QTest::currentTestFailed())
        return;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    tour(fixture, {}, false);
}
