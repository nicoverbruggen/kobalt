#include "ui/controls/rows/list_row.h"
#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// Checks that the annotation list looks up pages on demand through closing, tab switches, wake, reflow and deletion.
void ReaderLifecycleTests::annotationListResolvesPagesOnDemand()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QVector<SearchHit> hits;
    bool done = false;
    host.session()->search("reader", [&](SearchBatch batch) {
        hits += batch.hits;
        done = batch.done;
    });
    QTRY_VERIFY(done);
    QVERIFY(hits.size() > 2);
    const QString identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    HighlightStore store(paths.annotations(), identity, host.session()->sourceHash(), "test",
                         paths.database());
    QVERIFY(store.load());
    QVector<Highlight> entries;
    for (int i = 0; i < 2000; ++i) {
        const bool first = i == 1999;
        const auto &hit = first ? hits.first() : hits.last();
        entries.append({ QString("lazy-%1").arg(i), hit.start, hit.end, hit.text,
                         first ? QString("First passage") : QString("Later passage"),
                         QDateTime::currentDateTimeUtc() });
    }
    store.setHighlights(entries);
    QVERIFY(store.save());
    host.shutdown();
    QTRY_VERIFY(host.idle());
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    // A session update can reach the hidden window before the host asks it
    // to prepare the first page. It must not start a whole-book lookup.
    QVERIFY(host.session()->updated);
    host.session()->updated();
    done = false;
    bool prepared = false;
    host.window()->preparePresentation([&](bool ready) {
        prepared = ready;
        done = true;
    });
    QTRY_VERIFY(done && prepared);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *list = host.window()->findChild<QWidget *>("bookmarkList");
    auto *empty = host.window()->findChild<QLabel *>("bookmarkListEmpty");
    QVERIFY(page && list && empty);
    auto drain = [&] {
        bool drained = false;
        ReaderSession::drain([&] { drained = true; });
        return QTest::qWaitFor([&] { return drained; }, 10000);
    };

    struct ResumeEngine
    {
        ~ResumeEngine() { engineActivity().pause(false); }
    } resume;

    for (int pass = 0; pass < 2; ++pass) {
        // Drain ordinary opening/reflow and repeated refreshes first. If
        // either eagerly resolved endpoints, opening the list below would
        // display rows immediately instead of its pending state.
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents();
            QVERIFY(drain());
        }
        QCOMPARE(host.session()->markup().imageKey, host.session()->image().cacheKey());
        QCOMPARE(host.session()->markup().request.saved.size(), 2000);
        QVERIFY(!host.session()->markup().saved.isEmpty());
        engineActivity().pause(true);
        host.window()->findChild<QPushButton *>("readingMenuBookmarks")->click();
        QVERIFY(list->isVisible() && empty->isVisible());
        QCOMPARE(empty->text(), strings::get("annotations.loading"));
        QVERIFY(!host.window()->findChild<QWidget *>("bookmarkListEmptyHint")->isVisible());
        // Cancel before the queued job can run, then drain it without an
        // annotation list demanding another lookup. Reopening must still
        // wait, rather than accepting the abandoned result.
        if (pass == 0)
            host.window()->findChild<QPushButton *>("bookmarkListClose")->click();
        else
            host.window()->findChild<QPushButton *>("bookmarksTab")->click();
        if (pass == 0)
            QVERIFY(host.session()->turn(1));
        engineActivity().pause(false);
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(drain());
        if (pass == 0) {
            QVERIFY(host.session()->turn(-1));
            QTRY_VERIFY(!host.session()->busy());
            QVERIFY(drain());
        }
        engineActivity().pause(true);
        host.window()
                ->findChild<QPushButton *>(pass == 0 ? "readingMenuBookmarks" : "annotationsTab")
                ->click();
        QVERIFY(list->isVisible() && empty->isVisible());
        QCOMPARE(empty->text(), strings::get("annotations.loading"));
        if (pass == 0) {
            host.window()->sleepReader();
            host.window()->sleepViewReady();
            QVERIFY(!host.window()->isVisible());
            engineActivity().pause(false);
            QVERIFY(drain());
            engineActivity().pause(true);
            host.window()->prepareWake();
            host.window()->wakeReader();
            QVERIFY(list->isVisible() && empty->isVisible());
        }
        // Tabs remain usable while the worker has not answered.
        if (pass == 1) {
            host.window()->findChild<QPushButton *>("bookmarksTab")->click();
            QCOMPARE(empty->text(), strings::get("bookmarks.empty"));
            host.window()->findChild<QPushButton *>("annotationsTab")->click();
            QCOMPARE(empty->text(), strings::get("annotations.loading"));
        }
        engineActivity().pause(false);
        QTRY_VERIFY(!empty->isVisible());
        auto *first =
                dynamic_cast<ui::ListRow *>(host.window()->findChild<QPushButton *>("annotation0"));
        QVERIFY(first && first->isVisible() && first->isEnabled());
        QCOMPARE(first->titleLabel()->text(), QString("First passage"));
        if (pass == 0) {
            host.window()->findChild<QPushButton *>("bookmarkListClose")->click();
            QVERIFY(!list->isVisible());
            auto appearance = host.session()->state();
            appearance["font_pixels"] = appearance.value("font_pixels").toInt() + 4;
            host.session()->editAppearance(kobalt::appearance::Patch(appearance));
            QTRY_VERIFY(!host.session()->busy());
        }
    }
    host.window()->findChild<QPushButton *>("annotationRemove0")->click();
    auto *confirm = host.window()->findChild<QPushButton *>("confirmRemoveAnnotation");
    QTRY_VERIFY(confirm && confirm->isVisible());
    confirm->click();
    QVERIFY(drain());
    host.window()->findChild<QPushButton *>("bookmarkListClose")->click();
    QVERIFY(drain());
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->turn(-1));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(drain());
    QCOMPARE(host.session()->markup().request.saved.size(), 1999);
    QCOMPARE(host.session()->markup().imageKey, host.session()->image().cacheKey());
    QVERIFY(host.session()->markup().saved.isEmpty());
    QVERIFY(store.load());
    QCOMPARE(store.highlights().size(), 1999);
}

void ReaderLifecycleTests::annotationFramesKeepFirstPaintComplete_data()
{
    QTest::addColumn<QString>("markup");
    for (const auto *name :
         { "none", "saved", "draft", "elsewhere", "elsewhere-256", "grayscale" }) {
        QTest::newRow(name) << QString(name);
    }
}

void ReaderLifecycleTests::annotationFramesKeepFirstPaintComplete()
{
    QFETCH(QString, markup);
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    QVERIFY(storage::writeJson(paths.preferences(), { { "highlight_help_seen", true } }));
    int colorQueries = 0;
    bool inColor = true;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    if (markup == "grayscale") {
        host.configureServices = [](ReaderHostServices &services) {
            services.display.colorDisplay = [] { return false; };
        };
    } else if (markup == "elsewhere-256") {
        host.configureServices = [&](ReaderHostServices &services) {
            services.display.colorDisplay = [&] {
                ++colorQueries;
                return inColor;
            };
        };
    }
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    // Seed the annotations from the complete layout before reopening the book.
    {
        const auto restoreQuiet = skipPaginationQuietPeriod();
        host.session()->requestPagination();
        QTRY_VERIFY_WITH_TIMEOUT(!host.session()->paginationPending(), 30000);
    }
    QVector<SearchHit> hits;
    bool done = false;
    host.session()->search("reader", [&](SearchBatch batch) {
        hits += batch.hits;
        done = batch.done;
    });
    QTRY_VERIFY(done);
    QVERIFY(hits.size() > 2);
    TextRange passage;
    done = false;
    host.session()->textRange(hits.first().start, hits.last().end, [&](TextRange value) {
        passage = value;
        done = true;
    });
    QTRY_VERIFY(done);
    QVERIFY(!passage.text.isEmpty());
    const QString identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    HighlightStore store(paths.annotations(), identity, host.session()->sourceHash(), "test",
                         paths.database());
    if (markup != "none") {
        Highlight entry{ "frame-one", passage.start,
                         passage.end, passage.text,
                         {},          QDateTime::currentDateTimeUtc() };
        entry.color = "blue";
        if (markup.startsWith("elsewhere")) {
            entry.start = hits.last().start;
            entry.end = hits.last().end;
            entry.text = "reader";
        }
        QVector<Highlight> entries{ entry };
        if (markup == "elsewhere-256") {
            for (int i = 1; i < 256; ++i) {
                entry.id = QString("frame-offpage-%1").arg(i);
                entries.append(entry);
            }
        }
        if (markup == "saved") {
            entry.id = "frame-two";
            entry.color = "pink";
            entries.append(entry);
        }
        store.setHighlights(entries);
        QVERIFY(store.save());
    }
    host.shutdown();
    QTRY_VERIFY(host.idle());
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    engineActivity().pause(true);

    struct ResumePreparation
    {
        ~ResumePreparation() { engineActivity().pause(false); }
    } resumePreparation;

    bool prepared = false, preparationSucceeded = false;
    host.window()->preparePresentation([&](bool ready) {
        preparationSucceeded = ready;
        prepared = true;
    });
    if (markup == "none") {
        QVERIFY(prepared && preparationSucceeded);
    } else {
        QVERIFY(!prepared);
        QCoreApplication::processEvents();
        QVERIFY(!prepared && !host.window()->isVisible());
    }
    engineActivity().pause(false);
    QTRY_VERIFY(prepared && preparationSucceeded);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    auto barrier = [&] {
        for (int i = 0; i < 3; ++i) {
            bool finished = false;
            host.session()->rangeRects(hits.first().start, hits.first().end,
                                       [&](QVector<QRect>) { finished = true; });
            QElapsedTimer timeout;
            timeout.start();
            while (!finished && timeout.elapsed() < 10000) {
                QTest::qWait(1);
            }
            if (!finished) {
                return false;
            }
            QCoreApplication::processEvents();
        }
        return true;
    };
    QVERIFY(barrier());
    if (markup == "elsewhere-256") {
        for (bool color : { true, false }) {
            inColor = color;
            colorQueries = 0;
            prepared = false;
            host.window()->preparePresentation([&](bool ready) {
                preparationSucceeded = ready;
                prepared = true;
            });
            QTRY_VERIFY(prepared && preparationSucceeded);
            const auto &saved = host.session()->markup().request.saved;
            QCOMPARE(saved.size(), 256);
            QCOMPARE(saved.first().color, color ? QString("blue") : QString("gray"));
            QVERIFY2(colorQueries < saved.size(),
                     "Refreshing the same book checked display capability for every highlight");
        }
    }
    if (markup == "grayscale") {
        QVector<QRect> rects;
        done = false;
        host.session()->rangeRects(hits.first().start, hits.first().end, [&](QVector<QRect> value) {
            rects = value;
            done = true;
        });
        QTRY_VERIFY(done && !rects.isEmpty());
        page->annotationRequested();
        const QPoint point = rects.first().center() + QPoint(0, page->topHeight());
        for (const auto &style : { "underline", "dotted" }) {
            page->held(point - QPoint(0, page->topHeight()));
            const QString name = "annotationStyle_" + QString(style);
            QTRY_VERIFY(host.window()->findChild<QAbstractButton *>(name)
                        && host.window()->findChild<QAbstractButton *>(name)->isVisible());
            QVERIFY(!host.window()->findChild<QWidget *>("annotationPalette"));
            QVERIFY(!host.window()->findChild<QWidget *>("annotationSave"));
            host.window()->findChild<QAbstractButton *>(name)->click();
            QVERIFY(panelVisible(host.window(), "annotationPopover"));
            host.window()->findChild<QPushButton *>("annotationApply")->click();
            QTRY_VERIFY(!panelVisible(host.window(), "annotationPopover"));
            // The save follows on the highlight session's writer thread.
            QTRY_VERIFY(store.load() && store.highlights().first().style == QString(style));
            QCOMPARE(store.highlights().first().color, QString("blue"));
            QVERIFY(barrier());
        }
        page->tapped(page->rect().center());
        auto *exit = host.window()->findChild<QPushButton *>("readingMenuAnnotate");
        QTRY_VERIFY(exit && exit->isVisible());
        QVERIFY(click(canvas, exit));
        page->tapped(page->rect().center());
        QVERIFY(barrier());
    }
    if (markup == "draft") {
        QVector<QRect> rects;
        done = false;
        host.session()->rangeRects(hits.first().start, hits.first().end, [&](QVector<QRect> value) {
            rects = value;
            done = true;
        });
        QTRY_VERIFY(done && !rects.isEmpty());
        page->annotationRequested();
        page->held(rects.first().center());
        auto edit = [&] { return host.window()->findChild<QPushButton *>("annotationEdit"); };
        QTRY_VERIFY(edit() && edit()->isVisible());
        edit()->click();
        QVERIFY(barrier());
    }

    class FramePaints final : public QObject
    {
    public:
        ReaderFixture &host;
        ReadingPage &page;
        int destination = -1;
        QVector<QImage> images;
        QVector<qint64> milliseconds;
        QElapsedTimer elapsed;

        FramePaints(ReaderFixture &host, ReadingPage &page) : host(host), page(page) { }

        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::Paint && !host.session()->busy()
                && host.session()->page() == destination) {
                images.append(page.snapshot());
                milliseconds.append(elapsed.elapsed());
            }
            return false;
        }
    } paints(host, *page);

    page->installEventFilter(&paints);
    bool complete = true;
    for (int i = 0; i < 8; ++i) {
        paints.images.clear();
        paints.milliseconds.clear();
        paints.destination = i % 2 ? 0 : 1;
        paints.elapsed.start();
        QVERIFY(host.session()->turn(i % 2 ? -1 : 1));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(barrier());
        QTRY_VERIFY(!paints.images.isEmpty());
        const QImage finished = page->snapshot();
        const auto &frameMarkup = host.session()->markup();
        QCOMPARE(frameMarkup.imageKey, host.session()->image().cacheKey());
        QCOMPARE(frameMarkup.generation, host.session()->markupGeneration());
        if (markup == "none" || markup.startsWith("elsewhere")) {
            QCOMPARE(frameMarkup.resolvedRanges, 0);
        } else {
            QCOMPARE(frameMarkup.resolvedRanges, markup == "saved" ? 2 : 1);
        }
        int firstComplete = -1;
        for (int j = 0; j < paints.images.size(); ++j) {
            if (paints.images[j] == finished) {
                firstComplete = j;
                break;
            }
        }
        complete = complete && firstComplete == 0;
        QCOMPARE(paints.images.size(), 1);
        if (qEnvironmentVariableIsSet("KOBALT_ANNOTATION_METRICS")) {
            qInfo("annotation-frame scenario=%s turn=%d paints=%d first_ms=%lld complete_ms=%lld first_complete=%d",
                  qPrintable(markup), i, int(paints.images.size()), paints.milliseconds.first(),
                  firstComplete < 0 ? -1LL : paints.milliseconds[firstComplete],
                  firstComplete == 0);
        }
    }
    QVERIFY2(complete,
             "The first painted page must already contain its complete saved/draft markup");
    if (markup == "saved" || markup == "draft") {
        paints.images.clear();
        paints.milliseconds.clear();
        paints.destination = host.session()->page();
        paints.elapsed.start();
        auto appearance = host.session()->state();
        appearance["font_pixels"] = appearance.value("font_pixels").toInt() + 4;
        host.session()->editAppearance(kobalt::appearance::Patch(appearance));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(barrier());
        QTRY_VERIFY(!paints.images.isEmpty());
        QCOMPARE(paints.images.first(), page->snapshot());
        QCOMPARE(paints.images.size(), 1);
        const int count = paints.images.size();
        QVERIFY(barrier());
        QCoreApplication::processEvents();
        QCOMPARE(paints.images.size(), count);
        QCOMPARE(host.session()->markup().imageKey, host.session()->image().cacheKey());
    }
    if (markup == "draft") {
        QVERIFY(annotationDatabaseEnabled());
        QVERIFY(store.load());
        QJsonArray persisted;
        for (const auto &highlight : store.highlights())
            persisted.append(highlightJson(highlight));
        QCOMPARE(persisted.size(), 1);
        paints.images.clear();
        paints.milliseconds.clear();
        paints.destination = 1;
        paints.elapsed.start();
        engineActivity().pause(true);
        host.window()->pageButton(1);
        QVERIFY(host.session()->busy());
        page->tapped(QPoint(page->width() / 2, page->topHeight() / 2));
        auto *exit = host.window()->findChild<QPushButton *>("readingMenuAnnotate");
        QVERIFY(exit && exit->isVisible());
        QVERIFY(click(canvas, exit));
        page->tapped(page->rect().center());
        engineActivity().pause(false);
        QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 1);
        QVERIFY(barrier());
        QTRY_VERIFY(!paints.images.isEmpty());
        QCOMPARE(paints.images.first(), page->snapshot());
        QVERIFY(host.session()->markup().request.draftStart.isEmpty());
        QCOMPARE(host.session()->markup().request.saved.size(), 1);
        HighlightStore reopened(paths.annotations(), identity, host.session()->sourceHash(), "test",
                                paths.database());
        QVERIFY(reopened.load());
        QJsonArray actual;
        for (const auto &highlight : reopened.highlights())
            actual.append(highlightJson(highlight));
        QCOMPARE(actual, persisted);
        QVERIFY(!panelVisible(host.window(), "annotationPopover"));
    }
}
