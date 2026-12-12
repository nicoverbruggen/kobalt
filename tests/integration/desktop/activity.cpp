#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Activity opens from the Stats row with the history: its sections, an
// earlier month, another book's page and the open book's mapped sessions.
void DesktopTests::activity()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["ui_theme"] = QStringLiteral("custom");
    saved["ui_icon_color"] = QStringLiteral("nickel_red");
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    openPrologueBody(fixture);
    // Read the card's accessible children the way a screen reader finds the painted rows.
    const auto rowDescriptions = [&](const char *page) {
        QHash<QString, QString> result;
        auto *root = QAccessible::queryAccessibleInterface(fixture.widget(page));
        for (int i = 0; root && i < root->childCount(); ++i) {
            auto *row = root->child(i);
            if (row && !row->state().invisible)
                result.insert(row->text(QAccessible::Name), row->text(QAccessible::Description));
        }
        return result;
    };
    QHash<QString, QString> records, sessions, charts;
    const auto readChart = [&](const char *widget, const QString &expectedName) {
        auto *chart = QAccessible::queryAccessibleInterface(fixture.widget(widget));
        if (chart && !chart->state().invisible && chart->text(QAccessible::Name) == expectedName)
            charts.insert(expectedName, chart->text(QAccessible::Description));
    };
    const auto checkShading = [&](bool red, bool enabled,
                                  std::initializer_list<const char *> surfaces) {
        for (const auto *name : surfaces) {
            auto *widget = fixture.widget(name);
            QVERIFY2(widget && widget->isVisible(), name);
            const auto image = widget->grab().toImage().convertToFormat(QImage::Format_RGB32);
            int reds = 0, blues = 0;
            for (int y = 0; y < image.height(); ++y) {
                const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    reds += qRed(line[x]) - qBlue(line[x]) > 35;
                    blues += qBlue(line[x]) - qRed(line[x]) > 35;
                }
            }
            QVERIFY2((reds > 30) == (enabled && red), name);
            QVERIFY2((blues > 30) == (enabled && !red), name);
        }
    };
    const auto checkCalendarShading = [&](bool red) {
        checkShading(red, KOBALT_ACTIVITY_CALENDAR_COLORS,
                     { "activityMonth", "activityYear", "activityLegend" });
    };
    QPointer<QWidget> calendarView;
    activityTour(
            fixture,
            [&](const QString &scene) {
                if (scene == "stats-activity")
                    checkShading(true, true, { "chapterBars" });
                if (scene == "stats-activity-overview") {
                    checkShading(true, true, { "activityWeek" });
                    readChart("activityWeek", strings::get("activity.this_week"));
                }
                if (scene == "stats-activity-calendar") {
                    calendarView = fixture.widget("activity");
                    checkCalendarShading(true);
                    readChart("activityMonth", "November 2026");
                    readChart("activityYear", "2026");
                }
                if (scene == "stats-activity-records") {
                    checkShading(true, true, { "activityHours", "activityMilestones" });
                    readChart("activityHours", strings::get("activity.when_you_read"));
                    readChart("activityMilestones", strings::get("activity.milestones"));
                }
                if (scene == "stats-activity-book") {
                    checkShading(true, true, { "activityBookChart" });
                    readChart("activityBookChart", strings::get("activity.time_per_day"));
                }
                if (scene == "stats-activity-open-book") {
                    checkShading(true, true, { "activityBookChart" });
                    readChart("activityBookChart", strings::get("activity.progress"));
                }
                if (scene == "stats-activity-records")
                    records = rowDescriptions("activityRecords");
                if (scene == "stats-activity-open-book")
                    sessions = rowDescriptions("activityBookPage");
                return true;
            },
            [](const QString &, const char *) {});
    if (QTest::currentTestFailed())
        return;
    const auto chartMinutes = [](const QString &label, int minutes) {
        return strings::get("activity.chart_value")
                .arg(label, strings::get("stats.duration_minutes").arg(minutes));
    };
    QVERIFY(charts.value(strings::get("activity.this_week")).contains(chartMinutes("Sat", 42)));
    QVERIFY(!charts.value(strings::get("activity.this_week")).contains(chartMinutes("Sun", 0)));
    QVERIFY(charts.value("November 2026").contains(chartMinutes("14 Nov", 42)));
    QVERIFY(charts.value("November 2026").contains(chartMinutes("2 Nov", 0)));
    QVERIFY(!charts.value("November 2026").contains("15 Nov"));
    QVERIFY(charts.value("2026").contains(
            strings::get("activity.chart_value")
                    .arg("November", strings::get("activity.days_read_count").arg(13))));
    QVERIFY(!charts.value("2026").contains("August"));
    QVERIFY(charts.value(strings::get("activity.when_you_read")).contains("21:00"));
    QVERIFY(charts.value(strings::get("activity.milestones"))
                    .contains(strings::get("activity.chart_value")
                                      .arg(strings::get("activity.milestone_books"),
                                           strings::get("activity.progress_of").arg(2).arg(5))));
    QVERIFY(charts.value(strings::get("activity.time_per_day"))
                    .contains(chartMinutes("14 Nov", 28)));
    QVERIFY(charts.value(strings::get("activity.progress")).contains("14 Nov")
            && charts.value(strings::get("activity.progress")).contains('%'));
    QVERIFY(records.value(strings::get("activity.most_in_day"))
                    .contains(strings::get("stats.duration_hours").arg(3).arg(5)));
    QVERIFY(records.value(strings::get("activity.longest_streak"))
                    .contains(QString::number(31) + " " + strings::get("activity.days")));
    const auto session = sessions.value(strings::get("activity.today_at").arg("07:48"));
    QVERIFY(session.contains(strings::get("stats.duration_minutes").arg(14)));
    QVERIFY(session.contains('%'));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("graphActivity") || fixture.visible("graphActivityCell"));
    const char *entry = fixture.visible("graphActivity") ? "graphActivity" : "graphActivityCell";

    struct Gates
    {
        QSemaphore oldRead, newRead;
        std::atomic_bool between{ false };
    };

    const auto gates = std::make_shared<Gates>();
    storage::RecordWriter writer(storage::RecordWriter::Delivery::All);
    const auto release = qScopeGuard([gates] {
        gates->oldRead.release();
        gates->newRead.release();
    });
    // Queue one read per opening and hold the writer between them. The old
    // result must not replace the new opening's loading screen.
    writer.post(
            [gates] {
                gates->oldRead.acquire();
                return true;
            },
            {});
    QVERIFY(fixture.press(entry));
    QTRY_VERIFY(fixture.visible("activityMessage"));
    QVERIFY(fixture.press("activityClose"));
    QVERIFY(!fixture.visible("activity"));
    writer.post(
            [gates, directory = fixture.paths.directory] {
                gates->between = true;
                gates->newRead.acquire();
                return storage::profileTransaction(directory, [](QSqlDatabase &db) {
                    QSqlQuery update(db);
                    update.prepare("UPDATE profile_state SET payload=? WHERE name=?");
                    update.addBindValue(QStringLiteral("{\"milliseconds\":3480000}"));
                    update.addBindValue("reading-day:" + activityToday.toString(Qt::ISODate)
                                        + ":activity-seed");
                    return update.exec() && update.numRowsAffected() == 1;
                });
            },
            {});
    QVERIFY(fixture.press(entry));
    gates->oldRead.release();
    QTRY_VERIFY(gates->between.load());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(fixture.visible("activityMessage"));
    QVERIFY(!fixture.visible("activityOverview"));
    gates->newRead.release();
    QTRY_VERIFY(fixture.visible("activityOverview"));
    QTRY_COMPARE(labelText(fixture, "activityTodayFigure"), QString("58"));
    QVERIFY(fixture.press("activityClose"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("headerFooter"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(!fixture.visible("headerFooter") && !fixture.state().value("busy").toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());

    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(fixture.press("settingsIconColor"));
    if (!fixture.visible("settingsIconColor_nickel_blue"))
        QVERIFY(fixture.press("settingsIconColorNext"));
    QVERIFY(fixture.press("settingsIconColor_nickel_blue"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("navigationStats"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible(entry));
    checkShading(false, true, { "chapterBars" });
    QVERIFY(fixture.press(entry));
    QTRY_VERIFY(fixture.visible("activityOverview"));
    checkShading(false, true, { "activityWeek" });
    QVERIFY(fixture.press("activityCalendarTab"));
    QTRY_VERIFY(fixture.visible("activityCalendar"));
    QCOMPARE(fixture.widget("activity"), calendarView.data());
    checkCalendarShading(false);
    QVERIFY(fixture.press("activityRecordsTab"));
    checkShading(false, true, { "activityHours", "activityMilestones" });
}

void DesktopTests::activityVisibility_data()
{
    QTest::addColumn<bool>("hideActivity");
    QTest::newRow("shown") << false;
    QTest::newRow("hidden") << true;
}

void DesktopTests::activityVisibility()
{
    QFETCH(bool, hideActivity);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.preferences(),
                               { { "disable_activity", hideActivity } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(!fixture.widget("navigationActivity"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    QCOMPARE(fixture.visible("graphActivity") || fixture.visible("graphActivityCell"),
             !hideActivity);
    if (hideActivity)
        return;
    // Reopening Stats keeps the last summary while the history loads.
    auto *cell = fixture.widget("graphActivityCell");
    QVERIFY(cell);
    QTRY_VERIFY(!cell->accessibleDescription().isEmpty());
    const auto summary = cell->accessibleDescription();
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(!fixture.visible("chapterGraph"));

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
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    QCOMPARE(cell->accessibleDescription(), summary);
    gate->release.release();
}
