#include "app/reader/dictionaries/word_list.h"
#include "app/reader/dictionaries/word_page.h"
#include "ui/controls/rows/list_row.h"
#include "ui/dialogs/modal_overlay.h"
#include "suite.h"

#include "fixture.h"
#include <algorithm>

using namespace desktop_tests;

// Keeps grid order and selection through paging and a narrower viewport.
void DesktopTests::savedWordsLayout()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QWidget host;
    WordList list(&host, WordList::Scope::Book);
    const QStringList expected{ "antidisestablishmentarianism", "bravo", "halt", "hang", "echo" };
    QVector<SavedWord> words;
    for (const auto &name : expected) {
        SavedWord word;
        word.word = name;
        words.append(word);
    }
    QString selected;
    list.selected = [&selected](const SavedWord &word) { selected = word.word; };
    const auto cell = [&list](int index) {
        return list.findChild<QPushButton *>(QString("largeWord%1").arg(index));
    };
    host.resize(ui::px(721), 2 * ui::metrics::chrome::actionHeight);
    list.setGeometry(host.rect());
    list.setWords(words);
    list.setExcerptFont("Libron");
    host.show();
    list.show();
    QVERIFY(cell(0) && cell(1));
    QCOMPARE(cell(0)->geometry().right() + 1, cell(1)->x());
    QCOMPARE(cell(0)->y(), cell(1)->y());
    QCOMPARE(cell(0)->accessibleName(), expected[0]);
    QCOMPARE(cell(1)->accessibleName(), expected[1]);
    auto *label = static_cast<ui::ListRow *>(cell(0))->titleLabel();
    QCOMPARE(label->font().family(), QString("Libron"));
    QVERIFY(label->text().contains(QChar(0x2026)));
    QVERIFY(label->alignment().testFlag(Qt::AlignLeft));
    list.setExcerptFont("NV Ancizar Serif");
    QCOMPARE(label->font().family(), QString("NV Ancizar Serif"));
    const int wide = list.width();
    list.resize(ui::px(500), list.height());
    QCOMPARE(cell(0)->width(), list.width());
    list.resize(wide, list.height());
    QVERIFY(cell(1));
    QCOMPARE(cell(1)->geometry().right() + 1, list.width());
    auto *next = list.findChild<QPushButton *>("wordsNext");
    QVERIFY(next && next->isVisible() && next->isEnabled());
    int index = 0;
    do {
        if (index == 2) {
            // The descender in "hang" must leave the shared leading h at the same height.
            QVERIFY(cell(2) && cell(3));
            const auto prefix = [](QPushButton *button) {
                const auto *row = static_cast<ui::ListRow *>(button);
                auto *title = row->titleLabel();
                return title
                        ->grab(QRect(0, 0, ui::interfaceTextWidth("h", title->font()),
                                     title->height()))
                        .toImage();
            };
            QCOMPARE(prefix(cell(2)), prefix(cell(3)));
        }
        for (; index < expected.size() && cell(index) && cell(index)->isVisible(); ++index) {
            QCOMPARE(cell(index)->accessibleName(), expected[index]);
            cell(index)->click();
            QCOMPARE(selected, expected[index]);
        }
        next->click();
        const int nextIndex = index == expected.size() ? 0 : index;
        QVERIFY(cell(nextIndex) && cell(nextIndex)->isVisible());
    } while (index < expected.size());
    QCOMPARE(cell(0)->accessibleName(), expected[0]);

    // Both taps run before the queued detail reads can deliver their callbacks.
    // Moving to the next page must cancel opening the first page's word.
    SavedWords store(fixture.paths.directory);
    for (auto &word : words) {
        word.book = "grid";
        word.definition = "Definition of " + word.word;
        store.record(word);
    }
    QVector<SavedWord> indexRows;
    store.load(
            {},
            [&](bool ok, QVector<SavedWord> rows) {
                if (ok)
                    indexRows = std::move(rows);
            },
            SavedWords::Fields::List);
    QTRY_COMPARE(indexRows.size(), words.size());
    list.setSortOrder("alphabetical");
    list.setWords(indexRows, &store);
    QStringList opened;
    list.selected = [&](const SavedWord &word) { opened.append(word.definition); };
    cell(0)->click();
    next->click();
    const int nextIndex = 2;
    QVERIFY(cell(nextIndex) && cell(nextIndex)->isVisible());
    const auto definition = "Definition of " + cell(nextIndex)->accessibleName();
    cell(nextIndex)->click();
    QTRY_COMPARE(opened, QStringList{ definition });

    // Refresh the list before either the grid's tap or the compact rows' glosses return.
    // The same word can move off the first page when updated lookup times arrive.
    const auto drain = [&] {
        bool done = false;
        store.loadDetails({}, [&](bool ok, QVector<SavedWord>) { done = ok; });
        QTRY_VERIFY(done);
    };
    auto reordered = indexRows;
    for (int i = 0; i < reordered.size(); ++i)
        reordered[i].lookedUp = i + 1;
    for (bool grid : { true, false }) {
        WordList library(&host, WordList::Scope::Library);
        library.resize(ui::px(721), 4 * ui::metrics::chrome::actionHeight);
        library.setLargeWords(grid);
        library.setWords(indexRows, &store);
        library.show();
        const auto button = [&](const char *name) {
            return library.findChild<QPushButton *>(name);
        };
        auto *first = button(grid ? "myLargeWord0" : "myWord0");
        QVERIFY(first && first->isVisible());
        const auto original = first->accessibleName();
        library.selected = [&](const SavedWord &word) { opened.append(word.definition); };
        opened.clear();
        first->click();
        library.setWords(reordered, &store);
        QVERIFY(first->accessibleName() != original);
        QTRY_COMPARE(opened, QStringList{ "Definition of " + original });

        // A refresh can move the tapped row to an alphabetical page we
        // have not visited. Open it only if the exact key still exists.
        library.setSortOrder("alphabetical");
        for (bool keep : { true, false }) {
            library.setWords(indexRows, &store);
            const auto tapped = first->accessibleName();
            opened.clear();
            first->click();
            QVector<SavedWord> changed;
            for (int i = 0; i < 20; ++i) {
                SavedWord row;
                row.word = tapped;
                row.book = "other" + QString::number(i);
                changed.append(row);
            }
            if (keep)
                changed += indexRows;
            library.setWords(changed, &store);
            drain();
            if (keep)
                QCOMPARE(opened, QStringList{ "Definition of " + tapped });
            else
                QVERIFY(opened.isEmpty());
        }
        library.setSortOrder("newest");

        // Opening another control wins even when the queued read succeeds.
        for (const auto &action : { qMakePair("myWordsSort", "myWordsSortPopup"),
                                    qMakePair("wordsFilter", "myWordsFilterPopup"),
                                    qMakePair("myWordRemove0", "removeWord") }) {
            if (grid && QByteArray(action.first) == "myWordRemove0")
                continue;
            library.removeRequested = [](const SavedWord &) { };
            library.setWords(indexRows, &store);
            opened.clear();
            first->click();
            auto *control = button(action.first);
            QVERIFY(control && control->isVisible());
            control->click();
            drain();
            QVERIFY(opened.isEmpty());
            auto *popup =
                    dynamic_cast<ui::ModalOverlay *>(library.findChild<QWidget *>(action.second));
            QVERIFY(popup && popup->isVisible());
            popup->dismissed();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }

        // A word with the same key in a different book cannot satisfy the pending tap.
        library.setWords(indexRows, &store);
        first->click();
        auto otherBooks = indexRows;
        for (auto &row : otherBooks)
            row.book = "another book";
        library.setWords(otherBooks, &store);
        drain();
        QVERIFY(opened.isEmpty());

        SavedWords otherStore(fixture.paths.directory);
        library.setWords(indexRows, &store);
        first->click();
        library.setWords(indexRows, &otherStore);
        drain();
        QVERIFY(opened.isEmpty());
    }

    {
        WordList library(&host, WordList::Scope::Library);
        library.resize(ui::px(721), 6 * ui::metrics::chrome::actionHeight);
        library.setLargeWords(true);
        library.setSortOrder("alphabetical");
        QVector<SavedWord> rows;
        for (const auto &text : { "Zulu", "  ALPHA ", "alpha", "Beta" }) {
            SavedWord row;
            row.word = text;
            row.book = text;
            row.storedKey = QString::number(rows.size());
            rows.append(row);
        }
        library.setWords(rows);
        library.show();
        const QStringList sorted{ "  ALPHA ", "alpha", "Beta", "Zulu" };
        for (int i = 0; i < sorted.size(); ++i) {
            auto *cell = library.findChild<QPushButton *>(QString("myLargeWord%1").arg(i));
            QVERIFY(cell && cell->isVisible());
            QCOMPARE(cell->accessibleName(), sorted[i]);
        }

        // Visit both ends before paging through the middle. Equal keys
        // must stay in lookup order even on opposite sides of a page break.
        library.resize(ui::px(500), 3 * ui::metrics::chrome::actionHeight);
        rows.clear();
        const QStringList names{ "Éclair", "東京", "Árbol", "ÉCLAIR", "Ωμέγα" };
        for (int i = 0; i < 39; ++i) {
            SavedWord row;
            row.word = names[i % names.size()];
            row.storedKey = QString::number(i);
            rows.append(row);
        }
        library.setWords(rows);
        std::stable_sort(rows.begin(), rows.end(), [](const SavedWord &a, const SavedWord &b) {
            return QString::localeAwareCompare(SavedWord::key(a.word), SavedWord::key(b.word)) < 0;
        });
        auto *previous = library.findChild<QPushButton *>("myWordsPrevious");
        auto *nextPage = library.findChild<QPushButton *>("myWordsNext");
        QVERIFY(previous && nextPage && previous->isEnabled() && nextPage->isEnabled());
        const auto gridCell = [&](int rank) {
            return library.findChild<QPushButton *>(QString("myLargeWord%1").arg(rank));
        };
        QString chosen;
        library.selected = [&](const SavedWord &word) { chosen = word.storedKey; };
        previous->click();
        QVERIFY(gridCell(38) && gridCell(38)->isVisible());
        gridCell(38)->click();
        QCOMPARE(chosen, rows.last().storedKey);
        nextPage->click();
        int rank = 0;
        while (rank < rows.size()) {
            QVERIFY(gridCell(rank) && gridCell(rank)->isVisible());
            do {
                gridCell(rank)->click();
                QCOMPARE(chosen, rows[rank].storedKey);
                ++rank;
            } while (rank < rows.size() && gridCell(rank) && gridCell(rank)->isVisible());
            nextPage->click();
        }
        QVERIFY(gridCell(0) && gridCell(0)->isVisible());
    }

    // The book's sort and all-words controls cover the list without hiding it.
    host.resize(ui::px(721), 6 * ui::metrics::chrome::actionHeight);
    BookmarkList marks(&host);
    WordList bookWords(&marks, WordList::Scope::Book);
    marks.setWordsView(&bookWords);
    marks.setFeatures(true, true, true);
    marks.setGeometry(host.rect());
    marks.showAnnotations({});
    auto *tab = marks.findChild<QPushButton *>("wordsTab");
    QVERIFY(tab);
    marks.beginWords();
    QVERIFY(!bookWords.isVisible());
    QVERIFY(!tab->updatesEnabled());
    QVERIFY(marks.annotationsShown() && !marks.refreshAnnotations());
    marks.showBookmarks({});
    marks.finishWords();
    QVERIFY(!bookWords.isVisible());
    QVERIFY(tab->updatesEnabled());
    marks.beginWords();
    marks.hide();
    marks.finishWords();
    QVERIFY(!marks.isVisible() && tab->updatesEnabled());
    marks.showBookmarks({});
    marks.beginWords();
    QTRY_VERIFY(bookWords.isVisible());
    QVERIFY(tab->updatesEnabled());
    QCOMPARE(bookWords.findChild<QLabel *>("wordListEmpty")->text(), strings::get("words.loading"));
    marks.showBookmarks({});
    marks.beginWords();
    QVERIFY(!marks.bookmarksShown());
    bookWords.setWords(indexRows, &store);
    marks.finishWords();
    QVERIFY(bookWords.isVisible());
    bookWords.setSortOrder("position");
    PreviewPaints gridPaints;
    bookWords.installEventFilter(&gridPaints);
    QTRY_VERIFY(gridPaints.count > 0);
    gridPaints.count = 0;
    bookWords.setPages({ { indexRows.first().position, 2 } });
    QApplication::processEvents();
    QCOMPARE(gridPaints.count, 0);
    bookWords.selected = [&](const SavedWord &word) { opened.append(word.definition); };
    for (const auto *action : { "marksSort", "annotationMore" }) {
        bookWords.setWords(indexRows, &store);
        auto *first = bookWords.findChild<QPushButton *>("largeWord0");
        QVERIFY(first && first->isVisible());
        first->click();
        marks.findChild<QPushButton *>(action)->click();
        drain();
        QVERIFY(opened.isEmpty());
        if (QByteArray(action) == "marksSort") {
            auto *popup =
                    dynamic_cast<ui::ModalOverlay *>(marks.findChild<QWidget *>("marksSortPopup"));
            QVERIFY(popup && popup->isVisible());
            popup->dismissed();
        }
    }

    // The shared sort dialog stays above Words when a slow tab switch finishes.
    marks.showBookmarks({});
    marks.beginWords();
    marks.findChild<QPushButton *>("marksSort")->click();
    marks.finishWords();
    auto *top = marks.childAt(bookWords.geometry().center());
    while (top && top->parentWidget() != &marks)
        top = top->parentWidget();
    QVERIFY(top && top->objectName() == "marksSortPopup");

    // The sentence can contain different headwords that differ only in case.
    WordPage page(&host);
    auto *context = page.findChild<QLabel *>("wordPageContext");
    QVERIFY(context);
    SavedWord word;
    word.context = "Polish <glass> & polish.";
    word.word = "polish";
    page.open(word, {});
    QCOMPARE(context->text(), QString("Polish &lt;glass&gt; &amp; <b><u>polish</u></b>."));
    word.word = "Polish";
    page.open(word, {});
    QCOMPARE(context->text(), QString("<b><u>Polish</u></b> &lt;glass&gt; &amp; polish."));

    // Edited lookups may differ in case or have no match in the sentence.
    word.word = "GLASS";
    page.open(word, {});
    QCOMPARE(context->text(), QString("Polish &lt;<b><u>glass</u></b>&gt; &amp; polish."));
    word.word = "amp";
    page.open(word, {});
    QCOMPARE(context->text(), QString("Polish &lt;glass&gt; &amp; polish."));
}

// The Words tab survives rotation. My Words drops a filter when its last word is removed.
void DesktopTests::savedWordsRotation()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    seedSavedWords(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("wordsTab"));
    QTRY_VERIFY(fixture.visible("largeWord0"));
    const auto word = fixture.widget("largeWord0")->accessibleName();
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(rotate);
    const auto portrait = page->size();
    rotate->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(page->size() != portrait && !page->viewportTransition()
                                     && fixture.state().value("bookmarked").toBool(),
                             15000);
    QVERIFY(fixture.visible("largeWord0"));
    QCOMPARE(fixture.widget("largeWord0")->accessibleName(), word);

    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("myLargeWord0"));
    QCOMPARE(fixture.widget("myLargeWord0")->accessibleName(), QString("legibility"));
    QVERIFY(fixture.press("myWordsSort"));
    QTRY_VERIFY(fixture.visible("myWordsSort_alphabetical"));
    QVERIFY(fixture.press("myWordsSort_alphabetical"));
    QTRY_COMPARE(fixture.widget("myLargeWord0")->accessibleName(), QString("espalier"));
    auto *filter = qobject_cast<QAbstractButton *>(fixture.widget("wordsFilter"));
    QVERIFY(filter && filter->isVisible());
    QCOMPARE(filter->text(), strings::get("words.all_books"));
    QVERIFY(fixture.press("wordsFilter"));
    QTRY_VERIFY(fixture.visible("myWordsBook2"));
    QVERIFY(fixture.press("myWordsBook2"));
    QTRY_COMPARE(filter->text(), QString("The Glass Orchard"));
    QVERIFY(!fixture.visible("myLargeWord1"));
    QVERIFY(fixture.press("myLargeWord0"));
    QTRY_VERIFY(fixture.visible("wordPageRemove"));
    QVERIFY(fixture.press("wordPageRemove"));
    QTRY_VERIFY(fixture.visible("confirmRemoveWord"));
    QVERIFY(fixture.press("confirmRemoveWord"));
    QTRY_COMPARE(filter->text(), strings::get("words.all_books"));
    QTRY_VERIFY(fixture.visible("myLargeWord0") && fixture.visible("myLargeWord2"));
    QCOMPARE(fixture.widget("myLargeWord0")->accessibleName(), QString("Kaladin"));
    QCOMPARE(fixture.widget("myLargeWord1")->accessibleName(), QString("legibility"));
    QCOMPARE(fixture.widget("myLargeWord2")->accessibleName(), QString("unembarrassed"));
    QVERIFY(!fixture.visible("myLargeWord3"));
    QVERIFY(fixture.press("myWordsBack"));
    QTRY_VERIFY(fixture.visible("largeWord0"));
    QCOMPARE(fixture.widget("largeWord0")->accessibleName(), word);
}

void DesktopTests::savedWords_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("disabled");
    QTest::addColumn<bool>("switchDictionary");
    for (bool dark : { false, true })
        for (bool disabled : { false, true })
            QTest::newRow(qPrintable(QString("%1-%2").arg(dark ? "dark" : "light",
                                                          disabled ? "disabled" : "enabled")))
                    << dark << disabled << false;
    QTest::newRow("switch-dictionary-light") << false << false << true;
    QTest::newRow("switch-dictionary-dark") << true << false << true;
}

// Checks saving a lookup, the Words tab, the word view, every book's words and confirmed removal.
void DesktopTests::savedWords()
{
    QFETCH(bool, dark);
    QFETCH(bool, disabled);
    QFETCH(bool, switchDictionary);

    class SwitchingDictionary final : public DictionaryService
    {
    public:
        QString selected = "fixture";

        QVector<DictionaryChoice> choices() const override
        {
            return { { "fixture", "First dictionary", "en", true },
                     { "alternate", "Alternate dictionary", "en", false } };
        }

        bool select(const QString &, const QString &id, QString *) override
        {
            selected = id;
            return true;
        }

        DictionaryResult lookup(const QString &, const QString &word) override
        {
            DictionaryResult result;
            result.word = word;
            result.dictionary = result.dictionaryId = selected;
            result.html = "<p>" + selected + " definition</p>";
            result.received = result.restored = true;
            return result;
        }
    };

    SwitchingDictionary *provider = nullptr;
    Fixture fixture(dark, false, false, true, false, false,
                    [switchDictionary, &provider](ReaderHostServices &services) {
                        if (switchDictionary) {
                            services.integrations.dictionary = [&provider] {
                                auto result = std::make_unique<SwitchingDictionary>();
                                provider = result.get();
                                return result;
                            };
                        } else {
                            defineEveryWord(services);
                        }
                    });
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["reading_cards_expanded"] = true;
    if (disabled) {
        preferences["disable_words"] = true;
        selectPreview(fixture, 3);
    }
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto setAutomaticSaving = [&](bool enabled) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsSystem"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsSaveWords"));
        auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsSaveWords"));
        QVERIFY(option && option->isChecked() != enabled);
        QVERIFY(fixture.press("settingsSaveWords"));
        QCOMPARE(option->isChecked(), enabled);
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(fixture.readingReady());
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("save_looked_up_words"),
                     QJsonValue(enabled));
    };
    if (switchDictionary) {
        setAutomaticSaving(false);
        if (QTest::currentTestFailed())
            return;
    }
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto point = fixture.wordPoint();
    const auto original = fixture.state().value("position");
    QVERIFY(fixture.selectWord(page, point));
    QTRY_VERIFY(fixture.visible("dictionary"));
    const auto looked = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text();
    auto *save = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
    QVERIFY(save && save->isCheckable());
    if (!disabled)
        QTRY_COMPARE(save->isChecked(), !switchDictionary);
    if (switchDictionary) {
        QVERIFY(provider);
        auto *selector = fixture.widget("dictionarySelect");
        QVERIFY(selector);
        QCOMPARE(selector->toolTip(), QString("fixture"));
        QVector<SavedWord> rows;
        const auto readWords = [&] {
            bool loaded = false;
            SavedWords words(fixture.paths.directory);
            words.load({}, [&](bool ok, QVector<SavedWord> found) {
                rows = std::move(found);
                loaded = ok;
            });
            return QTest::qWaitFor([&] { return loaded; });
        };
        QVERIFY(readWords());
        QVERIFY(rows.isEmpty());
        const auto database = fixture.paths.database();
        const auto permissions = QFile::permissions(database);
        QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
        storage::closeProfile();
        QVERIFY(QFile::setPermissions(database, QFileDevice::ReadOwner));
        {
            auto restore = qScopeGuard([&] {
                storage::closeProfile();
                QFile::setPermissions(database, permissions);
            });
            QVERIFY(fixture.press("dictionarySelect"));
            QTRY_VERIFY(fixture.visible("dictionaryChoice1"));
            QVERIFY(fixture.press("dictionaryChoice1"));
            QTRY_VERIFY(fixture.visible("settingsWriteErrorConfirm"));
            QCOMPARE(provider->selected, QString("fixture"));
            QCOMPARE(selector->toolTip(), QString("fixture"));
            QVERIFY(fixture.press("settingsWriteErrorConfirm"));
            QTRY_VERIFY(!fixture.visible("settingsWriteErrorConfirm"));
        }
        QVERIFY(fixture.press("dictionarySelect"));
        QTRY_VERIFY(fixture.visible("dictionaryChoice1"));
        // The choice saves before the press returns.
        QVERIFY(fixture.press("dictionaryChoice1"));
        QTRY_COMPARE(selector->toolTip(), QString("alternate"));
        QTRY_VERIFY(!fixture.visible("dictionaryChoices"));
        QVERIFY(readWords());
        QVERIFY(rows.isEmpty());
        QVERIFY(fixture.lookupAction("dictionarySave", "dictionaryMenuSave"));
        QTRY_VERIFY(fixture.visible("wordNotice"));
        QVERIFY(readWords());
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().word, looked);
        QCOMPARE(rows.first().dictionary, QString("alternate"));
        QVERIFY(rows.first().definition.contains("alternate definition"));

        // A fresh lookup restores this book's choice without changing another book's default.
        const auto other = fixture.directory.filePath("other.epub");
        QVERIFY(copyAsOtherBook(book, other));
        for (const auto &path : { book, other }) {
            QVERIFY(fixture.dismissDictionary());
            QTRY_VERIFY(!fixture.visible("dictionary"));
            fixture.window.readerWindow()->close();
            QTRY_VERIFY(fixture.window.idle());
            provider = nullptr;
            opened.clear();
            fixture.window.openBook(path);
            QTRY_COMPARE(opened.count(), 1);
            QTRY_VERIFY(fixture.readingReady());
            if (path == other) {
                setAutomaticSaving(true);
                if (QTest::currentTestFailed())
                    return;
                openPrologueBody(fixture);
            } else {
                QCOMPARE(fixture.state().value("position"), original);
            }
            // Both paths contain the same text. Use a new word so an existing save cannot pass.
            const auto target = fixture.wordPoint(path == other ? 1 : 0);
            QVERIFY(target.x() >= 0);
            QVERIFY(fixture.selectWord(fixture.widget("readingPage"), target));
            QTRY_VERIFY(fixture.visible("dictionary"));
            QVERIFY(provider);
            const auto expected = path == book ? QString("alternate") : QString("fixture");
            QCOMPARE(provider->selected, expected);
            QTRY_COMPARE(fixture.widget("dictionarySelect")->toolTip(), expected);
            if (path == other) {
                const auto word = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text();
                QVERIFY(!word.isEmpty() && word != looked);
                auto *automatic = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
                QVERIFY(automatic);
                QTRY_VERIFY(automatic->isChecked());
                QVERIFY(readWords());
                QCOMPARE(rows.size(), 2);
                QCOMPARE(rows.first().word, word);
                QCOMPARE(rows.first().dictionary, QString("fixture"));
                QVERIFY(rows.first().definition.contains("fixture definition"));
                QCOMPARE(rows.last().word, looked);
                QCOMPARE(rows.last().dictionary, QString("alternate"));
            }
        }
        return;
    }
    if (disabled) {
        QVERIFY(save->isHidden());
        QVERIFY(fixture.press("dictionaryActions"));
        QTRY_VERIFY(fixture.visible("dictionaryMenu"));
        QVERIFY(!fixture.visible("dictionaryMenuSave"));
        QVERIFY(!fixture.visible("wordNotice"));
        int rows = -1;
        SavedWords words(fixture.paths.directory);
        words.load({}, [&rows](bool ok, QVector<SavedWord> found) {
            rows = ok ? int(found.size()) : -2;
        });
        QTRY_COMPARE(rows, 0);
        return;
    }
    // A lookup with a definition is saved at once; More offers to undo it.
    auto *more = fixture.widget("dictionaryActions");
    QVERIFY(more && more->isVisible());
    QVERIFY(!save->isVisible());
    QVERIFY(more->geometry().right() < fixture.widget("dictionarySelect")->geometry().left());
    QVERIFY(fixture.press("dictionaryActions"));
    QTRY_VERIFY(fixture.visible("dictionaryMenuSave"));
    QCOMPARE(fixture.widget("dictionaryMenuSave")->accessibleName(),
             strings::get("dictionary_panel.remove_from_words"));
    QCOMPARE(fixture.widget("dictionaryMenuSave")->accessibleDescription(),
             strings::get("dictionary_panel.word_saved"));
    QVERIFY(fixture.widget("dictionaryMenuSave")->y()
            < fixture.widget("dictionaryMenuSearch")->y());
    QTest::keyClick(fixture.widget("dictionaryMenu"), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("dictionaryMenu"));
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("wordsTab"));
    QVERIFY(fixture.widget("annotationsTab")->x() < fixture.widget("wordsTab")->x());
    if (!dark) {
        const auto sql = [&](const QString &statement) {
            return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
                return QSqlQuery(db).exec(statement);
            });
        };
        QVERIFY(sql("ALTER TABLE saved_words RENAME TO unavailable_words"));
        QVERIFY(fixture.press("wordsTab"));
        QTRY_VERIFY(fixture.visible("wordList"));
        auto *list = fixture.widget("wordList");
        QVERIFY(list && list->isVisible());
        auto *message = list->findChild<QLabel *>("wordListEmpty");
        QVERIFY(message);
        QTRY_COMPARE(message->text(), strings::get("words.update_failed"));
        QVERIFY(message->isVisible());
        QVERIFY(sql("ALTER TABLE unavailable_words RENAME TO saved_words"));
    }
    QVERIFY(fixture.press("wordsTab"));
    QTRY_VERIFY(fixture.visible("largeWord0"));
    auto *layout = qobject_cast<QPushButton *>(fixture.widget("wordsLayout"));
    QVERIFY(layout && layout->isVisible());
    QCOMPARE(layout->accessibleName(), strings::get("words.show_list"));
    QVERIFY(fixture.press("wordsLayout"));
    QTRY_VERIFY(fixture.visible("word0"));
    QCOMPARE(layout->accessibleName(), strings::get("words.show_grid"));
    QCOMPARE(fixture.widget("word0")->accessibleName(), looked);
    QVERIFY(!fixture.visible("bookmarkListEmpty"));
    QVERIFY(fixture.press("word0"));
    QTRY_VERIFY(fixture.visible("wordPage"));
    // Only the keyboard moves focus, and its frame, to Back.
    QVERIFY(!fixture.widget("wordPageBack")->hasFocus());
    auto *context = qobject_cast<QLabel *>(fixture.widget("wordPageContext"));
    QVERIFY(context && context->isVisible() && context->text().contains("<u>"));
    auto *passage = qobject_cast<QPushButton *>(fixture.widget("wordPagePassage"));
    QVERIFY(passage && passage->isVisible());
    const auto shown = fixture.state();
    // Three pages come before the main text, where page 1 is.
    const int savedWordPage = (shown.contains("book_fraction") ? shown.value("rough_page").toInt()
                                                               : shown.value("page").toInt() + 1)
            - 3;
    QVERIFY(savedWordPage > 0);
    QCOMPARE(passage->text(), strings::get("words.go_to_page").arg(savedWordPage));
    QVERIFY(fixture.press("wordPageBack"));
    QTRY_VERIFY(!fixture.visible("wordPage"));
    QVERIFY(fixture.press("wordsLayout"));
    QTRY_VERIFY(fixture.visible("largeWord0"));
    QCOMPARE(layout->accessibleName(), strings::get("words.show_list"));
    QVERIFY(!fixture.visible("word0"));
    QCOMPARE(fixture.widget("largeWord0")->accessibleName(), looked);
    QVERIFY(fixture.press("largeWord0"));
    QTRY_VERIFY(fixture.visible("wordPage"));
    QVERIFY(fixture.visible("wordPageRemove"));
    QTRY_COMPARE(passage->text(), strings::get("words.go_to_page").arg(savedWordPage));
    QVERIFY(fixture.press("wordPageBack"));
    QTRY_VERIFY(!fixture.visible("wordPage"));
    // Every book's words open over the list and return to it.
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("myLargeWord0"));
    QVERIFY(fixture.press("myWordsLayout"));
    QTRY_VERIFY(fixture.visible("myWord0"));
    QVERIFY(fixture.press("myWordsBack"));
    QTRY_VERIFY(!fixture.visible("myWords"));
    QCOMPARE(layout->accessibleName(), strings::get("words.show_grid"));
    // Removal asks first; Cancel keeps the word.
    QVERIFY(fixture.press("wordRemove0"));
    QTRY_VERIFY(fixture.visible("removeWord"));
    QVERIFY(fixture.press("keepWord"));
    QTRY_VERIFY(!fixture.visible("removeWord"));
    QVERIFY(fixture.visible("word0"));
    QVERIFY(fixture.press("wordRemove0"));
    QTRY_VERIFY(fixture.visible("confirmRemoveWord"));
    QVERIFY(fixture.press("confirmRemoveWord"));
    QTRY_VERIFY(fixture.visible("wordListEmpty"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(!fixture.visible("bookmarkList"));
    QCOMPARE(fixture.state().value("position"), original);
    // Closing the list returns to the reading controls; leave them first.
    if (fixture.visible("readingMenuControlsTop")) {
        QVERIFY(fixture.click(page, page->rect().center()));
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    }
    // The sheet's cell saves the word again.
    QVERIFY(fixture.selectWord(page, point));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_VERIFY(fixture.visible("dictionaryActions"));
    QVERIFY(fixture.lookupAction("dictionarySave", "dictionaryMenuSave"));
    QTRY_COMPARE(save->accessibleName(), strings::get("dictionary_panel.save_to_words"));
    QVERIFY(!save->isChecked());
    QTRY_VERIFY(fixture.visible("wordNotice"));
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("buttonFeedbackText"))->text(),
             strings::get("words.removed"));
    auto *notice = static_cast<ui::ModalOverlay *>(fixture.widget("wordNotice"));
    const QRect anchor(more->mapTo(fixture.window.readerWindow(), QPoint()), more->size());
    QVERIFY(notice->card()->geometry().bottom() > anchor.top());
    QVERIFY(notice->card()->geometry().bottom() < anchor.center().y());
    auto *pointer = notice->findChild<QWidget *>("anchorPointer");
    QVERIFY(pointer && pointer->isVisible());
    QVERIFY(qAbs(pointer->geometry().center().x() - anchor.center().x()) <= 1);
    QVERIFY(pointer->geometry().bottom() > anchor.top());
    QVERIFY(fixture.press("dictionaryActions"));
    QTRY_VERIFY(fixture.visible("dictionaryMenuSave"));
    QCOMPARE(fixture.widget("dictionaryMenuSave")->accessibleDescription(),
             strings::get("dictionary_panel.word_unsaved"));
    QVERIFY(fixture.widget("dictionaryMenuSave")->y()
            < fixture.widget("dictionaryMenuSearch")->y());
    QVERIFY(fixture.press("dictionaryMenuSave"));
    QTRY_COMPARE(save->accessibleName(), strings::get("dictionary_panel.remove_from_words"));
    QVERIFY(save->isChecked());
    QTRY_COMPARE(qobject_cast<QLabel *>(fixture.widget("buttonFeedbackText"))->text(),
                 strings::get("words.added"));
    QTRY_VERIFY(!fixture.visible("wordNotice"));
    int rows = -1;
    {
        SavedWords words(fixture.paths.directory);
        words.load({}, [&rows](bool ok, QVector<SavedWord> found) {
            rows = ok ? int(found.size()) : -2;
        });
        QTRY_VERIFY(rows >= 0);
    }
    QCOMPARE(rows, 1);
    // A name without a dictionary entry is not saved by itself, but the
    // cell saves it, and the list says the reader added it.
    auto *lookup = qobject_cast<QLineEdit *>(fixture.widget("dictionaryQuery"));
    QVERIFY(lookup);
    QVERIFY(fixture.editDictionary());
    lookup->setText("Kaladin");
    QTest::keyClick(lookup, Qt::Key_Return);
    QTRY_COMPARE(qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text(),
                 QString("Kaladin"));
    QTRY_VERIFY(fixture.visible("dictionaryActions"));
    QTRY_COMPARE(save->accessibleName(), strings::get("dictionary_panel.save_to_words"));
    QVERIFY(!save->isChecked());
    QVERIFY(fixture.lookupAction("dictionarySave", "dictionaryMenuSave"));
    QTRY_COMPARE(save->accessibleName(), strings::get("dictionary_panel.remove_from_words"));
    QVERIFY(save->isChecked());
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("wordsTab"));
    QVERIFY(fixture.press("wordsTab"));
    bool noted = false;
    QTRY_VERIFY([&] {
        for (int i = 0; i < 4; ++i)
            if (auto *row = static_cast<ui::ListRow *>(
                        fixture.widget(qPrintable(QString("word%1").arg(i)))))
                noted = noted
                        || (row->isVisible() && row->accessibleName() == "Kaladin"
                            && row->captionLabel()->text() == strings::get("words.no_entry"));
        return noted;
    }());
}
