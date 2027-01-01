#include "app/reader/navigation/link_panel.h"
#include "suite.h"
#include "fixture.h"
#include "app/reader/navigation/navigation_controller.h"

using namespace lifecycle;

void ReaderLifecycleTests::staleSearchReplyIgnored()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *search = host.window()->findChild<QPushButton *>("readingMenuSearchOpen");
    QVERIFY(search);
    QTRY_VERIFY(search->isVisible());
    QVERIFY(click(canvas, search));
    auto *query = host.window()->findChild<QLineEdit *>("searchQuery");
    QVERIFY(query);
    QTRY_VERIFY(query->isVisible());
    // A book-wide search with many matches, replaced by one with none in
    // the same GUI turn, so no reply to the first can arrive in between.
    query->setText("chapter");
    emit query->returnPressed();
    query->setText("zqxjv");
    emit query->returnPressed();
    auto *status = host.window()->findChild<QLabel *>("searchStatus");
    QVERIFY(status);
    const auto none = strings::get("search_panel.no_matches_found");
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), none, 10000);
    // The engine worker runs jobs in order. Once a later request answers,
    // every reply to the first search has been delivered or dropped.
    bool drained = false;
    host.session()->pageSummary(host.session()->page(),
                                [&](const kobalt::PageSummary &) { drained = true; });
    QTRY_VERIFY(drained);
    QCoreApplication::processEvents();
    QCOMPARE(status->text(), none);
    auto *row = host.window()->findChild<QPushButton *>("searchResult0");
    QVERIFY(!row || !row->isVisible());
}

void ReaderLifecycleTests::searchPanelReuseDropsOldDetails()
{
    QVector<SearchHit> matches;
    bool complete = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!host.session()->busy());
    host.session()->search(
            "reader",
            [&](SearchBatch batch) {
                matches += batch.hits;
                complete = batch.done;
            },
            SearchScope::Book, {}, false);
    QTRY_VERIFY_WITH_TIMEOUT(complete, 10000);
    QVERIFY(!matches.isEmpty());
    host.session()->cancelSearch();

    // Keep the session, panel and controller alive so only the change of
    // search ownership can reject the queued reply.
    bool stale = false;
    QVector<SearchHit> current;
    SearchPanel panel(nullptr, {});
    reader::OverlayPiece<LinkPanel> linkPanel;
    reader::OverlayPiece<SearchPanel> searchPanel;
    reader::NavigationController navigation(
            *host.session(), [] { return false; }, linkPanel, searchPanel);
    const auto attach = [&] {
        searchPanel.adopt(&panel);
        navigation.attachSearch(
                panel, [&](bool) { navigation.stopSearch(); }, [] { return false; });
    };
    attach();
    const auto origin = navigation.prepareSearch("reader");
    QVERIFY(!origin.position.isEmpty());
    navigation.updatePrintedPages({ { origin.position, "vii" } });
    navigation.stopSearch();
    QCOMPARE(navigation.prepareSearch({}).printedPage, QString("vii"));

    // Rebuilding discards the old results without losing the passage. Keep
    // the same panel alive so its QPointer cannot mask a stale callback.
    panel.detailsRequested({ matches.first() }, [&](QVector<SearchHit>) { stale = true; });
    navigation.detachPanels();
    QVERIFY(!panel.detailsRequested && !panel.requested && !panel.selected);
    navigation.resetPanels();
    QVERIFY(!searchPanel.built());
    reader::OverlayManager::Inventory inventory;
    navigation.addPanels(inventory);
    attach();
    QCOMPARE(navigation.prepareSearch({}).printedPage, QString("vii"));
    panel.detailsRequested({ matches.first() }, [&](QVector<SearchHit> hits) { current = hits; });
    QTRY_COMPARE(current.size(), 1);
    QVERIFY(!stale);
    current.clear();

    // Release and reuse in the same GUI turn, before either excerpt arrives.
    panel.detailsRequested({ matches.first() }, [&](QVector<SearchHit>) { stale = true; });
    navigation.releaseSearch(panel);
    QVERIFY(!panel.detailsRequested && !panel.requested && !panel.selected);
    QVERIFY(navigation.historyPositions().isEmpty());
    attach();
    panel.detailsRequested({ matches.first() }, [&](QVector<SearchHit> hits) { current = hits; });
    QTRY_COMPARE(current.size(), 1);
    QVERIFY(!current.first().text.isEmpty());
    QVERIFY(!stale);
}

// Checks that a search highlight stays when an unedited panel opens and is gone after a text-size or margin change.
void ReaderLifecycleTests::searchHighlightClearsOnReflow_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("layout");
    QTest::newRow("text-light") << false << false;
    QTest::newRow("text-dark") << true << false;
    QTest::newRow("layout-light") << false << true;
    QTest::newRow("layout-dark") << true << true;
}

void ReaderLifecycleTests::searchHighlightClearsOnReflow()
{
    QFETCH(bool, dark);
    QFETCH(bool, layout);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    host.session()->setDarkMode(dark);
    QTRY_VERIFY(!host.session()->busy());
    QVector<SearchHit> hits;
    bool searched = false;
    host.session()->search("reader", [&](SearchBatch batch) {
        hits += batch.hits;
        searched = batch.done;
    });
    QTRY_VERIFY(searched);
    QVERIFY(!hits.isEmpty());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSearchOpen")));
    auto *query = host.window()->findChild<QLineEdit *>("searchQuery");
    auto *status = host.window()->findChild<QLabel *>("searchStatus");
    QVERIFY(query && status);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchScope")));
    QVERIFY(click(canvas, host.window()->findChild<QAbstractButton *>("searchScope3")));
    query->setText("reader");
    emit query->returnPressed();
    QTRY_COMPARE(status->text(), strings::get("search_panel.search_complete"));
    auto *result = host.window()->findChild<QPushButton *>("searchResult0");
    QTRY_VERIFY(result && result->isVisible());
    QVERIFY(click(canvas, result));
    QTRY_VERIFY(!host.session()->busy());
    bool drained = false;
    host.session()->pageSummary(host.session()->page(),
                                [&](const kobalt::PageSummary &) { drained = true; });
    QTRY_VERIFY(drained);
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QVector<QRect> rectangles;
    drained = false;
    host.session()->rangeRects(hits.first().start, hits.first().end, [&](QVector<QRect> result) {
        rectangles = result;
        drained = true;
    });
    QTRY_VERIFY(drained);
    QVERIFY(!rectangles.isEmpty());
    // Compare page pixels against the same frame with its temporary mark
    // removed. Opening an unedited panel must keep the original highlight.
    const auto marked = page->snapshot();
    page->mark({});
    QVERIFY(page->snapshot() != marked);
    page->mark(rectangles);
    QCOMPARE(page->snapshot(), marked);
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *tab =
            host.window()->findChild<QPushButton *>(layout ? "navigationLayout" : "navigationText");
    QVERIFY(click(canvas, tab));
    QCOMPARE(page->snapshot(), marked);
    auto *step =
            layout ? host.window()->findChild<QPushButton *>("appearanceWider") : sizeStep(host);
    QTRY_VERIFY(step && step->isVisible() && step->isEnabled());
    QVERIFY(click(canvas, step));
    QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                && !inspectReader(host)["preview_busy"].toBool());
    QVERIFY(page->image.cacheKey() != host.session()->image().cacheKey());
    const auto preview = page->snapshot();
    page->mark({});
    QCOMPARE(page->snapshot(), preview);
    QVERIFY(click(canvas, tab));
    QTRY_VERIFY(!host.session()->busy() && !inspectReader(host)["preview_ready"].toBool());
    const auto applied = page->snapshot();
    page->mark({});
    QCOMPARE(page->snapshot(), applied);
}

// Searches beyond both old caps and switches scope through the production controls.
void ReaderLifecycleTests::searchScopesAndPagination()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    int referenceCount = 0;
    bool referenceDone = false;
    host.session()->search("e", [&](SearchBatch batch) {
        referenceCount += batch.hits.size();
        referenceDone = batch.done;
    });
    QTRY_VERIFY_WITH_TIMEOUT(referenceDone, 15000);
    QVERIFY(referenceCount > 1000);
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSearchOpen")));
    auto *scopeStatus = host.window()->findChild<QLabel *>("searchScopeStatus");
    QVERIFY(scopeStatus && scopeStatus->isVisible());
    QCOMPARE(host.window()->findChild<QWidget *>("searchQuery")->y(), 0);
    QVERIFY(host.window()->findChild<QWidget *>("menuClock")->isVisible());
    QVERIFY(host.window()->findChild<QWidget *>("menuBattery")->isVisible());
    auto *panel = dynamic_cast<SearchPanel *>(host.window()->findChild<QWidget *>("search"));
    QVERIFY(panel && panel->y() > 0);
    // Center the visible caption ink, not the font's ascent/descent box.
    const auto scopeImage = scopeStatus->grab().toImage();
    int inkTop = scopeImage.height(), inkBottom = -1;
    for (int y = 0; y < scopeImage.height(); ++y)
        for (int x = 0; x < scopeImage.width(); ++x)
            if (qGray(scopeImage.pixel(x, y)) < 128) {
                inkTop = qMin(inkTop, y);
                inkBottom = qMax(inkBottom, y);
            }
    QVERIFY(inkBottom >= inkTop);
    QVERIFY(qAbs(inkTop - (scopeImage.height() - 1 - inkBottom)) <= 2);
    QCOMPARE(scopeStatus->text(),
             strings::get("search_panel.now_searching")
                     .arg(strings::get("search_panel.whole_book")));
    auto *scope = host.window()->findChild<QPushButton *>("searchScope");
    QVERIFY(scope && click(canvas, scope));
    auto *defaultScope = host.window()->findChild<QAbstractButton *>("searchScope3");
    QVERIFY(defaultScope && defaultScope->isChecked());
    // A batch delivered while the picker is open must stay behind it.
    SearchBatch batch;
    batch.hits.append({ "1", "2", "Before", "match", "after", 1 });
    panel->append(batch);
    auto *picker = panel->findChild<QWidget *>("searchScopes");
    auto *firstRow = panel->findChild<QWidget *>("searchResult0");
    QVERIFY(picker && picker->isVisible() && firstRow);
    auto *target = panel->childAt(firstRow->geometry().center());
    QVERIFY(target == picker || picker->isAncestorOf(target));
    QVERIFY(click(canvas, host.window()->findChild<QAbstractButton *>("searchScope3")));
    auto *query = host.window()->findChild<QLineEdit *>("searchQuery");
    auto *status = host.window()->findChild<QLabel *>("searchStatus");
    QVERIFY(query && status);
    query->setText("e");
    emit query->returnPressed();
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("search_panel.search_complete"), 15000);
    QCOMPARE(scopeStatus->text(),
             strings::get("search_panel.matches_in_scope")
                     .arg(strings::get("search_panel.matches").arg(strings::count(referenceCount)),
                          strings::get("search_panel.whole_book")));
    auto *options = panel->findChild<QPushButton *>("searchOptions");
    auto *original = panel->findChild<QPushButton *>("searchOriginal");
    QVERIFY(original && original->isVisible() && !original->icon().isNull());
    QVERIFY(original->y() > firstRow->geometry().bottom());
    auto *location = original->findChild<QLabel *>("searchOriginalLocation");
    QVERIFY(location && location->isVisible() && !location->text().isEmpty());
    QVERIFY(location->x() > original->width() / 2);
    QCOMPARE(original->height(), int(ui::metrics::list::oneLine));
    // Even when a full excerpt cannot fit, keep the return action tappable.
    const auto fullSize = panel->size();
    const int shortHeight = firstRow->y() + firstRow->height() - 10 + original->height()
            + ui::metrics::chrome::actionHeight;
    panel->resize(fullSize.width(), shortHeight);
    QVERIFY(firstRow->geometry().bottom() < original->y());
    panel->resize(fullSize);
    const auto unfiltered = scopeStatus->text();
    for (bool enabled : { true, false }) {
        QVERIFY(options && click(canvas, options));
        QVERIFY(click(canvas, panel->findChild<QAbstractButton *>("searchWholeWords")));
        QVERIFY(click(canvas, panel->findChild<QAbstractButton *>("searchMatchCase")));
        QVERIFY(click(canvas, panel->findChild<QPushButton *>("searchOptionsApply")));
        QCOMPARE(panel->options().wholeWords, enabled);
        QCOMPARE(panel->options().matchCase, enabled);
        QCOMPARE(options->isChecked(), enabled);
        QTRY_VERIFY_WITH_TIMEOUT(status->text() != strings::get("search_panel.searching"), 15000);
        QCOMPARE(scopeStatus->text() != unfiltered, enabled);
    }
    auto *jump = host.window()->findChild<QPushButton *>("searchPageJump");
    QVERIFY(jump && click(canvas, jump));
    auto *number = host.window()->findChild<QLineEdit *>("searchPageNumber");
    auto *go = host.window()->findChild<QPushButton *>("searchPageGo");
    QVERIFY(number && go);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchPageKey1")));
    QCOMPARE(number->text(), QString("2"));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchPageKey11")));
    QVERIFY(number->text().isEmpty());
    QVERIFY(!go->isEnabled());
    number->setText("12");
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchPageKey9")));
    QVERIFY(number->text().isEmpty());
    number->setText("0");
    QVERIFY(!go->isEnabled());
    number->setText("999999");
    QVERIFY(!go->isEnabled());
    const auto *validator = static_cast<const QIntValidator *>(number->validator());
    const int lastPage = validator->top();
    number->setText(QString::number(lastPage));
    QVERIFY(go->isEnabled() && click(canvas, go));
    auto *last = host.window()->findChild<QPushButton *>(
            QString("searchResult%1").arg(referenceCount - 1));
    QVERIFY(last && last->isVisible());
    QTRY_VERIFY(last->isEnabled());
    QVERIFY(!last->accessibleName().isEmpty());
    QCOMPARE(host.window()->findChild<QLabel *>("searchPage")->text(),
             strings::get("search_panel.result_pages").arg(lastPage).arg(lastPage));
    // Cancel a different page number, then clear the query and resume the same results page.
    const auto finalExcerpt = last->accessibleName();
    const auto pageCaption = panel->findChild<QLabel *>("searchPage")->text();
    QTRY_VERIFY(!panel->findChild<QWidget *>("searchPageDialog"));
    QVERIFY(click(canvas, jump));
    QVERIFY(click(canvas, panel->findChild<QPushButton *>("searchPageKey0")));
    QCOMPARE(panel->findChild<QLineEdit *>("searchPageNumber")->text(), QString("1"));
    QVERIFY(click(canvas, panel->findChild<QPushButton *>("searchPageCancel")));
    QTRY_VERIFY(!panel->findChild<QWidget *>("searchPageDialog"));
    QCOMPARE(panel->findChild<QLabel *>("searchPage")->text(), pageCaption);
    QVERIFY(last->isVisible() && last->accessibleName() == finalExcerpt);
    QVERIFY(click(canvas, panel->findChild<QPushButton *>("searchClear")));
    QVERIFY(query->text().isEmpty());
    QVERIFY(!original->isVisible() && !panel->findChild<QLabel *>("searchPage")->isVisible());
    QVERIFY(click(canvas, panel->findChild<QPushButton *>("searchPreviousResults")));
    QCOMPARE(query->text(), QString("e"));
    QCOMPARE(panel->findChild<QLabel *>("searchPage")->text(), pageCaption);
    last = panel->findChild<QPushButton *>(QString("searchResult%1").arg(referenceCount - 1));
    QVERIFY(last && last->isVisible());
    QTRY_COMPARE(last->accessibleName(), finalExcerpt);
    QTRY_VERIFY(last->isEnabled());
    // A delayed reply for the previous results page cannot replace the current rows.
    const auto resolve = panel->detailsRequested;
    QVector<std::function<void()>> replies;
    panel->detailsRequested = [&](QVector<SearchHit> hits,
                                  std::function<void(QVector<SearchHit>)> finished) {
        resolve(hits, [&, finished](QVector<SearchHit> resolved) {
            replies.append([finished, resolved] { finished(resolved); });
        });
    };
    const auto lastDescription = last->accessibleName();
    initializeDiagnostics(profile + "/diagnostics", false);
    pauseDiagnostics(false);
    QVector<double> timings;
    const auto resetDiagnostics = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    QVERIFY(!diagnosticsActive());
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchPrevious")));
    QTRY_COMPARE(replies.size(), 1);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchNext")));
    QTRY_COMPARE(replies.size(), 2);
    last = host.window()->findChild<QPushButton *>(
            QString("searchResult%1").arg(referenceCount - 1));
    QVERIFY(last && !last->isEnabled());
    // Enabling diagnostics after dispatch must not time an unstarted request.
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "search-visible-details")
            timings.append(event.value("elapsed_ms").toDouble(-1));
    });
    replies[0]();
    QVERIFY(!last->isEnabled() && last->accessibleName().isEmpty());
    replies[1]();
    QVERIFY(last->isEnabled());
    QCOMPARE(last->accessibleName(), lastDescription);
    QVERIFY(timings.isEmpty());

    QElapsedTimer request;
    request.start();
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchPrevious")));
    QTRY_COMPARE(replies.size(), 3);
    replies[2]();
    QCOMPARE(timings.size(), 1);
    QVERIFY(timings.first() >= 0 && timings.first() <= request.nsecsElapsed() / 1e6);
    panel->detailsRequested = resolve;
    QVERIFY(click(canvas, scope));
    auto *whole = host.window()->findChild<QAbstractButton *>("searchScope3");
    QVERIFY(whole && whole->isChecked());
    QVERIFY(click(canvas, host.window()->findChild<QAbstractButton *>("searchScope1")));
    QCOMPARE(scopeStatus->text(), QStringLiteral("0 matches up to this page so far"));
    QTRY_VERIFY_WITH_TIMEOUT(status->text() != strings::get("search_panel.searching"), 10000);
    query->clear();
    for (int id : { 0, 1, 2, 3 }) {
        QVERIFY(click(canvas, scope));
        auto *option =
                host.window()->findChild<QAbstractButton *>(QString("searchScope%1").arg(id));
        auto *icon = host.window()->findChild<QWidget *>(QString("searchScopeIcon%1").arg(id));
        QVERIFY(option && icon && icon->isVisible());
        QVERIFY(icon->geometry().center().x() > option->width() / 2);
        const QSize iconSize = icon->size();
        const auto expected = icon->grab().toImage().convertToFormat(QImage::Format_RGB32);
        QVERIFY(click(canvas, option));
        const auto actual = scope->grab()
                                    .toImage()
                                    .copy((scope->width() - iconSize.width()) / 2,
                                          (scope->height() - iconSize.height()) / 2,
                                          iconSize.width(), iconSize.height())
                                    .convertToFormat(QImage::Format_RGB32);
        QCOMPARE(actual, expected);
    }
    // Show the first full page immediately, then throttle further progress updates.
    host.session()->cancelSearch();
    SearchBatch progress;
    progress.reset = true;
    progress.hits.append({ "first", "end", "Before", "match", "after", 0 });
    panel->append(progress);
    auto *counter = panel->findChild<QLabel *>("searchPage");
    QVERIFY(counter);
    const auto firstCounter = counter->text();
    progress.reset = false;
    progress.hits.clear();
    for (int i = 0; i < 40; ++i)
        progress.hits.append({ QString::number(i), "end", "Before", "match", "after", i });
    panel->append(progress);
    QVERIFY(counter->text() != firstCounter);
    const auto fullCounter = counter->text();
    const auto fullStatus = scopeStatus->text();
    QElapsedTimer progressTime;
    progressTime.start();
    for (auto &hit : progress.hits)
        hit.start += QStringLiteral("-next");
    panel->append(progress);
    panel->resize(panel->width() - 1, panel->height());
    QCOMPARE(counter->text(), fullCounter);
    QCOMPARE(scopeStatus->text(), fullStatus);
    // Keep the picker open as the next batch makes another page available.
    jump->click();
    QPointer<QWidget> dialog = panel->findChild<QWidget *>("searchPageDialog");
    QVERIFY(dialog && dialog->isVisible());
    number = dialog->findChild<QLineEdit *>("searchPageNumber");
    go = dialog->findChild<QPushButton *>("searchPageGo");
    auto *range = dialog->findChild<QLabel *>("modalDescription");
    QVERIFY(number && go && range);
    validator = static_cast<const QIntValidator *>(number->validator());
    const int nextPage = validator->top() + 1;
    number->setText(QString::number(nextPage));
    QVERIFY(!go->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(scopeStatus->text() != fullStatus, 3000);
    QVERIFY(progressTime.elapsed() >= 2000);
    QVERIFY(counter->text() != fullCounter);
    QVERIFY(dialog && dialog->isVisible() && go->isEnabled());
    progress.hits.clear();
    progress.done = true;
    panel->append(progress);
    QCOMPARE(status->text(), strings::get("search_panel.search_complete"));
    QVERIFY(!status->isVisible());
    int rowsPerPage = 0;
    while (auto *row =
                   panel->findChild<QPushButton *>(QString("searchResult%1").arg(rowsPerPage))) {
        if (!row->isVisible())
            break;
        ++rowsPerPage;
    }
    QVERIFY(rowsPerPage > 0);
    const int resultPages = (81 + rowsPerPage - 1) / rowsPerPage;
    QCOMPARE(counter->text(), strings::get("search_panel.result_pages").arg(1).arg(resultPages));
    QCOMPARE(validator->top(), resultPages);
    QCOMPARE(range->text(), strings::get("search_panel.page_range").arg(resultPages));
    QCOMPARE(number->text(), QString::number(nextPage));
    QVERIFY(go->isEnabled() && click(canvas, go));
    QCOMPARE(counter->text(),
             strings::get("search_panel.result_pages").arg(nextPage).arg(resultPages));
    // Every scope uses plain digits, including on devices with different grouping rules.
    const auto previousLocale = QLocale();

    struct RestoreLocale
    {
        QLocale locale;

        ~RestoreLocale() { QLocale::setDefault(locale); }
    } restoreLocale{ previousLocale };

    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    const char *suffixes[] = { " in Current chapter", " up to this page", " after this page",
                               " in Whole book" };
    for (int id : { 0, 1, 2, 3 }) {
        QVERIFY(click(canvas, scope));
        QVERIFY(click(
                canvas,
                host.window()->findChild<QAbstractButton *>(QString("searchScope%1").arg(id))));
        for (int count : { 0, 1, 1288 }) {
            SearchBatch sample;
            sample.reset = sample.done = true;
            for (int i = 0; i < count; ++i)
                sample.hits.append({ QString::number(i), "end", "Before", "match", "after", i });
            panel->append(sample);
            const auto matches =
                    strings::get(count == 1 ? "search_panel.match" : "search_panel.matches")
                            .arg(strings::count(count));
            QCOMPARE(scopeStatus->text(), matches + QString::fromLatin1(suffixes[id]));
            QCOMPARE(counter->isVisible(), count > 0);
            if (count == 1)
                QCOMPARE(counter->text(), strings::get("search_panel.result_pages").arg(1).arg(1));
        }
    }
    const auto expectedScopeStatus = strings::get("search_panel.matches_in_scope")
                                             .arg(strings::get("search_panel.matches").arg("1,288"),
                                                  strings::get("search_panel.whole_book"));
    QCOMPARE(scopeStatus->text(), expectedScopeStatus);
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    panel->resize(panel->width() - 1, panel->height());
    QCOMPARE(scopeStatus->text(), expectedScopeStatus);
    SearchBatch partial;
    partial.reset = true;
    partial.hits.append({ "first", "end", "Before", "match", "after", 0 });
    panel->append(partial);
    QCOMPARE(counter->text(), strings::get("search_panel.result_pages_so_far").arg(1).arg(1));
    QVERIFY(!status->isVisible());
    const auto partialStatus = strings::get("search_panel.matches_so_far_in_scope")
                                       .arg(strings::get("search_panel.match").arg(1),
                                            strings::get("search_panel.whole_book"));
    QCOMPARE(scopeStatus->text(), partialStatus);
    panel->stop();
    QCOMPARE(status->text(), strings::get("search_panel.search_stopped"));
    panel->resize(panel->width() - 1, panel->height());
    QCOMPARE(scopeStatus->text(), partialStatus);
    QCOMPARE(counter->text(), strings::get("search_panel.result_pages_so_far").arg(1).arg(1));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("searchBack")));
}

void ReaderLifecycleTests::searchSurvivesReflow_data()
{
    QTest::addColumn<QString>("interruption");
    QTest::newRow("queued-reply") << QString("queued-reply");
    QTest::newRow("partial-results") << QString("partial-results");
    QTest::newRow("reopen-partial") << QString("reopen-partial");
    QTest::newRow("completed-results") << QString("completed-results");
    QTest::newRow("busy-submit") << QString("busy-submit");
    QTest::newRow("replaced-query") << QString("replaced-query");
    QTest::newRow("closed-query") << QString("closed-query");
}

void ReaderLifecycleTests::searchSurvivesReflow()
{
    QFETCH(QString, interruption);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    int referenceCount = 0;
    bool referenceDone = false;
    host.session()->search("reader", [&](SearchBatch batch) {
        referenceCount += batch.hits.size();
        referenceDone = batch.done;
    });
    QTRY_VERIFY_WITH_TIMEOUT(referenceDone, 10000);
    QVERIFY(referenceCount > 0 && referenceCount < 500);
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *openSearch = host.window()->findChild<QPushButton *>("readingMenuSearchOpen");
    QVERIFY(openSearch && click(canvas, openSearch));
    auto *panel = host.window()->findChild<QWidget *>("search");
    auto *query = host.window()->findChild<QLineEdit *>("searchQuery");
    auto *status = host.window()->findChild<QLabel *>("searchStatus");
    auto *back = host.window()->findChild<QPushButton *>("searchBack");
    QVERIFY(panel && query && status && back);
    QTRY_VERIFY(panel->isVisible());
    auto *scope = host.window()->findChild<QPushButton *>("searchScope");
    QVERIFY(scope && click(canvas, scope));
    auto *whole = host.window()->findChild<QAbstractButton *>("searchScope3");
    QVERIFY(whole && click(canvas, whole));
    // Drain prior worker replies before intercepting this search's delivery.
    bool drained = false;
    host.session()->pageSummary(host.session()->page(),
                                [&](const kobalt::PageSummary &) { drained = true; });
    QTRY_VERIFY(drained);
    QCoreApplication::processEvents();
    auto *application = static_cast<NativeTestApplication *>(qApp);

    struct RestoreSearchDispatch
    {
        NativeTestApplication *application;

        ~RestoreSearchDispatch()
        {
            application->beforeEvent = {};
            application->afterEvent = {};
            engineActivity().pause(false);
        }
    } restoreDispatch{ application };

    const QSize resized(nativeSize.width() - 80, nativeSize.height() - 240);
    bool interrupted = false;
    if (interruption == "queued-reply") {
        application->beforeEvent = [&](QObject *object, QEvent *event) {
            if (object != qApp || event->type() != QEvent::MetaCall || interrupted) {
                return;
            }
            application->beforeEvent = {};
            interrupted = true;
            // The worker has posted a completed batch, but its GUI reply
            // must not append after resize invalidates that layout.
            host.session()->resize(resized);
        };
    } else if (interruption == "partial-results" || interruption == "reopen-partial") {
        application->afterEvent = [&](QObject *object, QEvent *event) {
            if (object != qApp || event->type() != QEvent::MetaCall || interrupted
                || status->text() == strings::get("search_panel.search_complete")) {
                return;
            }
            auto *result = host.window()->findChild<QPushButton *>("searchResult0");
            if (!result || !result->isVisible() || !result->isEnabled()) {
                return;
            }
            application->afterEvent = {};
            interrupted = true;
            if (interruption == "reopen-partial")
                result->click();
            else
                // A restarted query must replace the already appended batch.
                host.session()->resize(resized);
        };
    } else if (interruption != "completed-results") {
        engineActivity().pause(true);
        host.session()->resize(resized);
        QVERIFY(host.session()->busy());
        interrupted = true;
    }
    query->setText("reader");
    emit query->returnPressed();
    if (interruption == "completed-results") {
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("search_panel.search_complete"),
                                  10000);
        auto *first = panel->findChild<QPushButton *>("searchResult0");
        QVERIFY(first);
        QTRY_VERIFY(first->isEnabled());
        engineActivity().pause(true);
        host.session()->resize(resized);
        QVERIFY(host.session()->busy());
        // A new visible range asks for details while rendering rejects the request.
        panel->resize(panel->width(), panel->height() - 240);
        QVERIFY(!first->isEnabled());
        // The old layout still says "Search complete" until the restarted
        // search delivers its first batch. Observe it during delivery so
        // even a scan that finishes between two test polls is counted.
        application->afterEvent = [&](QObject *object, QEvent *event) {
            if (object == qApp && event->type() == QEvent::MetaCall
                && status->text() == strings::get("search_panel.searching")) {
                application->afterEvent = {};
                interrupted = true;
            }
        };
    }
    if (interruption == "replaced-query") {
        query->setText("zqxjv");
        emit query->returnPressed();
    } else if (interruption == "closed-query") {
        QVERIFY(click(canvas, back));
        QVERIFY(!panel->isVisible());
    }
    engineActivity().pause(false);
    QTRY_VERIFY(interrupted);
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy(), 10000);
    const auto none = strings::get("search_panel.no_matches_found");
    if (interruption == "reopen-partial") {
        QVERIFY(!panel->isVisible());
        QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
        auto *resume = host.window()->findChild<QPushButton *>("scrubberReturn");
        QTRY_VERIFY(resume && resume->isVisible());
        QCOMPARE(resume->text(), strings::get("search_panel.back_to_results"));
        QVERIFY(click(canvas, resume));
    }
    if (interruption == "closed-query") {
        drained = false;
        host.session()->pageSummary(host.session()->page(),
                                    [&](const kobalt::PageSummary &) { drained = true; });
        QTRY_VERIFY(drained);
        QCoreApplication::processEvents();
        QVERIFY(!panel->isVisible());
        // A later search owns a fresh epoch; the closed request cannot
        // append its matches or reopen the panel after layout settles.
        QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
        QTRY_VERIFY(openSearch->isVisible());
        QVERIFY(click(canvas, openSearch));
        query->setText("zqxjv");
        emit query->returnPressed();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), none, 10000);
    } else {
        const auto expected = interruption == "replaced-query"
                ? none
                : strings::get("search_panel.search_complete");
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), expected, 10000);
    }
    if (interruption == "completed-results") {
        auto *first = panel->findChild<QPushButton *>("searchResult0");
        QVERIFY(first);
        QTRY_VERIFY(first->isEnabled());
        QVERIFY(!first->accessibleName().isEmpty());
    }
    drained = false;
    host.session()->pageSummary(host.session()->page(),
                                [&](const kobalt::PageSummary &) { drained = true; });
    QTRY_VERIFY(drained);
    QCoreApplication::processEvents();
    QCOMPARE(status->text(),
             interruption == "replaced-query" || interruption == "closed-query"
                     ? none
                     : strings::get("search_panel.search_complete"));
    const int expectedCount =
            interruption == "replaced-query" || interruption == "closed-query" ? 0 : referenceCount;
    QCOMPARE(panel->findChild<QLabel *>("searchScopeStatus")->text(),
             strings::get("search_panel.matches_in_scope")
                     .arg(strings::get(expectedCount == 1 ? "search_panel.match"
                                                          : "search_panel.matches")
                                  .arg(strings::count(expectedCount)),
                          strings::get("search_panel.whole_book")));
}
