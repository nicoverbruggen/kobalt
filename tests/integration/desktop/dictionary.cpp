#include "support/dictionary_fixture.h"
#include "dictionaries/stardict.h"
#include "app/reader/navigation/link_panel.h"
#include "ui/controls/paged_text.h"
#include "suite.h"

#include "fixture.h"
#include "composition.h"

using namespace desktop_tests;

void DesktopTests::dictionaryReadingCards_data()
{
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("vertical");
    QTest::addColumn<bool>("customFont");
    QTest::newRow("horizontal") << 1 << false << false;
    QTest::newRow("vertical") << 1 << true << false;
    QTest::newRow("seven-inch-vertical") << 2 << true << false;
    QTest::newRow("phone") << 3 << false << false;
    QTest::newRow("phone-landscape") << 5 << true << false;
    QTest::newRow("custom-font") << 1 << false << true;
}

// Checks anchored and full-width layouts, paging and remembered size.
void DesktopTests::dictionaryReadingCards()
{
    QFETCH(int, preset);
    QFETCH(bool, vertical);
    QFETCH(bool, customFont);
    QVERIFY(ReadingCard::availableFor({ 1072, 1448 }, 300));
    QVERIFY(ReadingCard::availableFor({ 800, 600 }, 167));
    QVERIFY(!ReadingCard::availableFor({ 1050, 1320 }, 300));
    QVERIFY(!ReadingCard::availableFor({ 1800, 900 }, 300));
    checkReadingCards(preset, false, vertical, customFont);
    if (preset != 1 || vertical || customFont)
        return;

    QWidget surface;
    surface.resize(ui::px(1072), ui::px(1448));
    DictionaryPanel dictionary(&surface);
    LinkPanel footnote(&surface);
    LinkDetails note;
    note.kind = LinkKind::Footnote;
    note.html = QStringLiteral("<p>A footnote.</p>");
    // Short definitions shrink away from the selection. The chooser can still use the full card.
    const auto area = surface.rect();
    surface.show();
    dictionary.setCardMode(true, false);
    dictionary.setChoices({ { "first", "First" }, { "second", "Second" } });
    DictionaryResult result;
    result.received = true;
    result.dictionaryId = "first";
    const auto anchor = QRect(ui::px(100), ui::px(100), ui::px(60), ui::px(40));
    result.html = QStringLiteral("<p>A short definition.</p>").repeated(50);
    dictionary.open("word", result, anchor, false, 0, {}, area);
    const auto full = dictionary.geometry();
    auto *body =
            static_cast<ui::PagedText *>(dictionary.findChild<QWidget *>("dictionaryDefinition"));
    QVERIFY(body->pages() > 1);
    result.html = "<p>A short definition.</p>";
    dictionary.open("word", result, anchor, false, 0, {}, area);
    const auto compact = dictionary.geometry();
    QCOMPARE(compact.topLeft(), full.topLeft());
    QVERIFY(compact.height() < full.height());
    QCOMPARE(body->height(), body->contentHeight());
    const auto image = body->grab().toImage();
    // Include antialiased edges, even when they are lighter than mid-gray.
    QRect ink;
    const auto paper = image.pixel(0, 0);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.pixel(x, y) != paper)
                ink |= QRect(x, y, 1, 1);
    QVERIFY(!ink.isEmpty());
    QCOMPARE(ink.top(), image.height() - ink.bottom() - 1);
    auto *selector = dictionary.findChild<QPushButton *>("dictionarySelect");
    selector->click();
    QVERIFY(dictionary.rect().contains(
            dictionary.findChild<QWidget *>("dictionaryChoices")->geometry()));
    selector->click();
    QCOMPARE(dictionary.geometry(), compact);
    dictionary.reposition(anchor.translated(0, ui::px(1200)), area, false);
    QCOMPARE(dictionary.size(), compact.size());
    QVERIFY(dictionary.geometry().bottom() < anchor.top() + ui::px(1200));

    dictionary.setChoices({});
    DictionaryResult missing;
    missing.error = QStringLiteral("No dictionary installed.");
    dictionary.open("word", missing, anchor, false, 0, {}, area);
    QVERIFY(dictionary.height() < full.height());
    QCOMPARE(body->height(), body->contentHeight());
    dictionary.open("word", {}, anchor, false, 0, {}, area);
    QVERIFY(dictionary.height() < full.height());
    QCOMPARE(body->height(), body->contentHeight());

    // A selection filling the reading area leaves no room for an anchored card.
    for (const bool expanded : { false, true }) {
        dictionary.setCardMode(true, expanded);
        dictionary.open(QStringLiteral("Selection"), {}, area, false, 0, {}, area);
        QVERIFY(dictionary.findChild<QWidget *>("dictionaryResize")->isHidden());
        QVERIFY(!dictionary.findChild<QWidget *>("dictionaryClose")->isHidden());

        footnote.setCardMode(true, expanded);
        footnote.open(note, area, area);
        QVERIFY(footnote.findChild<QWidget *>("linkResize")->isHidden());
        QVERIFY(!footnote.findChild<QWidget *>("linkClose")->isHidden());
    }
}

// Checks that holding vertical Japanese text selects the glyph and opens the dictionary.
void DesktopTests::dictionaryVerticalJapaneseLookup()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    const QByteArray chapter =
            "<html xmlns='http://www.w3.org/1999/xhtml' xml:lang='ja'><head>"
            "<style>body{writing-mode:vertical-rl}p{text-indent:1em}</style></head>"
            "<body><p>これは縦書きの日本語です。<ruby>漢字<rt>かんじ</rt></ruby>を読みます。</p>"
            "<p>辞書で意味を調べます。</p></body></html>";
    test::EpubPackage package("Vertical Japanese lookup", "ja");
    package.version = "3.0";
    package.spine = { "vertical.xhtml" };
    package.spineAttributes = "page-progression-direction='rtl'";
    QVERIFY(writeBook(fixture.directory.path(), "vertical.epub",
                      test::epub({ { "vertical.xhtml", chapter } }, package)));
    const auto path = fixture.directory.path() + "/vertical.epub";
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    for (const auto *glyph : { "縦", "日", "漢", "辞" }) {
        const auto term = QString::fromUtf8(glyph);
        const auto point =
                fixture.coordinateQuery(path, QPoint(-1, -1), [term](EngineDocument &model) {
                    const auto hits = model.searchPage(term, model.page()).hits;
                    if (hits.size() != 1)
                        return QPoint(-1, -1);
                    const auto rects = model.rangeRects(hits.first().start, hits.first().end);
                    return rects.size() == 1 ? rects.first().center() : QPoint(-1, -1);
                });
        QVERIFY2(point.x() >= 0, glyph);
        QVERIFY2(fixture.selectWord(page, point + QPoint(0, page->topHeight())), glyph);
        QTRY_VERIFY(fixture.visible("dictionary"));
        auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
        QVERIFY(headword);
        QCOMPARE(headword->text(), term);
        QVERIFY(page->annotationContains(point));
        auto *editor = qobject_cast<QLineEdit *>(fixture.widget("dictionaryQuery"));
        QVERIFY(editor);
        const auto font = headword->font();
        QVERIFY(fixture.click(headword, QPoint(2, headword->height() / 2)));
        QTRY_VERIFY(editor->isVisible());
        QCOMPARE(editor->text(), term);
        QCOMPARE(editor->font().family(), font.family());
        QCOMPARE(editor->font().pixelSize(), font.pixelSize());
        QVERIFY(fixture.dismissDictionary());
        QVERIFY(fixture.dismissDictionary());
        QTRY_VERIFY(!fixture.visible("dictionary"));
    }
}

// Nested definition lookup keeps the book selection and restores the exact previous definition page.
void DesktopTests::dictionaryNestedLookup()
{
    class NestedDictionary final : public DictionaryService
    {
    public:
        QStringList queries;
        std::function<void()> duringLookup;

        QVector<DictionaryChoice> choices() const override
        {
            return { { "fixture", "English fixture", "en", true } };
        }

        bool select(const QString &, const QString &, QString *) override { return true; }

        DictionaryResult lookup(const QString &, const QString &word) override
        {
            queries.append(word);
            if (duringLookup)
                duringLookup();
            DictionaryResult result;
            result.word = word;
            result.dictionary = "English fixture";
            result.dictionaryId = "fixture";
            result.received = result.restored = true;
            if (word == "quartz")
                result.html = "<p>漢 missing</p>";
            else if (word != "missing")
                result.html = "<p>First page</p><p style='page-break-before:always'>"
                              "<a href='https://example.com'>qua<b>rtz</b></a></p>";
            return result;
        }
    };

    NestedDictionary *provider = nullptr;
    Fixture fixture(false, false, false, true, false, false,
                    [&provider](ReaderHostServices &services) {
                        services.integrations.dictionary = [&provider] {
                            auto dictionary = std::make_unique<NestedDictionary>();
                            provider = dictionary.get();
                            return dictionary;
                        };
                    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    auto *reader = fixture.window.readerWindow();
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                && !page->annotationHandleRect(false).isEmpty());
    const auto leading = page->annotationHandleRect(true);
    const auto trailing = page->annotationHandleRect(false);
    auto *definition = static_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
    auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
    QVERIFY(provider && canvas && reader && definition && headword);
    const auto original = headword->text();
    QVERIFY(!fixture.visible("dictionaryBack"));
    QVERIFY(fixture.press("dictionaryNext"));
    QCOMPARE(definition->page(), 1);

    const auto pointFor = [&](const QString &word) {
        for (int y = 4; y < definition->height(); y += 8)
            for (int x = 4; x < qMin(definition->width(), 300); x += 8) {
                const QPoint point(x, y), margin(3, 3);
                if (definition->wordAt(point) == word && definition->wordAt(point - margin) == word
                    && definition->wordAt(point + margin) == word)
                    return point;
            }
        return QPoint();
    };
    const auto hold = [&](const QPoint &local, const QString &word) {
        const auto at = canvas->mapFromScene(definition->mapTo(reader, local));
        const auto previous = headword->text();
        const auto unmarked = definition->grab().toImage();
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        const bool marked = QTest::qWaitFor(
                [&] {
                    const auto range = definition->wordSelection();
                    return range.first < range.second;
                },
                2000);
        const bool outlined = definition->grab().toImage() != unmarked;
        const bool stayedOpen = headword->text() == previous;
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        return marked && outlined && stayedOpen && headword->text() == word;
    };
    const auto linked = pointFor("quartz");
    QVERIFY(!linked.isNull());
    const auto unmarked = definition->grab().toImage();
    QVERIFY(definition->wordAt({ 0, linked.y() }).isEmpty());
    QVERIFY(fixture.click(definition, linked));
    QCOMPARE(headword->text(), original);
    QCOMPARE(provider->queries.size(), 1);
    const auto sendPointer = [&](QEvent::Type type, QPoint local, ulong time) {
        const auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        const auto buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, local, definition->mapToGlobal(local), button, buttons,
                          Qt::NoModifier);
        event.setTimestamp(time);
        QApplication::sendEvent(definition, &event);
    };
    sendPointer(QEvent::MouseButtonPress, linked, 1000);
    sendPointer(QEvent::MouseMove, linked + QPoint(80, 0), 1100);
    sendPointer(QEvent::MouseButtonRelease, linked, 1600);
    sendPointer(QEvent::MouseButtonPress, linked, 2000);
    QTouchEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(definition, &cancel);
    sendPointer(QEvent::MouseButtonRelease, linked, 2600);
    QCOMPARE(provider->queries.size(), 1);
    const auto at = canvas->mapFromScene(definition->mapTo(reader, linked));
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
    QTRY_VERIFY(definition->wordSelection().first < definition->wordSelection().second);
    QApplication::sendEvent(definition, &cancel);
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
    QCOMPARE(provider->queries.size(), 1);
    QCOMPARE(definition->grab().toImage(), unmarked);
    // A nested lookup offers Save again if the automatic insert fails.
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(sql("CREATE TRIGGER refuse_word BEFORE INSERT ON saved_words WHEN NEW.word='quartz' "
                "BEGIN SELECT RAISE(ABORT,'word'); END"));
    const auto cleanup = qScopeGuard([&] { sql("DROP TRIGGER IF EXISTS refuse_word"); });
    QVERIFY(hold(linked, "quartz"));
    QVERIFY(fixture.visible("dictionaryBack"));
    auto *save = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
    QVERIFY(save);
    QTRY_VERIFY(!save->isChecked());
    QTRY_VERIFY(fixture.visible("wordNotice"));
    auto *feedback = fixture.widget("wordNotice")->findChild<QLabel *>("buttonFeedbackText");
    QVERIFY(feedback && feedback->isVisible());
    QCOMPARE(feedback->text(), strings::get("words.update_failed"));
    QVERIFY(sql("DROP TRIGGER refuse_word"));
    QVERIFY(fixture.press("dictionarySave"));
    QTRY_COMPARE(feedback->text(), strings::get("words.added"));
    QVERIFY(feedback->isVisible());
    QVERIFY(save->isChecked());
    QTRY_VERIFY(!fixture.visible("wordNotice"));
    QVERIFY(!pointFor(QStringLiteral("漢")).isNull());
    const auto missing = pointFor("missing");
    QVERIFY(!missing.isNull());
    QVERIFY(hold(missing, "missing"));
    QCOMPARE(provider->queries.size(), 3);

    QVERIFY(fixture.press("dictionaryBack"));
    QCOMPARE(headword->text(), QStringLiteral("quartz"));
    QTRY_VERIFY(save->isChecked());
    QVERIFY(fixture.press("dictionaryBack"));
    QCOMPARE(headword->text(), original);
    QCOMPARE(definition->page(), 1);
    QVERIFY(definition->wordSelection().first < definition->wordSelection().second);
    QVERIFY(definition->grab().toImage() != unmarked);
    QCOMPARE(provider->queries.size(), 3);
    QVERIFY(!fixture.visible("dictionaryBack"));
    QCOMPARE(page->annotationHandleRect(true), leading);
    QCOMPARE(page->annotationHandleRect(false), trailing);
    QCOMPARE(fixture.state().value("position"), position);

    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(page->annotationHandleRect(true).isEmpty());
    QCOMPARE(fixture.state().value("position"), position);

    // Native lookup can cover and uncover the reader before returning a result.
    // The reader is visible again, but the dismissed visit must stay closed.
    QTRY_VERIFY(!reader->automation().closeGuardActive());
    const auto cover = [reader] {
        reader->hide();
        reader->show();
    };
    provider->duringLookup = cover;
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_COMPARE(provider->queries.size(), 4);
    QVERIFY(reader->isVisible());
    QVERIFY(!fixture.visible("dictionary"));

    // Editing an open definition can also reenter the reader during lookup.
    provider->duringLookup = {};
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(fixture.editDictionary());
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("dictionaryQuery"));
    QVERIFY(query && query->isVisible());
    query->setText("quartz");
    provider->duringLookup = cover;
    QTest::keyClick(query, Qt::Key_Return);
    QCOMPARE(provider->queries.size(), 6);
    QCOMPARE(provider->queries.last(), QString("quartz"));
    QVERIFY(reader->isVisible());
    QVERIFY(!fixture.visible("dictionary"));
}

// Checks the edited lookup, menu return to later results and exact reading-position return.
void DesktopTests::dictionaryBookSearch_data()
{
    screenshotVariants();
}

void DesktopTests::dictionaryBookSearch()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto point = fixture.wordPoint();
    const auto original = fixture.state().value("position");
    QVERIFY(fixture.selectWord(page, point));
    QTRY_VERIFY(fixture.visible("dictionary"));
    if (fixture.visible("dictionaryResize"))
        QVERIFY(fixture.press("dictionaryResize"));
    auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    auto *lookup = qobject_cast<QLineEdit *>(fixture.widget("dictionaryQuery"));
    auto *action = qobject_cast<QPushButton *>(fixture.widget("dictionarySearch"));
    auto *status = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
    QVERIFY(headword && query && lookup && action && status);
    const auto selected = headword->text();
    QCOMPARE(action->accessibleName(), strings::get("dictionary_panel.search_in_book"));
    QVERIFY(action->text().isEmpty());
    // A narrow sheet puts edit and search in one menu.
    auto *menu = qobject_cast<QPushButton *>(fixture.widget("dictionaryActions"));
    QVERIFY(menu);
    const bool compact = menu->isVisible();
    // Browser-capable readers include web searches in the shared More menu.
    QVERIFY(compact);
    auto *cell = compact ? menu : action;
    const auto choose = [&fixture, compact](const char *cellName, const char *menuName) {
        if (!compact)
            return fixture.press(cellName);
        if (!fixture.press("dictionaryActions"))
            return false;
        return QTest::qWaitFor([&] { return fixture.visible(menuName); }, 3000)
                && fixture.press(menuName);
    };
    QVERIFY(cell->isVisible());
    QVERIFY(action->isVisible() != compact);
    QVERIFY(fixture.widget("dictionaryEdit")->isVisible() != compact);
    QVERIFY(fixture.widget("dictionary")->rect().contains(cell->geometry()));
    if (!compact) {
        QVERIFY(!action->geometry().intersects(fixture.widget("dictionaryEdit")->geometry()));
        QCOMPARE(action->geometry().top(), fixture.widget("dictionaryEdit")->geometry().top());
        QCOMPARE(action->size(), fixture.widget("dictionaryEdit")->size());
    }
    auto *selector = qobject_cast<QPushButton *>(fixture.widget("dictionarySelect"));
    QVERIFY(selector);
    QVERIFY(selector->width() > cell->width());
    QCOMPARE(selector->height(), cell->height());
    QVERIFY(selector->text().isEmpty());
    QVERIFY(!cell->geometry().intersects(selector->geometry()));
    QVERIFY(fixture.widget("dictionaryDefinition")->y()
            <= cell->geometry().bottom() + 1 + int(ui::metrics::control::border));
    QVERIFY(choose("dictionarySearch", "dictionaryMenuSearch"));
    QTRY_VERIFY(fixture.visible("searchResult0"));
    QCOMPARE(query->text(), selected);
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(!query->hasFocus());
    for (auto *key : reader->findChildren<QPushButton *>("widgetKeyboardDone"))
        QVERIFY(!key->isVisible());
    QVERIFY(!page->annotationContains(point - QPoint(0, page->topHeight())));
    QCOMPARE(fixture.state().value("position"), original);
    QVERIFY(fixture.visible("searchOriginal"));
    QVERIFY(fixture.press("searchBack"));
    QVERIFY(!fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.state().value("position"), original);
    QVERIFY(fixture.selectWord(page, point));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(fixture.editDictionary());
    QVERIFY(!cell->isVisible());
    lookup->clear();
    composeText(lookup, "  Trevelyan  ");
    QVERIFY(fixture.widget("dictionarySubmit")->isEnabled());
    QTest::keyClick(lookup, Qt::Key_Return);
    QTRY_VERIFY(cell->isVisible());
    QCOMPARE(headword->text(), QString("Trevelyan"));
    // Cancelling an unfinished replacement keeps the current lookup term.
    QVERIFY(fixture.editDictionary());
    lookup->setText("discard this edit");
    QTest::keyClick(lookup, Qt::Key_Escape);
    QTRY_VERIFY(cell->isVisible());
    QVERIFY(choose("dictionarySearch", "dictionaryMenuSearch"));
    QCOMPARE(query->text(), QString("Trevelyan"));
    QTRY_VERIFY(fixture.visible("searchResult0"));
    QTRY_COMPARE(status->text(), strings::get("search_panel.search_complete"));
    auto *counter = qobject_cast<QLabel *>(fixture.widget("searchPage"));
    QVERIFY(counter);
    const auto firstPage = counter->text();
    QVERIFY(fixture.press("searchNext"));
    QTRY_VERIFY(counter->text() != firstPage);
    const auto resultPage = counter->text();
    const auto rows = [reader] {
        QStringList visible;
        for (const auto *row :
             reader->findChildren<QPushButton *>(QRegularExpression("^searchResult[0-9]+$"))) {
            if (row->isVisible())
                visible.append(row->objectName());
        }
        return visible;
    };
    QTRY_VERIFY(fixture.searchResultsReady());
    const auto resultRows = rows();
    QVERIFY(!resultRows.isEmpty());
    QVERIFY(fixture.press(qPrintable(resultRows.last())));
    QTRY_VERIFY(fixture.state().value("position") != original);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto match = fixture.state().value("position");
    QVERIFY(!fixture.visible("search"));
    QVERIFY(!fixture.visible("scrubberReturn") && !fixture.visible("navigationLinkReturn"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    auto *returnRow = fixture.widget("scrubberReturn");
    QCOMPARE(returnRow->property("text").toString(), strings::get("search_panel.back_to_results"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsPanel"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("readingMenuSearchOpen"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(returnRow->property("text").toString(), strings::get("search_panel.back_to_results"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(fixture.visible("searchOriginal"));
    QCOMPARE(query->text(), QString("Trevelyan"));
    QCOMPARE(counter->text(), resultPage);
    QCOMPARE(rows(), resultRows);
    QTRY_VERIFY(fixture.searchResultsReady());
    QVERIFY(fixture.press("searchBack"));
    QTRY_VERIFY(!fixture.visible("search") && !fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.state().value("position"), match);
    if (!fixture.visible("readingMenuSearchOpen"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSearchOpen"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(fixture.visible("searchPreviousResults"));
    QVERIFY(query->text().isEmpty());
    QVERIFY(!fixture.visible("searchOriginal"));
    QVERIFY(fixture.press("searchPreviousResults"));
    QTRY_VERIFY(fixture.visible("searchOriginal"));
    QCOMPARE(counter->text(), resultPage);
    QCOMPARE(query->text(), QString("Trevelyan"));
    QVERIFY(fixture.press("searchOriginal"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), original);
    QVERIFY(!fixture.visible("search"));
    auto *panel = dynamic_cast<DictionaryPanel *>(fixture.widget("dictionary"));
    QVERIFY(panel);
    DictionaryResult result;
    result.received = result.restored = true;
    result.html = "<p>A definition.</p>";
    QRect wordBounds;
    for (const auto &name :
         { QString("English"), QString::fromUtf8("English to 日本語"), QString(100, 'W') }) {
        result.dictionary = name;
        panel->open("Trevelyan", result, { 100, 100, 40, 40 });
        QVERIFY(selector->width() > action->width());
        QCOMPARE(selector->height(), action->height());
        QVERIFY(selector->text().isEmpty());
        QCOMPARE(selector->accessibleDescription(), name);
        QCOMPARE(selector->toolTip(), name);
        const auto bounds = headword->geometry();
        if (!wordBounds.isNull())
            QCOMPARE(bounds, wordBounds);
        wordBounds = bounds;
    }
}

// Search from the second chapter for a passage in the first, then return and reopen.
static void searchLiteraryBook(bool dark, const QString &language, const QString &term)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    const auto root = QStringLiteral(KOBALT_TEST_CORPUS);
    QFile catalog(root + "/screenshot-catalog.json");
    QVERIFY(catalog.open(QIODevice::ReadOnly));
    const auto entries = QJsonDocument::fromJson(catalog.readAll()).array();
    QJsonObject entry, metadata;
    for (const auto &value : entries)
        if (value.toObject().value("language").toString() == language)
            entry = value.toObject();
    QVERIFY(!entry.isEmpty());
    const auto files = test::literaryBook(root, entry, false, metadata);
    QVERIFY(!files.isEmpty());
    QVERIFY(writeBook(fixture.directory.path(), "literary.epub", files));
    const auto path = fixture.directory.filePath("literary.epub");
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    const auto beginning = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(fixture.readingReady() && fixture.state().value("position") != beginning);
    const auto origin = fixture.state().value("position");
    const auto originPage = fixture.state().value("page").toInt();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSearchOpen"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(fixture.visible("searchQuery"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    QVERIFY(query);
    query->setText(term);
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY(fixture.visible("searchResult0") && fixture.searchResultsReady());
    const auto excerpt = fixture.widget("searchResult0")->accessibleName();
    QVERIFY(excerpt.contains(term));
    QVERIFY(fixture.press("searchResult0"));
    QTRY_VERIFY(fixture.readingReady() && fixture.state().value("page").toInt() < originPage);
    const auto hit = fixture.coordinateQuery(path, QRect(), [term](EngineDocument &model) {
        const auto hits = model.searchPage(term, model.page()).hits;
        if (hits.isEmpty())
            return QRect();
        return model.rangeRects(hits.first().start, hits.first().end).value(0);
    });
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && !hit.isEmpty() && page->image.rect().intersects(hit));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(fixture.visible("searchOriginal") && fixture.searchResultsReady());
    QCOMPARE(query->text(), term);
    QCOMPARE(fixture.widget("searchResult0")->accessibleName(), excerpt);
    QVERIFY(fixture.press("searchOriginal"));
    QTRY_VERIFY(fixture.readingReady() && fixture.state().value("position") == origin);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), origin);
}

// Check dictionary queries and following matches in pinned Cyrillic and Hebrew books.
void DesktopTests::dictionaryBookSearchUnicode_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("term");
    QTest::newRow("light") << false << QString() << QString();
    QTest::newRow("dark") << true << QString() << QString();
    QTest::newRow("russian") << false << QString("ru") << QStringLiteral("репейника");
    QTest::newRow("hebrew") << true << QString("he") << QStringLiteral("תֹהוּ");
}

void DesktopTests::dictionaryBookSearchUnicode()
{
    QFETCH(bool, dark);
    QFETCH(QString, language);
    if (!language.isEmpty()) {
        QFETCH(QString, term);
        return searchLiteraryBook(dark, language, term);
    }
    bool suspended = false;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    });
    QVERIFY(fixture.prepared);
    const auto longTerm = QString::fromUtf8("é").repeated(140);
    auto contents = test::lookupBook();
    contents["one.xhtml"].replace("</body>", ("<p>" + longTerm + "</p></body>").toUtf8());
    QVERIFY(writeBook(fixture.directory.path(), "lookup.epub", contents));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/lookup.epub");
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *panel = dynamic_cast<DictionaryPanel *>(fixture.widget("dictionary"));
    auto *lookup = qobject_cast<QLineEdit *>(fixture.widget("dictionaryQuery"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    auto *status = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
    QVERIFY(panel && lookup && query && status);
    const auto original = fixture.state().value("position");
    // Use real dictionary editing, reader dispatch, worker search and result rows.
    for (const auto &term :
         { QString::fromUtf8("café"), QString("Hello, world"), QString::fromUtf8("𐐀token") }) {
        panel->open("old lookup", {}, { 100, 100, 40, 40 });
        QVERIFY(fixture.press("dictionaryEdit"));
        lookup->setText(term);
        QVERIFY(fixture.press("dictionarySubmit"));
        if (!fixture.visible("dictionarySelect"))
            QVERIFY(fixture.press("dictionaryResize"));
        QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuSearch"));
        QCOMPARE(query->text(), term);
        QTRY_VERIFY(fixture.visible("searchResult0"));
        QTRY_VERIFY(fixture.widget("searchResult0")->isEnabled());
        QVERIFY(fixture.widget("searchResult0")->accessibleName().contains(term));
        QCOMPARE(fixture.state().value("position"), original);
        QVERIFY(fixture.press("searchBack"));
    }
    panel->open(longTerm, {}, { 100, 100, 40, 40 });
    QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuSearch"));
    QCOMPARE(query->text(), longTerm);
    QTRY_VERIFY(fixture.visible("searchResult0"));
    QTRY_VERIFY(fixture.widget("searchResult0")->isEnabled());
    QVERIFY(fixture.widget("searchResult0")->accessibleName().contains(longTerm));
    QVERIFY(fixture.press("searchBack"));

    // A lookup from a long highlight must not search a truncated phrase or split a character.
    const auto prefix = QString(255, 'a');
    const auto letter = QString::fromUtf8("𐐀");
    panel->open(prefix + letter, {}, { 100, 100, 40, 40 });
    QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuSearch"));
    QCOMPARE(query->text(), prefix);
    QCOMPARE(status->text(), strings::get("search_panel.search_this_book"));
    auto *keyboard = fixture.widget("search")->findChild<QWidget *>("widgetKeyboard");
    QVERIFY(keyboard && keyboard->isVisible());
    QVERIFY(fixture.visible("searchPreviousResults"));
    query->setText("Hello");
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY(fixture.visible("searchResult0"));
    QVERIFY(fixture.press("searchBack"));

    const auto atLimit = prefix.left(254) + letter;
    panel->open(atLimit, {}, { 100, 100, 40, 40 });
    QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuSearch"));
    QCOMPARE(query->text(), atLimit);
    QVERIFY(!keyboard->isVisible());
    // Closing immediately must reject late batches and keep the keyboard hidden.
    QVERIFY(fixture.press("searchBack"));
    panel->open("Hello", {}, { 100, 100, 40, 40 });
    auto *action = qobject_cast<QPushButton *>(fixture.widget("dictionarySearch"));
    QVERIFY(action);
    suspended = true;
    action->click();
    QVERIFY(!fixture.visible("search"));
    QVERIFY(panel->isVisible());
    suspended = false;
    fixture.window.readerWindow()->hide();
    action->click();
    QVERIFY(!fixture.visible("search"));
    fixture.window.readerWindow()->show();
    QCoreApplication::processEvents();
    QVERIFY(!fixture.visible("search"));
    QVERIFY(!fixture.visible("dictionary"));
    QCOMPARE(fixture.state().value("position"), original);
    QVERIFY(fixture.turnPage(1));
    const auto newOrigin = fixture.state().value("position");
    QVERIFY(newOrigin != original);
    panel->open("Hello", {}, { 100, 100, 40, 40 });
    QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuSearch"));
    QTRY_VERIFY(fixture.visible("searchOriginal"));
    QVERIFY(fixture.press("searchOriginal"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position"), newOrigin);
}

// Checks that an edited lookup submitted through the reader replaces the header word and keeps the passage and position.
void DesktopTests::dictionaryEditing_data()
{
    bookmarks_data();
}

void DesktopTests::dictionaryEditing()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto word = fixture.wordPoint();
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(fixture.press("dictionaryResize"));
    auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("dictionaryQuery"));
    QVERIFY(headword && query);
    const auto capture = qEnvironmentVariable("KOBALT_DICTIONARY_CAPTURE");
    const auto saveCapture = [&](const QString &state) {
        if (capture.isEmpty())
            return true;
        if (!QDir().mkpath(capture))
            return false;
        QCoreApplication::processEvents();
        const auto image = fixture.window.saveScreenshot(capture);
        return !image.isEmpty()
                && QFile::rename(image,
                                 QDir(capture).filePath(
                                         QString("%1-%2.png").arg(state, dark ? "dark" : "light")));
    };
    const auto selected = headword->text();
    const auto bounds = fixture.widget("dictionary")->geometry();
    QVERIFY(saveCapture("definition"));
    auto *editWord = fixture.widget("dictionaryEditWord");
    QVERIFY(editWord && editWord->isVisible());
    QCOMPARE(editWord->height(), headword->height());
    QCOMPARE(headword->x() - editWord->x(), int(ui::metrics::chrome::inset));
    const auto displayFont = headword->font();
    QVERIFY(fixture.click(headword, QPoint(2, headword->height() / 2)));
    QTRY_VERIFY(query->isVisible());
    QCOMPARE(query->font().family(), displayFont.family());
    QCOMPARE(query->font().pixelSize(), displayFont.pixelSize());
    QCOMPARE(query->font().weight(), displayFont.weight());
    QPushButton *dictionaryDone = nullptr;
    for (auto *button : reader->findChildren<QPushButton *>("widgetKeyboardDone")) {
        if (!button->isVisible())
            continue;
        QVERIFY(!dictionaryDone);
        dictionaryDone = button;
    }
    QVERIFY(dictionaryDone);
    QCOMPARE(dictionaryDone->text(), QString::fromUtf8("✓"));
    QCOMPARE(query->text(), selected);
    QCOMPARE(fixture.widget("dictionary")->y(), 0);
    QCOMPARE(fixture.widget("dictionary")->height(), bounds.height());
    QVERIFY(fixture.visible("dictionaryDefinition"));
    QVERIFY(fixture.visible("dictionaryEditHint"));
    QVERIFY(saveCapture("initial-editor"));
    query->setText(QString::fromUtf8("  oír  "));
    QVERIFY(saveCapture("editor"));
    QTest::keyClick(query, Qt::Key_Return);
    QTRY_VERIFY(!query->isVisible());
    QCOMPARE(headword->text(), QString::fromUtf8("oír"));
    QVERIFY(saveCapture("submitted"));
    QCOMPARE(fixture.widget("dictionary")->geometry(), bounds);
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(page->annotationContains(word - QPoint(0, page->topHeight())));
    QVERIFY(fixture.click(editWord, QPoint(editWord->width() - ui::px(5), editWord->height() / 2)));
    QCOMPARE(query->text(), QString::fromUtf8("oír"));
    query->setText("discard this edit");
    QVERIFY(fixture.dismissDictionary());
    QCOMPARE(headword->text(), QString::fromUtf8("oír"));
    QVERIFY(fixture.editDictionary());
    reader->hide();
    reader->show();
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(!query->hasFocus());
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(headword->text(), selected);
    QVERIFY(fixture.editDictionary());
    QCOMPARE(query->text(), selected);
    QVERIFY(fixture.dismissDictionary());
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QTRY_VERIFY(!page->annotationContains(word - QPoint(0, page->topHeight())));
    auto *panel = static_cast<DictionaryPanel *>(fixture.widget("dictionary"));
    const QString family = QStringLiteral("NV Bitter");
    QVERIFY(ui::registerPrivateInterfaceFont(
            assets->file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf"), family));
    panel->setBookFont(family);
    panel->open("Reading", {}, QRect(10, 10, 10, 10));
    // The private library draws both, so Qt itself never gets the book's font.
    QCOMPARE(headword->font().family(), family);
    QVERIFY(fixture.editDictionary());
    QCOMPARE(query->font().family(), family);
}

void DesktopTests::dictionaryDismissal_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("action");
    const QStringList actions{ "left", "centre", "right", "close", "hide-reader", "late-right" };
    for (bool dark : { false, true })
        for (int action = 0; action < actions.size(); ++action)
            QTest::newRow(
                    qPrintable(QString("%1-%2").arg(dark ? "dark" : "light", actions[action])))
                    << dark << action;
}

void DesktopTests::dictionaryDismissal()
{
    QFETCH(bool, dark);
    QFETCH(int, action);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    if (action == 3)
        selectPreview(fixture, 3);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *reader = fixture.window.readerWindow();
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    const auto word = fixture.wordPoint();
    QVERIFY(word.x() >= 0);
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(page->annotationContains(word - QPoint(0, page->topHeight())));
    QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    android::takeRefreshFrame(reader, canvas->viewport(), QRegion(page->rect()));
    if (action == 4) {
        auto *dictionary = fixture.widget("dictionary");
        reader->hide();
        const bool dismissedWhileHidden = dictionary->isHidden();
        reader->show();
        QVERIFY(dismissedWhileHidden);
        QTRY_VERIFY(!fixture.visible("dictionary"));
        QCOMPARE(fixture.state().value("position"), position);
        return;
    }
    if (action == 3) {
        QVERIFY(fixture.press("dictionaryClose"));
    } else {
        auto *dictionary = fixture.widget("dictionary");
        const int y = dictionary->y() > 0 ? dictionary->y() - ui::px(24)
                                          : dictionary->geometry().bottom() + ui::px(24);
        const auto point =
                page->mapFrom(reader, QPoint((1 + 4 * qMin(action, 2)) * reader->width() / 10, y));
        QVERIFY(!page->annotationContains(point - QPoint(0, page->topHeight())));
        QCOMPARE(reader->childAt(page->mapTo(reader, point)), page);
        if (action == 5)
            latePageTap(page, point);
        else
            QVERIFY(fixture.click(page, point));
    }
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QTRY_VERIFY(!page->annotationContains(word - QPoint(0, page->topHeight())));
    QVERIFY(page->annotationHandleHitRegion().isEmpty());
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    const QRegion damage(page->rect());
    QVERIFY(android::takeRefreshFrame(reader, canvas->viewport(), damage).clean);
    QVERIFY(!android::takeRefreshFrame(reader, canvas->viewport(), damage).clean);
}

// Checks that a dictionary download names its failure when Wi-Fi does not connect.
void DesktopTests::dictionaryDownloadWithoutWifi()
{
    class Offline final : public SyncNetwork
    {
    public:
        bool connected() const override { return false; }

        void prepare(bool, std::function<void(bool)> done) override { done(false); }

        void cancel() override { }

        void release() override { }
    };

    Fixture fixture(false, false, false, true, false, true, [](ReaderHostServices &services) {
        services.integrations.downloadableDictionaries = true;
        services.integrations.syncNetwork = [] { return std::make_unique<Offline>(); };
        services.integrations.dictionaryWifiFallback = {};
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDictionaries"));
    QTRY_VERIFY(fixture.visible("dictionaryAction0"));
    QVERIFY(fixture.press("dictionaryAction0"));
    QTRY_VERIFY(fixture.visible("dictionaryDownloadConfirm"));
    QVERIFY(fixture.press("dictionaryDownloadConfirm"));
    const auto failed = [&] {
        for (const auto *label : fixture.widget("dictionaries")->findChildren<QLabel *>())
            if (label->isVisible() && label->text() == strings::get("dictionaries.download_failed"))
                return true;
        return false;
    };
    QTRY_VERIFY(failed());
}

void DesktopTests::dictionaryRemoval_data()
{
    QTest::addColumn<QString>("word");
    QTest::addColumn<bool>("automatic");
    QTest::addColumn<bool>("previouslySaved");
    QTest::addColumn<bool>("remove");
    QTest::newRow("only-folder") << QString("basalt") << true << false << false;
    QTest::newRow("save-during-index") << QString("Kaladin") << true << false << false;
    QTest::newRow("fallback-hit") << QString("quartz") << true << false << false;
    QTest::newRow("first-definition") << QString("Kaladin") << true << false << false;
    QTest::newRow("manual-only") << QString("Kaladin") << false << false << false;
    QTest::newRow("already-saved") << QString("Kaladin") << true << true << false;
    QTest::newRow("removed") << QString("Kaladin") << true << true << true;
}

void DesktopTests::dictionaryRemoval()
{
    QFETCH(QString, word);
    QFETCH(bool, automatic);
    QFETCH(bool, previouslySaved);
    QFETCH(bool, remove);
    // The fallback dictionary has no entry for Kaladin.
    const bool miss = word == "Kaladin";
    QTemporaryDir custom;
    QVERIFY(custom.isValid());
    FolderDictionaryScan scan(custom.path());
    const bool onlyFolder = word == "basalt";
    Fixture fixture(false, false, false, true, false, true,
                    [&scan, onlyFolder](ReaderHostServices &services) {
                        if (!onlyFolder)
                            defineEveryWord(services);
                        services.integrations.dictionary =
                                [&scan, fallback = services.integrations.dictionary] {
                                    return std::make_unique<FolderDictionaries>(scan, fallback());
                                };
                        services.integrations.downloadableDictionaries = !onlyFolder;
                    });
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["disable_words"] = false;
    preferences["save_looked_up_words"] = automatic;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    // Seed a real installed dictionary for another language so the book starts on English.
    const auto folder = fixture.paths.directory + "/dictionaries/fr-fr";
    test::dictionary::singleEntry(folder, "fr-fr", word.toUtf8(), "<p>Mineral</p>");
    QString error;
    QVERIFY2(StarDict::prepare(folder, "fr-fr", &error), qPrintable(error));
    QVERIFY(storage::writeJson(folder + "/installed.json", { { "id", "fr-fr" } }));
    test::EpubPackage package("Dictionary removal", "en");
    package.spine = { "chapter.xhtml", "end.xhtml" };
    const QByteArray chapter = "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>They saw "
            + word.toUtf8() + " today.</p></body></html>";
    QVERIFY(writeBook(fixture.directory.path(), "lookup.epub",
                      test::epub({ { "chapter.xhtml", chapter },
                                   { "end.xhtml", "<html><body><p>End.</p></body></html>" } },
                                 package)));
    const auto path = fixture.directory.filePath("lookup.epub");
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    const auto lookUp = [&] {
        if (!QTest::qWaitFor([&] { return fixture.readingReady(); }))
            return false;
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        if (!page)
            return false;
        const auto point =
                fixture.coordinateQuery(path, QPoint(-1, -1), [word](EngineDocument &model) {
                    const auto hits = model.searchPage(word, model.page()).hits;
                    if (hits.size() != 1)
                        return QPoint(-1, -1);
                    const auto rects = model.rangeRects(hits.first().start, hits.first().end);
                    return rects.size() == 1 ? rects.first().center() : QPoint(-1, -1);
                });
        return point.x() >= 0 && fixture.selectWord(page, point + QPoint(0, page->topHeight()))
                && QTest::qWaitFor([&] { return fixture.visible("dictionary"); });
    };
    const auto shows = [&](const QString &id, const QString &word) {
        auto *panel = static_cast<DictionaryPanel *>(fixture.widget("dictionary"));
        auto *definition = static_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
        if (!panel || panel->shownDictionary() != id || !definition)
            return false;
        for (int y = 4; y < definition->height(); y += 8)
            for (int x = 4; x < definition->width(); x += 8)
                if (definition->wordAt({ x, y }) == word)
                    return true;
        return false;
    };
    if (onlyFolder) {
        // Fresh book, no installed platform dictionaries. The first StarDict is indexing.
        test::dictionary::singleEntry(custom.path(), "geology", word.toUtf8(), "<p>Rock</p>");
        fixture.window.openBook(path);
        QTRY_COMPARE(opened.count(), 1);
        QVERIFY(lookUp());
        QVERIFY(!fixture.widget("dictionarySelect")->isEnabled());
        QSignalSpy indexed(&scan, &FolderDictionaryScan::choicesChanged);
        scan.startOnce();
        QTRY_COMPARE(indexed.count(), 1);
        QTRY_VERIFY(shows("folder:geology", "Rock"));
        QVERIFY(!fixture.widget("dictionarySelect")->isEnabled());
        QVERIFY(fixture.dismissDictionary());
        QTRY_VERIFY(!fixture.visible("dictionary"));
        QVERIFY(lookUp());
        QTRY_VERIFY(shows("folder:geology", "Rock"));
        return;
    }
    // A saved StarDict choice is missing until the updated files finish indexing on Kobo.
    const auto identity = QUrl::fromLocalFile(path).toString();
    QVERIFY(storage::writeBookState(
            fixture.paths, identity,
            { { "book", identity }, { "dictionary_id", "folder:geology" } }));
    test::dictionary::singleEntry(custom.path(), "geology", word.toUtf8(), "<p>Crystal</p>");
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QVERIFY(lookUp());
    QTRY_VERIFY(shows("fixture", miss ? "found" : "test"));
    auto *save = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
    QVERIFY(save && save->isVisible());
    if (QByteArray(QTest::currentDataTag()) == "save-during-index") {
        // Finger goes down on Add. The new definition arrives while the button is down.
        QVERIFY(!save->isChecked());
        QCOMPARE(save->accessibleName(), strings::get("dictionary_panel.save_to_words"));
        QTest::mousePress(save, Qt::LeftButton);
        QVERIFY(save->isDown());
        QSignalSpy indexed(&scan, &FolderDictionaryScan::choicesChanged);
        scan.startOnce();
        QTRY_COMPARE(indexed.count(), 1);
        QVERIFY(shows("folder:geology", "Crystal"));
        QVERIFY(save->isChecked());
        QTest::mouseRelease(save, Qt::LeftButton);
        QVector<SavedWord> stored;
        bool done = false;
        SavedWords words(fixture.paths.directory);
        words.load({}, [&](bool ok, QVector<SavedWord> found) {
            stored = std::move(found);
            done = ok;
        });
        QTRY_VERIFY(done);
        QCOMPARE(stored.size(), 1);
        QCOMPARE(stored.first().lookups, 1);
        QVERIFY(stored.first().definition.contains("Crystal"));
        QVERIFY(save->isChecked());
        // A new press on the already saved entry is an intentional removal.
        QTest::mouseClick(save, Qt::LeftButton);
        QVERIFY(!save->isChecked());
        done = false;
        words.load({}, [&](bool ok, QVector<SavedWord> found) {
            stored = std::move(found);
            done = ok;
        });
        QTRY_VERIFY(done);
        QVERIFY(stored.isEmpty());
        return;
    }
    if (previouslySaved) {
        QVERIFY(fixture.press("dictionarySave"));
        QTRY_VERIFY(fixture.visible("wordNotice"));
        QVERIFY(fixture.dismissDictionary());
        QTRY_VERIFY(!fixture.visible("dictionary"));
        QVERIFY(lookUp());
        QTRY_VERIFY(save->isChecked());
        if (remove) {
            QVERIFY(fixture.press("dictionarySave"));
            QTRY_VERIFY(fixture.visible("wordNotice"));
        }
    }
    QVERIFY(fixture.widget("dictionarySelect")->isEnabled());
    QVERIFY(fixture.press("dictionarySelect"));
    QTRY_VERIFY(fixture.visible("dictionaryChoice1"));
    QSignalSpy indexed(&scan, &FolderDictionaryScan::choicesChanged);
    scan.startOnce();
    QTRY_COMPARE(indexed.count(), 1);
    QVERIFY(fixture.visible("dictionaryChoice2"));
    QVERIFY(fixture.press("dictionarySelect"));
    QVERIFY(shows("folder:geology", "Crystal"));

    // Inspect the writer before an explicit dictionary choice can save another lookup.
    QVector<SavedWord> rows;
    bool loaded = false;
    SavedWords words(fixture.paths.directory);
    words.load({}, [&](bool ok, QVector<SavedWord> found) {
        rows = std::move(found);
        loaded = ok;
    });
    QTRY_VERIFY(loaded);
    const bool saved = automatic && !remove;
    QCOMPARE(rows.size(), saved ? 1 : 0);
    QTRY_COMPARE(save->isChecked(), saved);
    if (saved) {
        QCOMPARE(rows.first().word, word);
        QCOMPARE(rows.first().lookups, 1);
        if (previouslySaved)
            QVERIFY(rows.first().definition.isEmpty());
        else
            QVERIFY(rows.first().definition.contains(miss ? "Crystal" : "test"));
    }
    if (miss)
        return;
    QVERIFY(fixture.press("dictionarySelect"));
    QTRY_VERIFY(fixture.visible("dictionaryChoice2"));
    QVERIFY(fixture.press("dictionaryChoice2"));
    QTRY_VERIFY(shows("downloaded:fr-fr", "Mineral"));
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());

    // A fresh reader must recover the saved choice from the book checkpoint.
    scan.cancel();
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 2);
    QVERIFY(lookUp());
    QTRY_VERIFY(shows("downloaded:fr-fr", "Mineral"));
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDictionaries"));
    QTRY_VERIFY(fixture.visible("dictionaryAction0"));
    QVERIFY(fixture.press("dictionaryAction0"));
    QTRY_VERIFY(fixture.visible("dictionaryRemoveCancel"));
    QVERIFY(fixture.press("dictionaryRemoveCancel"));
    QTRY_VERIFY(!fixture.visible("dictionaryRemove"));
    QVERIFY(QFile::exists(folder + "/fr-fr.dict.dz"));
    QVERIFY(fixture.press("dictionaryAction0"));
    QTRY_VERIFY(fixture.visible("dictionaryRemoveConfirm"));
    QVERIFY(fixture.press("dictionaryRemoveConfirm"));
    QTRY_VERIFY(!QDir(folder).exists());
    QVERIFY(fixture.press("settingsClose"));
    QVERIFY(lookUp());
    QTRY_VERIFY(shows("fixture", "test"));
    QVERIFY(!fixture.widget("dictionarySelect")->isEnabled());
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 3);
    QVERIFY(lookUp());
    QTRY_VERIFY(shows("fixture", "test"));
    QVERIFY(!fixture.widget("dictionarySelect")->isEnabled());
}
