#include "ui/dialogs/button_feedback.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/paged_text.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::myWords_data()
{
    screenshotVariants();
}

// Captures a saved lookup, the Words tab, a word view and every book's words.
void ScreenshotTests::myWords()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, defineEveryWord);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    captureBook = { { "title", "Type Tester with saved words" },
                    { "fixture", "seeded words with fixed dates" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    seedSavedWords(fixture);
    if (QTest::currentTestFailed())
        return;
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_VERIFY(fixture.visible("dictionary"));
    if (fixture.visible("dictionaryResize"))
        QVERIFY(fixture.press("dictionaryResize"));
    // The narrow phone sheet keeps saving in its menu.
    QTRY_VERIFY(fixture.visible("dictionarySave") || fixture.visible("dictionaryActions"));
    QVERIFY(capture(fixture, name + "-dictionary-saved-word"));
    auto *save = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
    QVERIFY(save);
    QVERIFY(fixture.lookupAction("dictionarySave", "dictionaryMenuSave"));
    QTRY_COMPARE(save->accessibleName(), strings::get("dictionary_panel.save_to_words"));
    QTRY_VERIFY(fixture.visible("wordNotice"));
    QTRY_COMPARE(qobject_cast<QLabel *>(fixture.widget("buttonFeedbackText"))->text(),
                 strings::get("words.removed"));
    QVERIFY(capture(fixture, name + "-dictionary-word-removed"));
    fixture.widget("wordNotice")->hide();
    QVERIFY(capture(fixture, name + "-dictionary-unsaved-word"));
    QVERIFY(fixture.lookupAction("dictionarySave", "dictionaryMenuSave"));
    QTRY_COMPARE(save->accessibleName(), strings::get("dictionary_panel.remove_from_words"));
    QTRY_VERIFY(fixture.visible("wordNotice"));
    QTRY_COMPARE(qobject_cast<QLabel *>(fixture.widget("buttonFeedbackText"))->text(),
                 strings::get("words.added"));
    QVERIFY(capture(fixture, name + "-dictionary-word-added"));
    fixture.widget("wordNotice")->hide();
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("wordsTab"));
    QVERIFY(fixture.press("wordsTab"));
    QTRY_VERIFY(fixture.visible("largeWord0"));
    QVERIFY(capture(fixture, name + "-words-large-labels"));
    QVERIFY(fixture.press("wordsLayout"));
    QTRY_VERIFY(fixture.visible("word0"));
    // The list reads the shown page's definitions in the background.
    QTRY_VERIFY(fixture.widget("wordList")->property("details_ready").toBool());
    QVERIFY(capture(fixture, name + "-words"));
    // A short screen pages the rows; turn pages until the word is shown.
    const auto reveal = [&fixture](const char *prefix, const QString &word) -> QWidget * {
        for (int turn = 0; turn < 8; ++turn) {
            // Rows are named by their index in the whole list, not on the page.
            for (int i = 0; i < 64; ++i)
                if (auto *row = fixture.widget(qPrintable(QString("%1%2").arg(prefix).arg(i)));
                    row && row->isVisible() && row->accessibleName() == word)
                    return row;
            auto *next = fixture.widget(qPrintable(QString("%1sNext").arg(prefix)));
            if (!next || !next->isVisible() || !next->isEnabled() || !fixture.click(next))
                return nullptr;
        }
        return nullptr;
    };
    auto *unembarrassed = reveal("word", "unembarrassed");
    QVERIFY(unembarrassed);
    QVERIFY(fixture.click(unembarrassed));
    QTRY_VERIFY(fixture.visible("wordPage"));
    QVERIFY(capture(fixture, name + "-word-page"));
    QVERIFY(fixture.press("wordPageBack"));
    QVERIFY(fixture.press("wordsLayout"));
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("myLargeWord0"));
    QVERIFY(capture(fixture, name + "-all-words-large-labels"));
    QVERIFY(fixture.press("myWordsLayout"));
    QTRY_VERIFY(fixture.visible("myWord0"));
    QVERIFY(capture(fixture, name + "-all-words"));
    auto *espalier = reveal("myWord", "espalier");
    QVERIFY(espalier);
    QVERIFY(fixture.click(espalier));
    QTRY_VERIFY(fixture.visible("wordPageMissing"));
    QVERIFY(capture(fixture, name + "-word-other-book"));
}

void ScreenshotTests::bookmarkFeedback_data()
{
    screenshotVariants();
}

// Visual proposals only: bookmark actions do not show this feedback yet.
void ScreenshotTests::bookmarkFeedback()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("bookmarkAddCurrent"));
    QVERIFY(fixture.press("bookmarkAddCurrent"));
    QTRY_VERIFY(fixture.visible("bookmark0"));
    ui::ButtonFeedback feedback(fixture.window.readerWindow());
    auto *bookmarkAction = fixture.widget("annotationMore");
    const int iconLeft = ui::metrics::chrome::inset;
    feedback.showFor(
            bookmarkAction, "Current page bookmarked!",
            { ui::ButtonFeedback::AnchorSide::Left,
              QRect(iconLeft, 0, bookmarkAction->width() - iconLeft, bookmarkAction->height()),
              QPoint(0, ui::px(8)) });
    QVERIFY(capture(fixture, name + "-bookmark-added-feedback-preview"));
    feedback.hide();
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinEditor"));
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QTRY_VERIFY(fixture.visible("bookmarkMore0"));
    auto *row = static_cast<ui::ListRow *>(fixture.widget("bookmark0"));
    auto *title = row->titleLabel();
    const int side = title->fontMetrics().height();
    const int center = title->height() - ui::interfaceLineHeight(title->font()) / 2;
    feedback.showFor(
            title, "Bookmark pinned!",
            { ui::ButtonFeedback::AnchorSide::Above, QRect(0, center - side / 2, side, side), {} });
    QVERIFY(capture(fixture, name + "-bookmark-pinned-feedback-preview"));
}

void ScreenshotTests::readingCards_data()
{
    screenshotVariants();
}

void ScreenshotTests::readingCards()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkReadingCards(preset, dark, false);
    checkReadingCards(preset, dark, true);
}

void ScreenshotTests::dictionaryWeights_data()
{
    screenshotVariants();
}

// Show the reading and custom fonts, including a book heavier than every UI choice.
void ScreenshotTests::dictionaryWeights()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const auto name = screenshotVariant(preset, dark);

    struct Scenario
    {
        int thickness;
        bool custom;
    };

    // Keep the family the same so the two lookups differ only in added weight.
    for (const auto [thickness, custom] : { Scenario{ 6, false }, { 12, false }, { 6, true } }) {
        Fixture fixture(dark, false, false, true, false, false, defineEveryWord);
        QVERIFY(fixture.prepared);
        auto saved = storage::readJson(fixture.paths.preferences());
        saved["last_text_layout"] =
                QJsonObject{ { "weight_steps", thickness }, { "font_face", "Libron" } };
        saved["ui_added_weight"] = 2;
        if (custom)
            saved["dictionary_font_face"] = "Libron";
        QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
        selectPreview(fixture, preset);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        if (thickness != 12) {
            openPrologueBody(fixture);
            QVERIFY(fixture.selectWord(fixture.widget("readingPage"), fixture.wordPoint()));
            QTRY_VERIFY(fixture.visible("dictionary"));
            QVERIFY(capture(
                    fixture,
                    name + (custom ? "-dictionary-weight-custom" : "-dictionary-weight-book")));
            QVERIFY(fixture.dismissDictionary());
        }
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
        QVERIFY(fixture.press("settingsTheming"));
        if (thickness != 12) {
            QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFont"));
            QVERIFY(capture(fixture,
                            name
                                    + (custom ? "-dictionary-weight-custom-row"
                                              : "-dictionary-weight-book-row")));
            if (custom)
                continue;
            QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFontSize"));
            QVERIFY(fixture.press("settingsDictionaryFontSize"));
            QTRY_VERIFY(fixture.visible("settingsDictionaryFontSizePopup"));
            QVERIFY(capture(fixture, name + "-dictionary-weight-sizes"));
            QVERIFY(fixture.press("settingsDictionaryFontSize100"));
        }
        QVERIFY(revealSettingsOption(fixture, "settingsUiWeight"));
        QVERIFY(fixture.press("settingsUiWeight"));
        QTRY_VERIFY(fixture.visible("settingsUiWeightPopup"));
        QVERIFY(capture(fixture,
                        name
                                + (thickness == 12 ? "-dictionary-weight-limit"
                                                   : "-dictionary-weight-minimum")));
    }
}

void ScreenshotTests::dictionary_data()
{
    screenshotVariants();
}

void ScreenshotTests::dictionary()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);

    class PreviewDictionary final : public DictionaryService
    {
    public:
        QVector<DictionaryChoice> choices() const override
        {
            return { { "fixture", "English fixture", "en", true } };
        }

        bool select(const QString &, const QString &, QString *) override { return true; }

        DictionaryResult lookup(const QString &, const QString &word) override
        {
            static const QMap<QString, QString> entries{
                { "proofs",
                  "Trial impressions of a page of type, made to check it before printing." },
                { "capitals", "Uppercase letters in a set of type." },
                { "trevelyan", "The printer in this story, who takes great care in setting type." },
                { "type", "Letters or other characters used in printing." }
            };
            DictionaryResult result;
            result.word = word;
            result.dictionary = "English fixture";
            result.dictionaryId = "fixture";
            result.received = result.restored = true;
            const auto entry = entries.value(word.toCaseFolded());
            if (!entry.isEmpty())
                result.html = "<p><b>" + word.toHtmlEscaped() + "</b> " + entry + "</p>";
            return result;
        }
    };

    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.integrations.dictionary = [] { return std::make_unique<PreviewDictionary>(); };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark)) + "-dictionary";
    captureBook = { { "title", "Type Tester with controlled dictionary replies" },
                    { "fixture", "simulated dictionary result and service failures" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    // The scene drives the panel directly, before any lookup would build it.
    auto *panel = dynamic_cast<DictionaryPanel *>(fixture.widget("dictionary"));
    auto *definition = dynamic_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
    auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(panel && definition && headword && page);

    // Pagination exposes different parts of the prologue in each viewport.
    const QStringList bookWords{ "proofs", "capitals", "Trevelyan" };
    const auto words = fixture.wordRects(bookWords);
    const auto visible = std::find_if(words.cbegin(), words.cend(),
                                      [](const QRect &rect) { return !rect.isEmpty(); });
    QVERIFY(visible != words.cend());
    const auto bookWord = bookWords.at(visible - words.cbegin());
    QVERIFY(fixture.selectWord(page, visible->center()));
    QTRY_VERIFY(panel->isVisible());
    QCOMPARE(headword->text(), bookWord);
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    const auto family = definition->textFont().family();
    QVERIFY(family != ui::interfaceFont().family());
    QVERIFY(capture(fixture, name + "-definition"));

    QPoint nestedWord;
    for (int y = 12; y < definition->height() && nestedWord.isNull(); y += 8)
        for (int x = 8; x < definition->width() && nestedWord.isNull(); x += 8) {
            const QPoint point(x, y), inset(4, 4);
            if (definition->wordAt(point - inset) == "type"
                && definition->wordAt(point + inset) == "type")
                nestedWord = point;
        }
    QVERIFY(!nestedWord.isNull());
    QVERIFY(fixture.holdDrag(definition, nestedWord, nestedWord, [&] {
        return QTest::qWaitFor([&] { return definition->wordSelection().second > 0; }, 2000)
                && capture(fixture, name + "-highlighted-word");
    }));
    QTRY_COMPARE(headword->text(), QStringLiteral("type"));
    QCOMPARE(definition->textFont().family(), family);
    QVERIFY(fixture.visible("dictionaryBack"));
    QVERIFY(capture(fixture, name + "-nested-definition"));
    QVERIFY(fixture.press("dictionaryBack"));
    QCOMPARE(headword->text(), bookWord);
    QCOMPARE(definition->textFont().family(), family);
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!panel->isVisible());

    panel->setLanguage("en");
    panel->setChoices({ { "fixture", "English fixture", "en", true },
                        { "alternate", "Alternate dictionary", "en", false } });
    DictionaryResult result;
    result.word = "type";
    result.dictionary = "English fixture";
    result.dictionaryId = "fixture";
    result.received = result.restored = true;
    result.html = "<p><b>type</b> A printed character, or a design used to print characters.</p>";
    panel->open("type", result, { 100, 100, 50, 40 });
    QTRY_VERIFY(panel->isVisible());
    QVERIFY(fixture.editDictionary());
    QVERIFY(capture(fixture, name + "-edit"));
    QVERIFY(fixture.dismissDictionary());
    QVERIFY(fixture.press("dictionarySelect"));
    QTRY_VERIFY(fixture.visible("dictionaryChoices"));
    QVERIFY(capture(fixture, name + "-choices"));
    // Reopening through the panel's public API resets transient choice state.
    result.dictionaryId = "downloaded:en-en";
    result.html = "<div><i>n.</i> <span style=\"color:#666666\">1.</span> A printed character."
                  "<br/><i style=\"color:#666666\">The printer set the type by hand.</i></div>";
    panel->open("type", result, { 100, 100, 50, 40 });
    QVERIFY(capture(fixture, name + "-downloaded-definition"));
    result.dictionaryId = "fixture";
    result.html =
            QString("<p>A long definition uses the production dictionary pager and typography.</p>")
                    .repeated(100);
    panel->open("type", result, { 100, 100, 50, 40 });
    QVERIFY(capture(fixture, name + "-long-definition"));
    QVERIFY(fixture.press("dictionaryNext"));
    QVERIFY(capture(fixture, name + "-definition-page-2"));
    result.html.clear();
    panel->open("xyzzy", result, { 100, 100, 50, 40 });
    QVERIFY(capture(fixture, name + "-no-definition"));
    result.received = false;
    result.error = "Dictionary service unavailable";
    panel->open("type", result, { 100, 100, 50, 40 });
    QVERIFY(capture(fixture, name + "-unavailable"));
    result.error.clear();
    result.received = result.restored = true;
    result.html = "<p><b>Trevelyan</b> The family name of the author of this book.</p>";
    panel->open("Trevelyan", result, { 100, 100, 50, 40 });
    QVERIFY(capture(fixture, name + "-search-action"));
    QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuSearch"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    auto *status = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
    QVERIFY(query && status);
    QCOMPARE(query->text(), QString("Trevelyan"));
    QTRY_VERIFY(fixture.visible("searchResult0"));
    QTRY_VERIFY(!status->text().contains("Searching", Qt::CaseInsensitive));
    // A row shows before its excerpt arrives, and stays disabled until then.
    QTRY_VERIFY([&fixture] {
        for (int i = 0; fixture.visible(qPrintable(QString("searchResult%1").arg(i))); ++i)
            if (!fixture.widget(qPrintable(QString("searchResult%1").arg(i)))->isEnabled())
                return false;
        return true;
    }());
    QVERIFY(capture(fixture, name + "-search-results"));
}
