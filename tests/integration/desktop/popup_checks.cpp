#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/options/radio_list.h"
#include "fixture.h"

namespace desktop_tests {
void checkAnnotationPageEndMenu(int preset, bool dark, bool vertical, bool smallText)
{
    Fixture fixture(dark);
    selectPreview(fixture, preset);
    if (smallText) {
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences["new_book_text"] = "last";
        preferences["last_text_layout"] =
                QJsonObject{ { "font_pixels", 32 }, { "reading_ppi", 300 } };
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    QString path = book;
    if (vertical) {
        const QByteArray chapter = "<html xmlns='http://www.w3.org/1999/xhtml' xml:lang='ja'><head>"
                                   "<style>body{writing-mode:vertical-rl}</style></head><body>"
                + QByteArray("<p>これは縦書きの日本語です。辞書で意味を調べます。</p>").repeated(90)
                + "</body></html>";
        test::EpubPackage package("Vertical annotations", "ja");
        package.version = "3.0";
        package.spine = { "vertical.xhtml" };
        package.spineAttributes = "page-progression-direction='rtl'";
        QVERIFY(writeBook(fixture.directory.path(), "vertical.epub",
                          test::epub({ { "vertical.xhtml", chapter } }, package)));
        path = fixture.directory.filePath("vertical.epub");
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!vertical)
        openPrologueBody(fixture);
    const int advance = vertical ? 1 : 3;
    for (int i = 0; i < advance; ++i) {
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }

    const int origin = fixture.state().value("page").toInt();
    const auto edges = fixture.pageEdges(path);
    QCOMPARE(edges.vertical, vertical);
    QCOMPARE(fixture.state().value("page_progression_rtl").toBool(), vertical);
    QVERIFY(edges.continuesAfter && !edges.last.rectangles.isEmpty());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    const auto lastBox = edges.last.rectangles.last().translated(0, page->topHeight());
    const QRect side(lastBox.topRight(), QSize(1, lastBox.height() / 2));
    const auto plain = vertical ? page->snapshot().copy(side) : QImage();
    const auto lastWord = edges.last.rectangles.last().center();
    QVERIFY(fixture.selectWord(page, lastWord + QPoint(0, page->topHeight())));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QTRY_VERIFY(page->annotationHandleRect(false).width()
                > page->annotationHandleRect(true).width());
    const auto grip = page->annotationHandleRect(false).center();
    if (vertical) {
        // The left side contains the arrow's upper diagonal stroke.
        const auto dot = page->grab(page->annotationHandleRect(false)).toImage();
        const auto center = dot.rect().center();
        const int offset = qRound(ui::px(5) * dot.devicePixelRatio());
        const auto left = qGray(dot.pixel(center + QPoint(-offset, -offset)));
        const auto right = qGray(dot.pixel(center + QPoint(offset, -offset)));
        QVERIFY(dark ? left < right : left > right);
    }
    const auto name = screenshotVariant(preset, dark);
    const auto checkVerticalPopup = [&](const QRect &gripRect) {
        auto *popup = static_cast<ui::ModalOverlay *>(fixture.widget("annotationPopover"));
        auto *reader = fixture.window.readerWindow();
        const auto anchor =
                gripRect.translated(page->mapTo(reader, QPoint()) - popup->mapTo(reader, QPoint()));
        const auto card = popup->card()->geometry();
        const int gap = ui::px(16);
        const int below = anchor.bottom() + gap;
        if (below + card.height() <= popup->height() - ui::px(24))
            QCOMPARE(card.top(), below);
        else
            QCOMPARE(card.top(), anchor.top() - card.height() - gap);
    };
    if (!vertical)
        QVERIFY(capture(fixture, name + "-annotation-page-end"));
    QVERIFY(fixture.click(page, grip));
    QTRY_VERIFY(fixture.visible("annotationExtendNextPage"));
    QVERIFY(fixture.visible("annotationAdjustSelection"));
    QVERIFY(!fixture.visible("annotationEndOnPreviousPage"));
    QVERIFY(!fixture.visible("annotationSave"));
    QCOMPARE(fixture.state().value("page").toInt(), origin);
    if (vertical)
        checkVerticalPopup(page->annotationHandleRect(false));
    QVERIFY(capture(
            fixture,
            name + (vertical ? "-annotation-page-extend-vertical" : "-annotation-page-extend")));

    QVERIFY(fixture.press("annotationAdjustSelection"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(fixture.state().value("page").toInt(), origin);
    QVERIFY(page->annotationContains(lastWord));
    if (smallText) {
        // An ordinary page turn can take over while the page action is rendering.
        QVERIFY(fixture.click(page, grip));
        QTRY_VERIFY(fixture.visible("annotationExtendNextPage"));
        const auto gate = std::make_shared<QSemaphore>();
        auto unblock = qScopeGuard([gate] { gate->release(); });
        qt::invoke(engineWorker(), [gate] { gate->acquire(); }, Qt::QueuedConnection);
        QVERIFY(fixture.press("annotationExtendNextPage"));
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        unblock.dismiss();
        gate->release();
        QTRY_VERIFY(fixture.state().value("page").toInt() == origin + 2
                    && !fixture.state().value("busy").toBool());
        QVERIFY(fixture.turnPage(-1));
        QVERIFY(fixture.turnPage(-1));
        QTRY_VERIFY(page->annotationContains(lastWord));
    }
    QVERIFY(fixture.click(page, grip));
    QTRY_VERIFY(fixture.visible("annotationExtendNextPage"));
    QVERIFY(fixture.press("annotationExtendNextPage"));
    QTRY_VERIFY(fixture.state().value("page").toInt() == origin + 1
                && !fixture.state().value("busy").toBool());
    const auto next = fixture.pageEdges(path);
    QVERIFY(!next.first.rectangles.isEmpty());
    QTRY_VERIFY(page->annotationContains(next.first.rectangles.first().center()));
    QVERIFY(page->annotationHandleRect(true).isEmpty());
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const auto nextGrip = page->annotationHandleRect(false);
    QVERIFY(nextGrip.width() <= 2 * int(ui::metrics::selection::handleRadius) + 1);
    if (smallText) {
        const int radius = ui::metrics::selection::handleRadius;
        const int hitRadius = ui::metrics::selection::handleHitRadius;
        QVERIFY(nextGrip.width() < 2 * radius + 1);
        QCOMPARE(page->annotationHandleTapRegion().boundingRect().width(), 2 * radius + 1);
        QCOMPARE(page->annotationHandleHitRegion().boundingRect().width(), 2 * hitRadius + 1);
    }
    if (!vertical)
        QVERIFY(capture(fixture, name + "-annotation-page-continued"));
    QVERIFY(fixture.click(page, nextGrip.center()));
    QTRY_VERIFY(fixture.visible("annotationEndOnPreviousPage"));
    QVERIFY(fixture.visible("annotationAdjustSelection"));
    QVERIFY(!fixture.visible("annotationExtendNextPage"));
    QCOMPARE(fixture.state().value("page").toInt(), origin + 1);
    if (vertical)
        checkVerticalPopup(nextGrip);
    QVERIFY(capture(
            fixture,
            name + (vertical ? "-annotation-page-return-vertical" : "-annotation-page-return")));
    QVERIFY(fixture.press("annotationAdjustSelection"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(page->annotationHandleRect(false), nextGrip);
    QVERIFY(fixture.click(page, nextGrip.center()));
    QTRY_VERIFY(fixture.visible("annotationEndOnPreviousPage"));
    QVERIFY(fixture.press("annotationEndOnPreviousPage"));
    QTRY_VERIFY(fixture.state().value("page").toInt() == origin
                && !fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(page->annotationContains(lastWord));
    QVERIFY(!page->annotationHandleRect(true).isEmpty());
    QCOMPARE(page->annotationHandleRect(false).center(), grip);
    if (vertical)
        QVERIFY(fixture.press(smallText ? "annotationStyle_dotted" : "annotationStyle_underline"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    if (vertical) {
        // Even a single character needs a stroke down its side, away from the bottom edge.
        QTRY_VERIFY(!page->annotationContains(lastWord));
        QTRY_VERIFY(page->snapshot().copy(side) != plain);
        const auto saved = page->snapshot().copy(lastBox);
        QVERIFY(fixture.turnPage(1));
        QVERIFY(fixture.turnPage(-1));
        QTRY_COMPARE(page->snapshot().copy(lastBox), saved);
    }
}

void checkReadingCards(int preset, bool dark, bool vertical, bool customFont)
{
    class SampleDictionary final : public DictionaryService
    {
    public:
        explicit SampleDictionary(QString &bookLanguage) : language(bookLanguage) { }

        void setLanguage(const QString &value) override { language = value; }

        QVector<DictionaryChoice> choices() const override
        {
            return { { "fixture", "Sample dictionary", {}, true },
                     { "downloaded:alternate", "Other dictionary", {}, false } };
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
            result.dictionaryId = selected;
            result.dictionary = selected == "fixture" ? "Sample dictionary" : "Other dictionary";
            result.received = result.restored = true;
            result.html = "<p>A place on the coast where ships can shelter.</p>"
                    + QString("<p>Pilots guide boats to the sheltered side when the sea is rough. "
                              "A light marks the way into the harbor.</p>")
                              .repeated(14);
            if (selected == "downloaded:alternate")
                result.source = QStringLiteral("<p>") + QString(400, QLatin1Char('i')) + "</p>";
            return result;
        }

    private:
        QString &language;
        QString selected = "fixture";
    };

    QString dictionaryLanguage;
    QVector<QUrl> searches;
    QVector<BrowserMode> browserModes;
    BrowserHandoff browserHandoff;
    QDialog nativeBrowser;
    nativeBrowser.setObjectName("N3Dialog");
    QWidget nativeBrowserView(&nativeBrowser);
    nativeBrowserView.setObjectName("N3BrowserView");
    bool simulateBrowser = !vertical && captureDirectory.isEmpty();
    bool browserAvailable = true;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.integrations.downloadableDictionaries = false;
        services.integrations.dictionary = [&] {
            return std::make_unique<SampleDictionary>(dictionaryLanguage);
        };
        services.integrations.browserAvailable = [&] { return browserAvailable; };
        services.integrations.openBrowser = [&](const QUrl &url, QWidget *reader,
                                                BrowserMode mode) {
            searches.append(url);
            browserModes.append(mode);
            if (simulateBrowser) {
                browserHandoff.begin(reader, [] { return true; }, mode == BrowserMode::Modal);
                nativeBrowser.show();
            }
            return true;
        };
    });
    if (customFont) {
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences["dictionary_font_face"] = "Libron";
        preferences["ui_added_weight"] = 4;
        preferences["dictionary_font_size"] = 140;
        preferences["dictionary_alignment"] = "center";
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    selectPreview(fixture, preset);
    const QByteArray title = vertical ? "冬の港" : "The Winter Harbor";
    const QByteArray language = vertical ? "ja" : "en";
    const QByteArray header =
            "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops' xml:lang='"
            + language + "'><head><title>" + title + "</title>"
            + (vertical ? "<style>body{writing-mode:vertical-rl}</style>" : "") + "</head><body>";
    const QByteArray reference = "<a epub:type='noteref' href='note.xhtml#note'>[1]</a>";
    const QByteArray chapter = header
            + (vertical ? "<p>明け方、海を渡った。港で船を降りた。"
                        : "<p>At dawn we crossed the water. In the harbor, we left the boat. ")
            + reference
            + (vertical ? "海岸に沿って家が並んでいた。</p>" : " Houses lined the shore.</p>")
            + (vertical
                       ? QByteArray("<p>波の音が聞こえる。遠くの灯台の光が海の上を渡った。</p>")
                       : QByteArray(
                                 "<p>We heard the waves. The lighthouse beam swept across the sea.</p>"))
                      .repeated(22)
            + "</body></html>";
    const QByteArray note = header + "<aside epub:type='footnote' id='note'>"
            + QByteArray("<p>Two harbor lamps marked the center of the channel. From the shore, "
                         "they appeared one above the other when the boat was on course.</p>")
                      .repeated(12)
            + "</aside></body></html>";
    test::EpubPackage package(title, language);
    package.version = "3.0";
    package.spine = { "harbor.xhtml", "note.xhtml" };
    if (vertical)
        package.spineAttributes = "page-progression-direction='rtl'";
    QVERIFY(writeBook(
            fixture.directory.path(), "harbor.epub",
            test::epub({ { "harbor.xhtml", chapter }, { "note.xhtml", note } }, package)));
    const auto path = fixture.directory.filePath("harbor.epub");
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(dictionaryLanguage, QString::fromLatin1(language));
    auto *reader = fixture.window.readerWindow();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *dictionary = fixture.widget("dictionary");
    auto *footnote = fixture.widget("linkPanel");
    auto *definition = static_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
    auto *noteText = static_cast<ui::PagedText *>(fixture.widget("linkText"));
    QVERIFY(reader && page && dictionary && footnote && definition && noteText);

    const QStringList words =
            vertical ? QStringList{ "港", "船" } : QStringList{ "harbor", "boat" };
    const auto points =
            fixture.coordinateQuery(path, QVector<QPoint>{}, [words](EngineDocument &model) {
                QVector<QPoint> result;
                for (const auto &word : words) {
                    const auto hits = model.searchPage(word, model.page()).hits;
                    if (hits.isEmpty())
                        return QVector<QPoint>{};
                    const auto rects = model.rangeRects(hits.first().start, hits.first().end);
                    if (rects.isEmpty())
                        return QVector<QPoint>{};
                    result.append(rects.first().center());
                }
                return result;
            });
    QCOMPARE(points.size(), 2);
    const auto readingPoint = [&](int index) {
        return points[index] + QPoint(0, page->topHeight());
    };
    const auto name = screenshotVariant(preset, dark);
    QVERIFY(fixture.selectWord(page, readingPoint(0)));
    QTRY_VERIFY(dictionary->isVisible());
    const auto lookupFont = definition->textFont();
    if (customFont)
        QCOMPARE(definition->textWeight(), 4);
    if (customFont) {
        QCOMPARE(lookupFont.family(), QStringLiteral("Libron"));
        QCOMPARE(lookupFont.pixelSize(), ReadingCard::bodyFont("Libron", 140).pixelSize());
    }
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text(), words[0]);
    QTRY_VERIFY(fixture.visible("dictionarySave"));
    const auto *save = fixture.widget("dictionarySave");
    const auto *more = fixture.widget("dictionaryActions");
    QVERIFY(fixture.widget("dictionaryWord")->geometry().right() < more->x());
    QCOMPARE(more->geometry().right() + 1, save->x());
    QCOMPARE(save->geometry().right() + 1, fixture.widget("dictionarySelect")->x());
    if (simulateBrowser) {
        QVERIFY(fixture.press("dictionaryNext"));
        QCOMPARE(definition->page(), 1);
    }
    QVERIFY(fixture.press("dictionaryActions"));
    QTRY_VERIFY(fixture.visible("dictionaryMenuWeb"));
    QVERIFY(!fixture.visible("dictionaryMenuSave"));
    QCOMPARE(fixture.widget("dictionaryMenuWeb")->accessibleName(),
             strings::get("dictionary_panel.search_web"));
    QVERIFY(fixture.visible("dictionaryMenuWikipedia"));
    if (!vertical)
        QVERIFY(capture(fixture, name + "-dictionary-search-options"));
    QVERIFY(fixture.press("dictionaryMenuWeb"));
    if (std::exchange(simulateBrowser, false)) {
        QTRY_VERIFY(BrowserHandoff::activeFor(reader) && !reader->isVisible());
        QVERIFY(nativeBrowser.isVisible());
        const auto size = reader->size();
        QResizeEvent orientationChange(size, size.transposed());
        QCoreApplication::sendEvent(reader, &orientationChange);
        QVERIFY(nativeBrowser.close());
        QTRY_VERIFY(reader->isVisible() && dictionary->isVisible());
        QVERIFY(!fixture.visible("dictionaryMenu"));
        QCOMPARE(qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text(), words[0]);
        QTRY_VERIFY(page->annotationContains(points[0]));
        QCOMPARE(definition->page(), 1);
        QVERIFY(fixture.press("dictionaryPrevious"));
    }
    QVERIFY(fixture.lookupAction("dictionarySearch", "dictionaryMenuWikipedia"));
    QCOMPARE(browserModes, (QVector<BrowserMode>{ BrowserMode::Modal, BrowserMode::Modal }));
    const auto encoded = QUrl::toPercentEncoding(words[0]);
    QCOMPARE(searches,
             (QVector<QUrl>{
                     QUrl::fromEncoded("https://lite.duckduckgo.com/lite/?q=" + encoded),
                     QUrl::fromEncoded("https://en.wikipedia.org/w/index.php?search=" + encoded),
             }));
    browserAvailable = false;
    QVERIFY(fixture.press("dictionaryActions"));
    QTRY_VERIFY(fixture.visible("dictionaryMenuSearch"));
    QVERIFY(!fixture.visible("dictionaryMenuWeb"));
    QVERIFY(!fixture.visible("dictionaryMenuWikipedia"));
    QTest::keyClick(fixture.widget("dictionaryMenu"), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("dictionaryMenu"));
    browserAvailable = true;
    if (!vertical) {
        QByteArray selected = "settingsWebSearchProvider_duckduckgo";
        const QPair<const char *, const char *> providers[] = {
            { "google", "https://www.google.com/search?q=" },
            { "duckduckgo", "https://lite.duckduckgo.com/lite/?q=" },
        };
        for (const auto &provider : providers) {
            const bool showingDefault = selected.endsWith("_duckduckgo");
            QVERIFY(fixture.dismissDictionary());
            QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("readingMenuSettings"));
            QVERIFY(fixture.press("settingsSystem"));
            QVERIFY(revealSettingsOption(fixture, "settingsWebSearchProvider"));
            if (showingDefault)
                QVERIFY(capture(fixture, name + "-dictionary-web-search-setting"));
            QVERIFY(fixture.press("settingsWebSearchProvider"));
            QTRY_VERIFY(fixture.visible("settingsWebSearchProviderPopup"));
            const auto *choices = dynamic_cast<ui::RadioList *>(
                    fixture.widget("settingsWebSearchProviderChoices"));
            QVERIFY(choices);
            QCOMPARE(choices->options().size(), 2);
            const auto *radio = qobject_cast<QCheckBox *>(fixture.widget(selected.constData()));
            QVERIFY(radio && radio->isChecked());
            QVERIFY(!radio->accessibleDescription().isEmpty());
            if (showingDefault)
                QVERIFY(capture(fixture, name + "-dictionary-web-search-providers"));
            const auto optionName = QByteArray("settingsWebSearchProvider_") + provider.first;
            auto *option = fixture.widget(optionName.constData());
            QVERIFY(option && fixture.revealCardRow(option));
            QVERIFY(!option->accessibleDescription().isEmpty());
            QVERIFY(fixture.click(option));
            QTRY_VERIFY(!fixture.visible("settingsWebSearchProviderPopup"));
            QVERIFY(fixture.press("settingsClose"));
            QTRY_VERIFY(!fixture.visible("settingsPanel")
                        && !fixture.state().value("busy").toBool());
            QTRY_COMPARE(
                    storage::readJson(fixture.paths.preferences()).value("web_search_provider"),
                    QJsonValue(QLatin1String(provider.first)));
            QVERIFY(fixture.selectWord(page, readingPoint(0)));
            QTRY_VERIFY(dictionary->isVisible());
            QVERIFY(fixture.press("dictionaryActions"));
            QVERIFY(fixture.press("dictionaryMenuWeb"));
            QCOMPARE(searches.constLast(),
                     QUrl::fromEncoded(QByteArray(provider.second) + encoded));
            selected = optionName;
        }
    }
    if (phonePreset(preset)) {
        const auto preferences = storage::readJson(fixture.paths.preferences());
        QCOMPARE(dictionary->width(), reader->width());
        QVERIFY(!fixture.visible("dictionaryResize"));
        QVERIFY(fixture.visible("dictionarySelect"));
        QVERIFY(capture(fixture,
                        name + (vertical ? "-dictionary-card-vertical" : "-dictionary-card")));
        QVERIFY(capture(fixture,
                        name
                                + (vertical ? "-dictionary-card-expanded-vertical"
                                            : "-dictionary-card-expanded")));
        QVERIFY(fixture.press("dictionaryNext"));
        QCOMPARE(definition->page(), 1);
        QVERIFY(fixture.dismissDictionary());

        const auto reference = fixture.linkPoint(path, "[1]");
        QVERIFY(reference.x() >= 0);
        QVERIFY(fixture.click(page, reference));
        QTRY_VERIFY(footnote->isVisible());
        QCOMPARE(noteText->textFont().family(), lookupFont.family());
        QCOMPARE(noteText->textFont().pixelSize(), lookupFont.pixelSize());
        QCOMPARE(footnote->width(), page->width());
        QVERIFY(!fixture.visible("linkResize"));
        QVERIFY(fixture.visible("linkOpen"));
        QVERIFY(capture(fixture,
                        name + (vertical ? "-footnotes-card-vertical" : "-footnotes-card")));
        QVERIFY(fixture.press("linkNext"));
        QCOMPARE(noteText->page(), 1);
        QCOMPARE(storage::readJson(fixture.paths.preferences()).value("reading_cards_expanded"),
                 preferences.value("reading_cards_expanded"));
        return;
    }
    const int availableWidth = page->width() - 2 * ui::px(20);
    if (preset == 1 || preset == 2)
        QCOMPARE(dictionary->width(), availableWidth);
    else
        QVERIFY(dictionary->width() < reader->width());
    QVERIFY(!dictionary->geometry().contains(page->mapTo(reader, readingPoint(0))));
    auto *selector = fixture.widget("dictionarySelect");
    QVERIFY(selector && selector->isVisible());
    QVERIFY(fixture.press("dictionarySelect"));
    QTRY_VERIFY(fixture.visible("dictionaryChoices"));
    // A short landscape card fits one dictionary group per page. Row
    // numbers start at zero on each page.
    const bool paged = fixture.visible("dictionaryChoicesNext");
    if (paged)
        QVERIFY(fixture.press("dictionaryChoicesNext"));
    const auto *choice = paged ? "dictionaryChoice0" : "dictionaryChoice1";
    QTRY_VERIFY(fixture.visible(choice));
    QCOMPARE(fixture.widget(choice)->toolTip(), QString("Other dictionary"));
    QVERIFY(fixture.press(choice));
    QTRY_COMPARE(selector->toolTip(), QString("Other dictionary"));
    QVERIFY(dictionary->width() < reader->width());
    QVERIFY(fixture.visible("dictionaryActions"));
    QVERIFY(!fixture.visible("dictionarySearch"));
    QVERIFY(fixture.visible("dictionaryEditWord"));
    QVERIFY(!fixture.visible("dictionaryClose"));
    QVERIFY(fixture.press("dictionaryActions"));
    QTRY_VERIFY(fixture.visible("dictionaryMenuSearch"));
    QVERIFY(!fixture.visible("dictionaryMenuEdit"));
    QTest::keyClick(fixture.widget("dictionaryMenu"), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("dictionaryMenu"));
    QVERIFY(definition->pages() > 1);
    QVERIFY(capture(fixture, name + (vertical ? "-dictionary-card-vertical" : "-dictionary-card")));
    const auto containsPosition = [](ui::PagedText *text, int position) {
        const int page = text->page();
        return text->pageStartPosition() <= position
                && (page + 1 == text->pages() || text->pageStartPosition(page + 1) > position);
    };
    QVERIFY(fixture.press("dictionaryNext"));
    QCOMPARE(definition->page(), 1);
    const int definitionPosition = definition->pageStartPosition();
    QVERIFY(definitionPosition > 0);
    const QPair<int, int> definitionWord{ definitionPosition, definitionPosition + 1 };
    definition->setWordSelection(definitionWord);
    QVERIFY(fixture.press("dictionaryResize"));
    QVERIFY(containsPosition(definition, definitionPosition));
    QCOMPARE(definition->wordSelection(), definitionWord);
    QCOMPARE(dictionary->width(), reader->width());
    QVERIFY(fixture.visible("dictionarySelect"));
    QVERIFY(fixture.visible("dictionaryActions"));
    QVERIFY(!fixture.visible("dictionaryClose"));
    QVERIFY(capture(fixture,
                    name
                            + (vertical ? "-dictionary-card-expanded-vertical"
                                        : "-dictionary-card-expanded")));
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences())
                        .value("reading_cards_expanded")
                        .toBool());
    QVERIFY(fixture.dismissDictionary());

    QVERIFY(fixture.selectWord(page, readingPoint(1)));
    QTRY_VERIFY(dictionary->isVisible());
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("dictionaryWord"))->text(), words[1]);
    QCOMPARE(dictionary->width(), reader->width());
    QVERIFY(fixture.dismissDictionary());

    const auto referencePoint = fixture.linkPoint(path, "[1]");
    QVERIFY(referencePoint.x() >= 0);
    QVERIFY(fixture.click(page, referencePoint));
    QTRY_VERIFY(footnote->isVisible());
    QCOMPARE(noteText->textFont().family(), lookupFont.family());
    QCOMPARE(noteText->textFont().pixelSize(), lookupFont.pixelSize());
    QCOMPARE(noteText->textWeight(), definition->textWeight());
    QCOMPARE(footnote->width(), page->width());
    QVERIFY(fixture.visible("linkOpen"));
    QVERIFY(fixture.press("linkResize"));
    if (preset == 1 || preset == 2)
        QCOMPARE(footnote->width(), availableWidth);
    else
        QVERIFY(footnote->width() < page->width());
    QVERIFY(!footnote->geometry().contains(page->mapTo(reader, referencePoint)));
    QVERIFY(fixture.visible("linkOpen"));
    QVERIFY(noteText->pages() > 1);
    QVERIFY(capture(fixture, name + (vertical ? "-footnotes-card-vertical" : "-footnotes-card")));
    QVERIFY(fixture.press("linkNext"));
    QCOMPARE(noteText->page(), 1);
    const int notePosition = noteText->pageStartPosition();
    QVERIFY(notePosition > 0);
    QVERIFY(fixture.press("linkResize"));
    QVERIFY(containsPosition(noteText, notePosition));
    QVERIFY(fixture.press("linkResize"));
    QCOMPARE(noteText->page(), 1);
    QVERIFY(fixture.press("linkClose"));
    QVERIFY(fixture.click(page, referencePoint));
    QTRY_VERIFY(footnote->isVisible());
    QVERIFY(footnote->width() < page->width());
    QCOMPARE(noteText->page(), 0);
    if (customFont) {
        noteText->setHtml(QStringLiteral("<p align='left'>A short note.</p>"));
        const auto sample = noteText->grab().toImage();
        const auto ink = returnInkBounds(sample, sample.rect(), dark);
        QVERIFY(!ink.isEmpty());
        QVERIFY(qAbs(ink.center().x() - sample.rect().center().x()) <= 3);
    }
    QVERIFY(fixture.press("linkClose"));
    QVERIFY(fixture.selectWord(page, readingPoint(0)));
    QTRY_VERIFY(dictionary->isVisible());
    QVERIFY(dictionary->width() < reader->width());
}
} // namespace desktop_tests
