#include "app/reader/activity/charts/month_grid.h"
#include "suite.h"
#include "ui/style/widget_theme.h"

#include "fixture.h"

using namespace desktop_tests;

// The last row of a six-week month leaves room below the reading time at large text.
void DesktopTests::activityCalendarPadding()
{
    const auto previous = ui::textScale();
    const auto restore = qScopeGuard([previous] { ui::setTextScale(previous); });
    ui::setTextScale(1.25);
    activity_ui::MonthGrid grid(nullptr, false);
    const QDate monday(2026, 11, 30);
    grid.setMonth(QDate(2026, 11, 1), { { monday, 24 * 60000 } }, monday.addDays(1), monday);
    grid.resize(1072, grid.minimumHeight());
    const auto image = grid.grab().toImage();
    const int right = ui::metrics::chrome::inset
            + (grid.width() - 2 * ui::metrics::chrome::inset) / 7
            - ui::metrics::activity::dayGap / 2 - ui::metrics::activity::dayPadding;
    const int bottom =
            grid.height() - ui::metrics::activity::dayGap / 2 - ui::metrics::control::border;
    int gap = 0;
    for (; gap < ui::px(30); ++gap) {
        bool ink = false;
        for (int x = right - ui::px(48); x < right; ++x)
            ink |= qGray(image.pixel(x, bottom - gap - 1)) < 128;
        if (ink)
            break;
    }
    QVERIFY(gap >= ui::px(6));
    QVERIFY(gap < ui::px(30));
}

void DesktopTests::activityCalendarDisplay()
{
    const auto previousScale = ui::textScale();
    const auto restoreScale = qScopeGuard([previousScale] { ui::setLargeText(previousScale); });
    const QDate today(2026, 11, 11);
    const auto summary = activity::summarize({}, today,
                                             { { today.addDays(-14), 10 * 60000 },
                                               { today.addDays(-10), 35 * 60000 },
                                               { today.addDays(-5), 75 * 60000 },
                                               { today.addDays(-2), 150 * 60000 } });
    const auto render = [](QWidget *widget) {
        QImage image(widget->size(), QImage::Format_RGB32);
        image.fill(widget->palette().color(QPalette::Window));
        widget->render(&image);
        return image;
    };
    const auto pixelCounts = [&](QWidget *widget, int inset = 0) {
        const auto image = render(widget);
        QHash<QRgb, int> counts;
        for (int y = inset; y < image.height() - inset; ++y) {
            for (int x = inset; x < image.width() - inset; ++x) {
                const auto shade = image.pixel(x, y);
                if (inset
                    && (image.pixel(x - inset, y - inset) != shade
                        || image.pixel(x + inset, y - inset) != shade
                        || image.pixel(x - inset, y + inset) != shade
                        || image.pixel(x + inset, y + inset) != shade))
                    continue;
                ++counts[shade];
            }
        }
        return counts;
    };
    const auto shadeColor = [](const QColor &paper, const QColor &ink, qreal amount) {
        return QColor::fromRgbF(paper.redF() + (ink.redF() - paper.redF()) * amount,
                                paper.greenF() + (ink.greenF() - paper.greenF()) * amount,
                                paper.blueF() + (ink.blueF() - paper.blueF()) * amount);
    };
    // Sample solid year cell interiors so outlines do not count as reading-day fills.
    const int yearInset = ui::px(3);
    for (const bool color : { false, true }) {
        for (const bool dark : { false, true }) {
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            const auto neutral = ui::readerPalette(host.palette(), dark);
            const auto paper = neutral.color(QPalette::Window);
            const auto ink = neutral.color(QPalette::WindowText);
            const auto blue = shadeColor(ink, QColor(dark ? "#9adbff" : "#006aac"), .60);
            const auto red = shadeColor(ink, QColor(dark ? "#ffaeae" : "#c00000"), .60);
            host.setPalette(neutral);
            host.resize(1264, 1640);
            host.show();
            for (const bool large : { false, true }) {
                ui::setLargeText(large ? 1.25 : 1);
                host.setProperty("kobalt_icon_color", int(ui::IconColor::NickelBlue));
                ActivityView view(&host, color);
                view.setGeometry(0, 0, 1072, 1408);
                view.setRecords({}, summary);
                view.showSection(ActivityView::Section::Calendar);
                view.show();
                auto *month = view.findChild<QWidget *>("activityMonth");
                auto *year = view.findChild<QWidget *>("activityYear");
                auto *legend = view.findChild<QWidget *>("activityLegend");
                auto *streak = view.findChild<QWidget *>("activityCurrentStreakCell");
                auto *detail = view.findChild<QWidget *>("activityCurrentStreakDetail");
                QVERIFY(month && year && legend && streak && detail);
                QVERIFY(year->isVisible());
                QVERIFY(streak->rect().contains(detail->geometry()));
                if (!large)
                    QVERIFY(streak->height() < int(ui::metrics::chapters::cellHeight));
                const auto legendColors = pixelCounts(legend);
                const auto monthColors = pixelCounts(month);
                const auto yearColors = pixelCounts(year, yearInset);
                if (color && !large) {
                    // Only the today outline uses full ink in the colored year grid.
                    const auto image = render(year);
                    QRect outline;
                    for (int y = 0; y < image.height(); ++y)
                        for (int x = 0; x < image.width(); ++x)
                            if (image.pixel(x, y) == ink.rgb())
                                outline |= QRect(x, y, 1, 1);
                    QVERIFY(!outline.isEmpty());
                    QCOMPARE(image.pixel(outline.right(), outline.center().y()), ink.rgb());
                    QCOMPARE(image.pixel(outline.center().x(), outline.bottom()), ink.rgb());
                }
                view.resize(1264, 1640);
                const auto largerYear = pixelCounts(year, yearInset);
                for (const qreal amount : { .12, .32, .80, 1. }) {
                    const auto shade = shadeColor(paper, blue, amount).rgb();
                    if (color) {
                        QVERIFY(legendColors.value(shade) >= 16 * 16);
                        QVERIFY(monthColors.value(shade) >= 16 * 16);
                        QVERIFY(yearColors.value(shade) > 0);
                        QVERIFY(largerYear.value(shade) > yearColors.value(shade));
                    } else {
                        QCOMPARE(yearColors.value(shade), 0);
                    }
                }
                const auto portraitMonth = month->geometry();
                const auto portraitStreak = streak->geometry();
                auto *total = view.findChild<QWidget *>("activityMonthTotalCell");
                QVERIFY(total);
                QVERIFY(streak->geometry().right() < total->x());
                view.resize(1264, 920);
                QVERIFY(!year->isVisible());
                QVERIFY(month->geometry().right() < streak->x());
                QCOMPARE(streak->x(), total->x());
                QVERIFY(streak->geometry().bottom() < total->y());
                view.resize(1264, 1640);
                QVERIFY(year->isVisible());
                QCOMPARE(month->geometry(), portraitMonth);
                QCOMPARE(streak->geometry(), portraitStreak);
                host.setProperty("kobalt_icon_color", int(ui::IconColor::NickelRed));
                const auto before = shadeColor(paper, blue, .32).rgb();
                const auto after = shadeColor(paper, red, .32).rgb();
                for (auto *surface : { month, year, legend }) {
                    const auto colors = pixelCounts(surface, surface == year ? yearInset : 0);
                    QCOMPARE(colors.value(before), 0);
                    QCOMPARE(colors.value(after) > 0, color);
                }
                // On Android the surrounding UI stays tinted with a neutral calendar.
                const auto &tinted = ui::themeColors(dark, QStringLiteral("sepia"));
                host.setProperty("kobalt_palette", QStringLiteral("sepia"));
                host.setPalette(ui::readerPalette(neutral, dark, QStringLiteral("sepia")));
                if (color)
                    host.setProperty("kobalt_icon_color", int(ui::IconColor::Monochrome));
                for (auto *surface : { month, year, legend }) {
                    const auto colors = pixelCounts(surface);
                    const auto interior = pixelCounts(surface, surface == year ? yearInset : 0);
                    QVERIFY(interior.value(paper.rgb()) > 0);
                    QVERIFY(interior.value(
                                    shadeColor(paper, ink, surface == year ? .55 : .32).rgb())
                            > 0);
                    QVERIFY(colors.value(neutral.color(QPalette::Mid).rgb()) > 0);
                    QCOMPARE(colors.value(tinted.disabledInk.rgb()), 0);
                    QCOMPARE(colors.value(after), 0);
                }
                host.setProperty("kobalt_palette", QVariant());
                host.setPalette(neutral);
            }
        }
    }
}

void DesktopTests::activityCopyNavigation()
{
    const QDate today(2026, 11, 17);
    ActivityRecords records;
    for (int i = 0; i < 3; ++i) {
        ActivitySession session;
        session.book = QString::number(i);
        session.identity = "native-" + session.book;
        session.sourceKey = "/books/" + session.book + "/Book.epub";
        if (i == 2) {
            // Nickel uses a literal path after file://, including URL delimiters.
            session.sourceKey = "/books/2/Book%20#1?.epub";
            session.identity = "file://" + session.sourceKey;
        }
        session.title = "Book";
        session.author = "Author";
        session.started = QDateTime(today, QTime(9 + i, 0)).toMSecsSinceEpoch();
        session.milliseconds = 12 * 60000;
        session.observed = session.started + session.milliseconds;
        records.sessions.append(session);
    }
    ActivityView view(nullptr, false);
    view.resize(1072, 1448);
    view.show();
    view.showSection(ActivityView::Section::Books);
    view.setRecords(records, activity::summarize(records, today));
    auto *group = view.findChild<QPushButton *>("activityBook1");
    QVERIFY(group && group->isVisible());
    group->click();
    auto *newest = view.findChild<QPushButton *>("activityCopy1");
    QVERIFY(newest && newest->isVisible());
    QVERIFY(newest->accessibleDescription().startsWith("1 · /books/2/Book%20#1?.epub"));
    newest->click();
    records.hidden.insert("2");
    view.setRecords(records, activity::summarize(records, today));
    view.closeBook("2");
    QVERIFY(newest->isVisible());
    QVERIFY(newest->accessibleDescription().startsWith("1 · /books/1/Book.epub"));
    auto *second = view.findChild<QPushButton *>("activityCopy2");
    QVERIFY(second && second->isVisible());
    QVERIFY(second->accessibleDescription().startsWith("2 · /books/0/Book.epub"));

    view.reset();
    QCOMPARE(group->objectName(), QStringLiteral("activityBook1"));
    QCOMPARE(newest->objectName(), QStringLiteral("activityCopy1"));
    QCOMPARE(second->objectName(), QStringLiteral("activityCopy2"));
    QVERIFY(!newest->isVisible() && newest->accessibleName().isEmpty());
}

// The book row and heading paint a single-line caption from saved authors.
void DesktopTests::activityAuthorCaption_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<double>("textScale");
    QTest::newRow("phone") << 480 << 1.0;
    QTest::newRow("six-inch") << 1072 << 1.0;
    QTest::newRow("six-inch-large") << 1072 << 1.25;
    QTest::newRow("seven-inch-large") << 1264 << 1.25;
}

void DesktopTests::activityAuthorCaption()
{
    QFETCH(int, width);
    QFETCH(double, textScale);
    const auto previousScale = ui::textScale();
    const auto restoreScale = qScopeGuard([previousScale] { ui::setTextScale(previousScale); });
    ui::setTextScale(textScale);
    const QDate today(2026, 11, 17);
    ActivityRecords records;
    ActivitySession session;
    session.book = QStringLiteral("caption-test");
    session.title = QStringLiteral("A Reading History");
    session.started = QDateTime(today, QTime(9, 0)).toMSecsSinceEpoch();
    session.milliseconds = 12 * 60000;
    session.observed = session.started + session.milliseconds;
    records.percent.insert(session.book, 25);
    ActivityView view(nullptr, false);
    view.resize(width, 1448);
    view.show();

    const auto render = [&](const QString &author, QImage *row, QImage *heading) {
        session.author = author;
        records.sessions = { session };
        view.showSection(ActivityView::Section::Books);
        view.setRecords(records, activity::summarize(records, today));
        const auto book = view.findChild<QWidget *>("activityBook1");
        QVERIFY(book && book->isVisible());
        *row = book->grab().toImage();
        view.openBook(session.book);
        const auto detail = view.findChild<QWidget *>("activityBookHeading");
        QVERIFY(detail && detail->isVisible());
        *heading = detail->grab().toImage();
        QCOMPARE(view.data().sessions.first().author, author);
    };
    QImage normalizedRow, normalizedHeading;
    render(QStringLiteral("Ada Rivers, Ellis Frost"), &normalizedRow, &normalizedHeading);
    QVERIFY(!normalizedRow.isNull() && !normalizedHeading.isNull());
    for (const auto &author : { QStringLiteral("Ada Rivers\nEllis Frost"),
                                QStringLiteral("Ada Rivers \r\n \n Ellis Frost") }) {
        QImage row, heading;
        render(author, &row, &heading);
        QCOMPARE(row, normalizedRow);
        QCOMPARE(heading, normalizedHeading);
    }
}

void DesktopTests::activityChartLabels()
{
    const auto previousScale = ui::textScale();
    const auto restoreScale = qScopeGuard([previousScale] { ui::setTextScale(previousScale); });
    ui::setTextScale(1.25);
    const QDate today(2026, 11, 22);
    const QString key = QStringLiteral("activity-chart-labels");
    constexpr qint64 sessionTime = 30 * 60000;
    ActivityRecords records;
    for (const QDate &date : { today.addDays(-60), today }) {
        ActivitySession session;
        session.book = key;
        session.title = QStringLiteral("A Reading History");
        session.started = QDateTime(date, QTime(9, 0)).toMSecsSinceEpoch();
        session.milliseconds = sessionTime;
        session.observed = session.started + sessionTime;
        records.sessions.append(session);
    }

    ActivityOpenBook open;
    open.book = key;
    open.ranges.insert(records.sessions.first().started, { 0, 10 });
    open.ranges.insert(records.sessions.last().started, { 80, 95 });
    open.percent = 95;
    open.remainingMilliseconds = 60000;
    ActivityView view(nullptr, false);
    view.resize(1072, 1448);

    // A short opening adds time to Today before it counts as a session.
    auto history = records;
    history.sessions.removeLast();
    view.setOverview(activity::summarizeOverview(history, today), false);
    view.show();
    const auto *figure = view.findChild<QLabel *>("activityTodayFigure");
    const auto *detail = view.findChild<QLabel *>("activityTodayDetail");
    QVERIFY(figure && detail);
    QCOMPARE(detail->text().simplified(), strings::get("activity.no_reading_today"));
    auto brief = records.sessions.last();
    brief.milliseconds = 65000;
    brief.observed = brief.started + brief.milliseconds;
    history.sessions.append(brief);
    view.setOverview(activity::summarizeOverview(history, today), false);
    QCOMPARE(figure->text(), QStringLiteral("1"));
    QCOMPARE(detail->text(), QString());

    view.setRecords(records, activity::summarize(records, today));
    QCOMPARE(detail->text().simplified(), QStringLiteral("1 session · 1 book"));
    view.setOpenBook(open);
    view.openBook(key);
    auto *chart = view.findChild<QWidget *>("activityBookChart");
    QVERIFY(chart && chart->isVisible());
    QVERIFY(chart->accessibleDescription().contains("23 Nov 2026"));

    const auto caption = ui::captionFont();
    const int lineHeight = ui::interfaceLineHeight(caption);
    QImage plot(chart->size(), QImage::Format_RGB32);
    chart->render(&plot);
    const auto paper = plot.pixelColor(0, plot.height() - 1);
    const auto label = [&](const QString &text) {
        QImage image(ui::interfaceTextWidth(text.toUpper(), caption) + 2, lineHeight,
                     QImage::Format_RGB32);
        image.fill(paper);
        QPainter painter(&image);
        painter.setFont(caption);
        painter.setPen(ui::labelInk(chart));
        ui::drawInterfaceText(painter, image.rect(), text, Qt::AlignLeft | Qt::AlignTop);
        return image;
    };
    const int top = plot.height() - ui::metrics::chrome::blockTop - lineHeight - 1;
    const auto finishLabel = label(QStringLiteral("23 Nov"));
    const auto todayLabel = label(QStringLiteral("Today"));
    const int right = plot.width() - ui::metrics::chrome::inset - ui::px(12);
    const int finishLeft = right - finishLabel.width();
    QCOMPARE(plot.copy(finishLeft, top, finishLabel.width(), lineHeight), finishLabel);
    bool todayVisible = false;
    for (int left = 0; left + todayLabel.width() <= finishLeft && !todayVisible; ++left)
        todayVisible = plot.copy(left, top, todayLabel.width(), lineHeight) == todayLabel;
    QVERIFY2(todayVisible, "Today must fit before the projected finish date.");

    // A page mapping arrives separately from the estimate. The chart must
    // switch back to progress without losing the projected date.
    QCOMPARE(view.bookSessions(key, today).size(), 2);
    QCOMPARE(view.bookSessions(key, today.addDays(-1)).size(), 1);
    auto unmapped = open;
    unmapped.ranges.clear();
    view.setOpenBook(unmapped);
    QVERIFY(!chart->accessibleDescription().contains("23 Nov 2026"));
    view.setOpenBook(open);
    QVERIFY(chart->accessibleDescription().contains("23 Nov 2026"));

    // A sparse history keeps the duration and offers a hint until the progress threshold.
    auto *timeLeft = view.findChild<QLabel *>("activityBookLastFigure");
    QVERIFY(timeLeft);
    const auto hint = strings::get("activity.finish_needs_reading");
    QVERIFY(!chart->accessibleDescription().contains(hint));
    open.percent = 9;
    view.setOpenBook(open);
    view.resize(720, 1100);
    QVERIFY(chart->accessibleDescription().contains(hint));
    auto *page = view.findChild<QWidget *>("activityBookPage");
    auto *timeCell = view.findChild<QWidget *>("activityBookTimeCell");
    QVERIFY(page && timeCell);
    QCOMPARE(page->grab().toImage().pixelColor(page->width() / 2, timeCell->y() - 1),
             ui::dividerColor(page));
    QCOMPARE(timeLeft->text(), QStringLiteral("1"));
    QVERIFY(!chart->accessibleDescription().contains("Projected finish"));
    records.sessions.removeFirst();
    view.setRecords(records, activity::summarize(records, today));
    QCOMPARE(view.bookSessions(key, today).size(), 1);
    QCOMPARE(chart->accessibleDescription().count("22 Nov"), 1);
    view.resize(1100, 720);
    QVERIFY(chart->accessibleDescription().contains(hint));
    open.percent = 10;
    view.setOpenBook(open);
    QVERIFY(!chart->accessibleDescription().contains(hint));
    QVERIFY(chart->accessibleDescription().contains("23 Nov 2026"));

    // A larger forecast can cross into a different calendar year.
    view.resize(1072, 1448);
    open.remainingMilliseconds = 30 * 60 * 60000;
    view.setOpenBook(open);
    const auto *finishDetail = view.findChild<QLabel *>("activityBookLastDetail");
    QVERIFY(finishDetail && finishDetail->text().simplified().contains("21 Jan 2027"));
    QImage laterPlot(chart->size(), QImage::Format_RGB32);
    chart->render(&laterPlot);
    const auto laterLabel = label(QStringLiteral("21 Jan 2027"));
    const int laterRight = laterPlot.width() - ui::metrics::chrome::inset - ui::px(12);
    const int laterTop = laterPlot.height() - ui::metrics::chrome::blockTop - lineHeight - 1;
    QCOMPARE(laterPlot.copy(laterRight - laterLabel.width(), laterTop, laterLabel.width(),
                            lineHeight),
             laterLabel);

    // Keep the session page across a delayed mapping and a same-book reload.
    for (int i = 1; i < 32; ++i) {
        auto extra = records.sessions.first();
        extra.started =
                QDateTime(today.addDays(-1), QTime(0, 0)).toMSecsSinceEpoch() + i * sessionTime;
        extra.observed = extra.started + sessionTime;
        records.sessions.insert(i - 1, extra);
    }
    view.setRecords(records, activity::summarize(records, today));
    view.setOpenBook(unmapped);
    auto *counter = view.findChild<QLabel *>("activitySessionsPage");
    auto *next = view.findChild<QAbstractButton *>("activitySessionsNext");
    QVERIFY(counter && next && next->isEnabled());
    const auto firstPage = counter->text();
    next->click();
    const auto secondPage = counter->text();
    QVERIFY(secondPage != firstPage);
    view.setOpenBook(open);
    QCOMPARE(counter->text(), secondPage);
    view.setRecords(records, activity::summarize(records, today));
    QCOMPARE(counter->text(), secondPage);
    view.openBook(key);
    QCOMPARE(counter->text(), firstPage);
}

// Deleting a book's activity removes it from Books and its time from the
// totals once confirmed.
void DesktopTests::activityDelete()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    openPrologueBody(fixture);
    const auto position = fixture.state().value("position").toString();
    seedActivity(fixture, position, position);
    if (QTest::currentTestFailed())
        return;
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationStats"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("graphActivity") || fixture.visible("graphActivityCell"));
    QVERIFY(fixture.press(fixture.visible("graphActivity") ? "graphActivity"
                                                           : "graphActivityCell"));
    QTRY_VERIFY(fixture.visible("activityWelcome"));
    QVERIFY(fixture.press("activityWelcomeClose"));
    QTRY_VERIFY(fixture.visible("activityOverview"));
    const auto hours = labelText(fixture, "activityReadingFigure");
    QVERIFY(fixture.press("activityBooksTab"));
    QTRY_VERIFY(fixture.visible("activityBooks"));
    QCOMPARE(fixture.widget("activityBook1")->accessibleName(), QString("War and Peace"));
    QVERIFY(fixture.press("activityBook1"));
    QTRY_VERIFY(fixture.visible("activityBookPage"));
    const auto changeSql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(changeSql("CREATE TRIGGER refuse_history BEFORE DELETE ON reading_sessions "
                      "BEGIN SELECT RAISE(ABORT,'test'); END"));
    QVERIFY(fixture.press("activityDeleteBook"));
    QTRY_VERIFY(fixture.visible("activityDelete"));
    QVERIFY(fixture.press("activityConfirmDelete"));
    QTRY_VERIFY(fixture.visible("activityWriteError"));
    QVERIFY(fixture.press("activityWriteErrorConfirm"));
    QTRY_VERIFY(fixture.visible("activityBookPage"));
    // A failed removal must report the error even after closing or reopening Activity.
    const auto reopen = [&] {
        QTRY_VERIFY(fixture.visible("graphActivity") || fixture.visible("graphActivityCell"));
        QVERIFY(fixture.press(fixture.visible("graphActivity") ? "graphActivity"
                                                               : "graphActivityCell"));
    };
    for (bool reopenBeforeResult : { false, true }) {
        {
            struct Gate
            {
                QSemaphore release;
                std::atomic_bool entered{ false };
            };

            auto gate = std::make_shared<Gate>();
            storage::RecordWriter blocker;
            auto unblock = qScopeGuard([gate] { gate->release.release(); });
            blocker.post(
                    [gate] {
                        gate->entered.store(true);
                        return gate->release.tryAcquire(1, 3000);
                    },
                    {});
            QTRY_VERIFY(gate->entered.load());
            QVERIFY(fixture.press("activityDeleteBook"));
            QTRY_VERIFY(fixture.visible("activityDelete"));
            QVERIFY(fixture.press("activityConfirmDelete"));
            QVERIFY(fixture.press("activityClose"));
            QTRY_VERIFY(!fixture.visible("activity"));
            QVERIFY(!fixture.visible("activityWriteError"));
            if (reopenBeforeResult) {
                reopen();
                QTRY_VERIFY(fixture.visible("activityMessage"));
            }
        }
        QTRY_VERIFY(fixture.visible("activityWriteError"));
        QVERIFY(fixture.press("activityWriteErrorConfirm"));
        QTRY_VERIFY(!fixture.visible("activityWriteError"));
        if (!reopenBeforeResult)
            reopen();
        QTRY_VERIFY(fixture.visible("activityOverview"));
        QVERIFY(fixture.press("activityBooksTab"));
        QTRY_VERIFY(fixture.visible("activityBooks"));
        QCOMPARE(fixture.widget("activityBook1")->accessibleName(), QString("War and Peace"));
        QVERIFY(fixture.press("activityBook1"));
        QTRY_VERIFY(fixture.visible("activityBookPage"));
    }
    QVERIFY(changeSql("DROP TRIGGER refuse_history"));
    QVERIFY(fixture.press("activityDeleteBook"));
    QTRY_VERIFY(fixture.visible("activityDelete"));
    QVERIFY(fixture.press("activityConfirmDelete"));
    QTRY_VERIFY(fixture.visible("activityBooks"));
    QTRY_VERIFY(fixture.widget("activityBook1")->accessibleName() != "War and Peace");
    // The book is gone from every month, not only the first page.
    for (;;) {
        for (auto *row : QApplication::allWidgets())
            QVERIFY(!row->objectName().startsWith("activityBook") || !row->isVisible()
                    || row->accessibleName() != "War and Peace");
        auto *next = fixture.widget("activityBooksNext");
        if (!next->isVisible() || !next->isEnabled())
            break;
        QVERIFY(fixture.press("activityBooksNext"));
    }
    QVERIFY(fixture.press("activityOverviewTab"));
    QTRY_VERIFY(fixture.visible("activityOverview"));
    QTRY_VERIFY(labelText(fixture, "activityReadingFigure") != hours);

    // Two copies share a path and title. Only the older copy's sessions may be deleted.
    const auto selectTitle = [&] {
        if (!fixture.press("activityBooksTab"))
            return false;
        if (!QTest::qWaitFor([&] { return fixture.visible("activityBooks"); }))
            return false;
        for (int page = 0; page < 6 && fixture.visible("activityBooksPrevious")
             && fixture.widget("activityBooksPrevious")->isEnabled();
             ++page)
            if (!fixture.press("activityBooksPrevious"))
                return false;
        for (int page = 0; page < 6; ++page) {
            for (auto *row : fixture.widget("activityBooks")->findChildren<QPushButton *>())
                if (row->isVisible() && row->accessibleName() == "Trevelyan's Type Tester")
                    return fixture.click(row);
            if (!fixture.press("activityBooksNext"))
                return false;
        }
        return false;
    };
    const auto read = [&](ActivityRecords &records) {
        bool ready = false;
        ActivityRecordStore store(fixture.paths.directory);
        store.load({}, activityToday, {}, [&](bool ok, ActivityRecords snapshot) {
            records = std::move(snapshot);
            ready = ok;
        });
        return QTest::qWaitFor([&] { return ready; });
    };
    ActivityRecords before, after;
    QVERIFY(read(before));
    const auto older = std::find_if(
            before.sessions.cbegin(), before.sessions.cend(),
            [](const ActivitySession &session) { return session.book == "previous-type-tester"; });
    QVERIFY(older != before.sessions.cend() && older->milliseconds > 0);
    const auto day = QDateTime::fromMSecsSinceEpoch(older->started).date();
    QVERIFY(selectTitle());
    QTRY_VERIFY(fixture.visible("activityCopy2"));
    QVERIFY(fixture.press("activityCopy2"));
    QTRY_VERIFY(fixture.visible("activityDeleteBook"));
    QVERIFY(fixture.press("activityDeleteBook"));
    QTRY_VERIFY(fixture.visible("activityConfirmDelete"));
    QVERIFY(fixture.press("activityConfirmDelete"));
    QTRY_VERIFY(!fixture.visible("activityBookPage"));
    QVERIFY(fixture.press("activityClose"));
    QTRY_VERIFY(!fixture.visible("activity"));
    reopen();
    QTRY_VERIFY(fixture.visible("activityOverview"));
    QVERIFY(selectTitle());
    QTRY_VERIFY(fixture.visible("activityBookPage"));
    QVERIFY(!fixture.visible("activityCopies") && !fixture.visible("activityDeleteBook"));
    QVERIFY(read(after));
    QCOMPARE(after.days.value(day), before.days.value(day) - older->milliseconds);
    QVERIFY(std::none_of(
            after.sessions.cbegin(), after.sessions.cend(),
            [&](const ActivitySession &session) { return session.book == older->book; }));
    QVERIFY(std::any_of(after.sessions.cbegin(), after.sessions.cend(),
                        [&](const ActivitySession &session) {
                            return session.identity == older->identity && session.milliseconds > 0;
                        }));
}

void DesktopTests::graphMode_data()
{
    screenshotVariants();
}

// The graph mode survives closing Settings and reopening a book.
void DesktopTests::graphMode()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    for (int count : { 3, 43 }) {
        Fixture fixture(dark);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        auto files = test::songbook(count);
        if (count == 3)
            files["songs.xhtml"].replace(
                    "</p>",
                    QByteArray("<br/>The morning brings us home again.").repeated(40) + "</p>");
        QVERIFY(writeBook(fixture.directory.path(), "graph.epub", files));
        const auto path = fixture.directory.path() + "/graph.epub";
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(path);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.turnPage(1));
        QVERIFY(fixture.turnPage(-1));
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        auto *graph = dynamic_cast<ChapterGraph *>(fixture.widget("chapterGraph"));
        auto *mode = qobject_cast<QPushButton *>(fixture.widget("graphMode"));
        QVERIFY(graph && mode && mode->isVisible());
        QVERIFY(!mode->isCheckable() && !mode->isChecked());
        QCOMPARE(qobject_cast<QLabel *>(fixture.widget("graphSessionDetail"))->text(),
                 strings::get("stats.page_turns").arg(2));
        QVERIFY(!(mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
        QCOMPARE(graph->graphPages(), (count + 19) / 20);
        const auto position = fixture.state().value("position");
        if (count > 20) {
            QVERIFY(fixture.press("graphNext"));
            QCOMPARE(graph->graphPage(), 1);
        }

        struct Gate
        {
            QSemaphore release;
            std::atomic_bool entered{ false };
        };

        auto gate = std::make_shared<Gate>();
        storage::RecordWriter blocker;
        auto unblock = qScopeGuard([gate] { gate->release.release(); });
        blocker.post(
                [gate] {
                    gate->entered.store(true);
                    return gate->release.tryAcquire(1, 3000);
                },
                {});
        QTRY_VERIFY(gate->entered.load());
        QElapsedTimer elapsed;
        elapsed.start();
        auto *reader = fixture.window.readerWindow();
        const auto point = mode->mapTo(reader, mode->rect().center());
        QCOMPARE(reader->childAt(point), mode);
        QVERIFY(fixture.press("graphMode"));
        QVERIFY2(elapsed.elapsed() < 1000, "Graph mode blocked input on a preference write");
        QVERIFY((mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
        // The chart changes at once and stays usable while it saves.
        QVERIFY(mode->isEnabled());
        QCOMPARE(graph->graphPage(), 0);
        QCOMPARE(graph->graphPages(), 1);
        bool delivered = false;
        QTimer::singleShot(0, [&] { delivered = true; });
        QTRY_VERIFY(delivered);
        gate->release.release();
        QTRY_VERIFY(mode->isEnabled());
        QTRY_VERIFY(
                storage::readJson(fixture.paths.preferences()).value("dense_stats_chart").toBool());
        QCOMPARE(fixture.state().value("position"), position);
        QVERIFY(!mode->isChecked());
        QCOMPARE(qobject_cast<QLabel *>(fixture.widget("graphSessionDetail"))->text(),
                 strings::get("stats.page_turns").arg(2));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsDisplay"));
        QVERIFY(!fixture.widget("denseGraph"));
        QVERIFY(!fixture.widget("displayGraphsSection"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(mode->isVisible());
        QCOMPARE(mode->accessibleName(), strings::get("chapter_graph.show_wider_bars"));
        QVERIFY(fixture.press("graphMode"));
        QTRY_VERIFY(mode->isEnabled());
        QVERIFY(!(mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
        QCOMPARE(graph->graphPages(), (count + 19) / 20);
        {
            BlockedFile blocked(fixture.paths.preferences());
            QVERIFY(blocked.active());
            QVERIFY(fixture.press("graphMode"));
            QTRY_VERIFY(fixture.visible("settingsWriteError"));
            // A failed save keeps the change for this session.
            QVERIFY((mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
            QVERIFY(mode->isEnabled());
            QVERIFY(blocked.restore());
        }
        QVERIFY(fixture.press("settingsWriteErrorConfirm"));
        // Two more changes save again and end on the same chart.
        QVERIFY(fixture.press("graphMode"));
        QVERIFY(!(mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
        QVERIFY(fixture.press("graphMode"));
        QVERIFY((mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
        QTRY_VERIFY(
                storage::readJson(fixture.paths.preferences()).value("dense_stats_chart").toBool());
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(!fixture.window.readerWindow());
        fixture.window.openBook(path);
        QTRY_COMPARE(opened.count(), 2);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        mode = qobject_cast<QPushButton *>(fixture.widget("graphMode"));
        QVERIFY(mode && (mode->accessibleName() == strings::get("chapter_graph.show_wider_bars")));
        QVERIFY(!mode->isChecked());
        QCOMPARE(qobject_cast<QLabel *>(fixture.widget("graphSessionDetail"))->text(),
                 strings::get("stats.page_turns").arg(0));
        QCOMPARE(fixture.state().value("position"), position);
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(!fixture.window.readerWindow());
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 3);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationStats"));
        mode = qobject_cast<QPushButton *>(fixture.widget("graphMode"));
        QVERIFY(mode && !mode->isChecked());
        QCOMPARE(mode->accessibleName(), strings::get("chapter_graph.show_wider_bars"));
    }
}
