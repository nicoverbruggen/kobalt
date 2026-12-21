#include "ui/dialogs/modal_overlay.h"
#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

void ReaderLifecycleTests::appearanceTeardownStopsPanelCallbacks_data()
{
    QTest::addColumn<QString>("buttonName");
    QTest::addColumn<bool>("pending");
    QTest::newRow("text-ready") << "navigationText" << false;
    QTest::newRow("layout-ready") << "navigationLayout" << false;
    QTest::newRow("text-pending") << "navigationText" << true;
    QTest::newRow("layout-pending") << "navigationLayout" << true;
    QTest::newRow("settings") << "readingMenuSettings" << false;
}

// Checks that panel events stop calling the reader before its members are destroyed, including cancelled previews.
void ReaderLifecycleTests::appearanceTeardownStopsPanelCallbacks()
{
    QFETCH(QString, buttonName);
    QFETCH(bool, pending);
    bool destroying = false;
    int liveCallbacks = 0, teardownCallbacks = 0;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.display.presentation = [&](QWidget *) {
            auto presentation = std::make_unique<test::HostPresentation>();
            presentation->resumed = [&] { destroying = true; };
            return presentation;
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(host.window()));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    page->tapped(page->rect().center());
    auto *button = host.window()->findChild<QPushButton *>(buttonName);
    QVERIFY(button);
    const auto resume = qScopeGuard([] { engineActivity().pause(false); });
    if (pending)
        engineActivity().pause(true);
    button->click();
    if (pending)
        QTRY_VERIFY(inspectReader(host)["preview_busy"].toBool()
                    || inspectReader(host)["preview_queued"].toBool());
    else
        QTRY_VERIFY(!inspectReader(host)["preview_busy"].toBool()
                    && !inspectReader(host)["preview_queued"].toBool());
    // Observe the real subscription without accessing a destroyed Reader. This
    // makes a late callback an assertion failure instead of allocator-dependent UB.
    const auto observed = [&] {
        if (destroying)
            ++teardownCallbacks;
        else
            ++liveCallbacks;
    };
    if (buttonName == "readingMenuSettings") {
        auto *settings = static_cast<reader::SettingsPanel *>(
                host.window()->findChild<QWidget *>("settingsPanel"));
        QVERIFY(settings && settings->isVisible());
        settings->stylingHidden = observed;
        settings->hide();
        settings->show();
    } else {
        auto *preview = static_cast<reader::AppearancePreview *>(
                host.window()->findChild<QWidget *>("appearancePreview"));
        auto *panel = host.window()->findChild<QWidget *>("readingMenu");
        QVERIFY(preview && panel && panel->isVisible());
        preview->followPanel(panel, observed);
        QEvent moved(QEvent::Move);
        QCoreApplication::sendEvent(panel, &moved);
    }
    QCOMPARE(liveCallbacks, 1);
    host.shutdown();
    engineActivity().pause(false);
    QTRY_VERIFY(host.idle());
    QVERIFY(destroying);
    QCOMPARE(teardownCallbacks, 0);
}

void ReaderLifecycleTests::appearanceApplyOnNavigation_data()
{
    QTest::addColumn<QString>("action");
    QTest::addColumn<QString>("panel");
    QTest::newRow("stats") << "navigationStats" << "chapterGraph";
    QTest::newRow("chapters") << "navigationChapters" << "choices";
    QTest::newRow("search") << "readingMenuSearchOpen" << "search";
    QTest::newRow("bookmarks") << "readingMenuBookmarks" << "bookmarkList";
    QTest::newRow("seek") << "navigationSeek" << "pageScrubber";
}

void ReaderLifecycleTests::appearanceApplyOnNavigation()
{
    QFETCH(QString, action);
    QFETCH(QString, panel);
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
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    QVERIFY(click(canvas, text));
    QVERIFY(!host.session()->busy());
    auto *larger = sizeStep(host);
    QVERIFY(larger);
    QTRY_VERIFY(larger->isVisible() && larger->isEnabled());
    QVERIFY(click(canvas, larger));
    // A checkpoint queues the report file on the storage writer. Read the
    // live preview here and check persistence separately after reopening.
    const auto inspect = [&] { return host.window()->automation().inspect(); };
    QTRY_VERIFY(inspect()["preview_ready"].toBool() && !inspect()["preview_busy"].toBool());
    const auto textDraft = inspect()["preview_settings"].toObject();
    QVERIFY(textDraft["font_pixels"] != original["font_pixels"]);
    QCOMPARE(host.session()->state()["font_pixels"], original["font_pixels"]);
    auto *layout = host.window()->findChild<QPushButton *>("navigationLayout");
    QVERIFY(layout);
    QVERIFY(click(canvas, layout));
    auto *wider = host.window()->findChild<QPushButton *>("appearanceWider");
    QVERIFY(wider);
    QTRY_VERIFY(wider->isVisible() && wider->isEnabled());
    for (const auto *name : { "appearanceMargins", "verticalMargins" }) {
        auto *slider = host.window()->findChild<QSlider *>(name);
        QVERIFY(slider);
        QCOMPARE(slider->minimum(), 0);
        QCOMPARE(slider->maximum(), 315);
        QCOMPARE(slider->singleStep(), 3);
    }
    QCOMPARE(inspect()["preview_settings"].toObject()["font_pixels"], textDraft["font_pixels"]);
    QVERIFY(click(canvas, wider));
    QTRY_VERIFY(!inspect()["preview_busy"].toBool());
    auto *verticalMarginsMore = host.window()->findChild<QPushButton *>("verticalMarginsMore");
    QVERIFY(verticalMarginsMore);
    QVERIFY(click(canvas, verticalMarginsMore));
    QTRY_VERIFY(!inspect()["preview_busy"].toBool());
    const auto draft = inspect()["preview_settings"].toObject();
    QVERIFY(draft["margin_pixels"] != original["margin_pixels"]);
    QVERIFY(draft["top_margin_pixels"] != original["top_margin_pixels"]);
    QVERIFY(draft["bottom_margin_pixels"] != original["bottom_margin_pixels"]);
    QCOMPARE(draft["top_margin_pixels"], draft["bottom_margin_pixels"]);
    QCOMPARE(host.session()->state()["top_margin_pixels"], original["top_margin_pixels"]);
    QCOMPARE(host.session()->state()["bottom_margin_pixels"], original["bottom_margin_pixels"]);
    auto *destination = host.window()->findChild<QPushButton *>(action);
    QVERIFY(destination);
    QTRY_VERIFY(destination->isEnabled());
    QVERIFY(click(canvas, destination));
    // The panel opens, and is built, once the changes apply.
    QTRY_VERIFY_WITH_TIMEOUT(
            panelVisible(host.window(), qPrintable(panel)) && !host.session()->busy(), 10000);
    QCOMPARE(host.session()->state()["font_pixels"], draft["font_pixels"]);
    QCOMPARE(host.session()->state()["margin_pixels"], draft["margin_pixels"]);
    QCOMPARE(host.session()->state()["top_margin_pixels"], draft["top_margin_pixels"]);
    QCOMPARE(host.session()->state()["bottom_margin_pixels"], draft["bottom_margin_pixels"]);
    QTRY_VERIFY(!inspect()["preview_ready"].toBool());
    host.shutdown();
    QTRY_VERIFY(host.idle());
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QCOMPARE(host.session()->state()["font_pixels"], draft["font_pixels"]);
    QCOMPARE(host.session()->state()["margin_pixels"], draft["margin_pixels"]);
    QCOMPARE(host.session()->state()["top_margin_pixels"], draft["top_margin_pixels"]);
    QCOMPARE(host.session()->state()["bottom_margin_pixels"], draft["bottom_margin_pixels"]);
}

void ReaderLifecycleTests::appearanceRelayoutPreservesPassage()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto paths = testPaths();
    paths.directory = directory.path();
    paths.startup = paths.directory + "/startup-session";
    paths.active = paths.directory + "/active-session.json";
    paths.stateReport = paths.directory + "/state.json";
    paths.sessionReport = paths.directory + "/session.json";
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto inspect = [&] {
        host.window()->checkpoint();
        return storage::readJson(paths.stateReport);
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *noticeMessage = host.window()->findChild<QLabel *>("updatingText");
    QVERIFY(noticeMessage);
    auto *notice = noticeMessage->parentWidget();
    while (notice && !dynamic_cast<ui::ModalOverlay *>(notice))
        notice = notice->parentWidget();
    QVERIFY(notice);
    ui::ModalOverlay reference(host.window());
    reference.resize(notice->size());
    reference.setDimmed(true);
    const auto backdrop = [](QWidget *widget) {
        QImage image(32, 32, QImage::Format_ARGB32);
        image.fill(Qt::white);
        widget->render(&image, QPoint(), QRegion(QRect(0, 0, 32, 32)),
                       QWidget::DrawWindowBackground);
        return image;
    };
    QCOMPARE(backdrop(notice), backdrop(&reference));
    reference.setDimmed(false);
    QVERIFY(backdrop(notice) != backdrop(&reference));
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    const auto first = host.session()->state().value("position").toString();
    QVERIFY(!first.isEmpty());
    const bool rtl = host.session()->state().value("page_progression_rtl").toBool();
    QVERIFY(clickAt(canvas,
                    page->mapTo(canvas.surface(),
                                QPoint(rtl ? page->width() / 6 : page->width() * 5 / 6,
                                       page->height() / 2))));
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy()
                                     && host.session()->state().value("position").toString()
                                             != first,
                             10000);
    const auto anchor = host.session()->state().value("position").toString();
    QVERIFY(!anchor.isEmpty());
    auto *toolbar = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    QVERIFY(toolbar);
    const auto menu = [&] {
        if (!QTest::qWaitFor(
                    [&] { return host.window()->readyForPresentation() && !notice->isVisible(); },
                    30000))
            return false;
        if (!toolbar->isVisible()
            && !clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())))
            return false;
        return QTest::qWaitFor([&] { return toolbar->isVisible(); }, 30000);
    };
    const auto settings = [&] {
        if (!menu())
            return false;
        auto *button = host.window()->findChild<QPushButton *>("readingMenuSettings");
        return button
                && QTest::qWaitFor([&] { return button->isVisible() && button->isEnabled(); },
                                   30000)
                && click(canvas, button)
                && QTest::qWaitFor(
                        [&] {
                            auto *general = host.window()->findChild<QWidget *>("settingsPanel");
                            return general && general->isVisible() && general->isEnabled();
                        },
                        30000);
    };
    const auto closeSettings = [&] {
        auto *button = host.window()->findChild<QPushButton *>("settingsClose");
        return button
                && QTest::qWaitFor([&] { return button->isVisible() && button->isEnabled(); },
                                   30000)
                && click(canvas, button)
                && QTest::qWaitFor(
                        [&] {
                            auto *general = host.window()->findChild<QWidget *>("settingsPanel");
                            return (!general || !general->isVisible()) && !host.session()->busy();
                        },
                        30000);
    };
    const auto preserved = [&] {
        QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy(), 30000);
        // Reflow restores the canonical bookmark, rather than the new page start.
        QCOMPARE(host.session()->state().value("position").toString(), anchor);
    };
    const auto settingsToggle = [&](const char *name, const char *key) {
        QVERIFY(settings());
        auto *option = host.window()->findChild<QCheckBox *>(name);
        QVERIFY(option);
        const bool before = option->isChecked();
        QVERIFY(click(canvas, option));
        QCOMPARE(option->isChecked(), !before);
        // Dark mode saves asynchronously. Wait before asking Settings to close.
        QTRY_VERIFY_WITH_TIMEOUT(option->isEnabled() && !host.session()->busy()
                                         && host.session()->state().value(key).toBool() == !before,
                                 30000);
        QVERIFY(closeSettings());
        preserved();
        QCOMPARE(host.session()->state().value(key).toBool(), !before);
    };
    // Weight controls are disabled while Bionic Reading is active.
    if (host.session()->state().value("bold_reading").toString() != "off") {
        QVERIFY(settings());
        auto *option = host.window()->findChild<QCheckBox *>("settingsBionicReading");
        QVERIFY(option && option->isChecked());
        QVERIFY(click(canvas, option));
        QVERIFY(closeSettings());
        QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy()
                                         && host.session()->state().value("bold_reading").toString()
                                                 == "off",
                                 30000);
        preserved();
        QCOMPARE(host.session()->state().value("bold_reading").toString(), QString("off"));
    }
    const auto openText = [&] {
        QVERIFY(menu());
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationText")));
        QVERIFY(!host.session()->busy());
    };
    const auto apply = [&] {
        QTRY_VERIFY_WITH_TIMEOUT(!inspect()["preview_busy"].toBool(), 30000);
        const auto expected = inspect()["preview_settings"].toObject();
        QVERIFY(!expected.isEmpty());
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationStats")));
        auto *graph = host.window()->findChild<QWidget *>("chapterGraph");
        QVERIFY(graph);
        QTRY_VERIFY_WITH_TIMEOUT(graph->isVisible() && !host.session()->busy()
                                         && !inspect()["preview_ready"].toBool(),
                                 30000);
        for (const auto *key : { "font_face", "font_pixels", "weight_steps", "margin_pixels" })
            QCOMPARE(host.session()->state().value(key), expected.value(key));
        preserved();
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationStats")));
    };
    openText();
    const auto oldFace = host.session()->state().value("font_face");
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("appearanceFont")));
    const QString targetFace = oldFace.toString() == "Libron" ? kobalt::test::alternateReadingFace()
                                                              : QString("Libron");
    const QString targetLabel = oldFace.toString() == "Libron"
            ? kobalt::test::alternateReadingLabel()
            : QString("Libron");
    QPushButton *choice = nullptr;
    for (auto *label : host.window()->findChildren<QLabel *>())
        if (label->objectName().endsWith("Title") && label->text() == targetLabel)
            choice = qobject_cast<QPushButton *>(label->parentWidget());
    QVERIFY(choice);
    QVERIFY(choice->isVisible());
    QVERIFY(click(canvas, choice));
    QTRY_COMPARE_WITH_TIMEOUT(
            inspect()["preview_settings"].toObject().value("font_face").toString(), targetFace,
            30000);
    QTRY_VERIFY_WITH_TIMEOUT(!inspect()["preview_busy"].toBool(), 30000);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("fontClose")));
    QTRY_VERIFY(host.window()->findChild<QSlider *>("textSize")->isVisible());
    apply();
    QCOMPARE(host.session()->state().value("font_face").toString(), targetFace);
    QVERIFY(host.session()->state().value("font_face") != oldFace);
    openText();
    const auto oldPixels = host.session()->state().value("font_pixels");
    QVERIFY(click(canvas, sizeStep(host)));
    apply();
    QVERIFY(host.session()->state().value("font_pixels") != oldPixels);
    openText();
    auto *weight = host.window()->findChild<QSlider *>("fontWeight");
    QVERIFY(weight);
    const auto oldWeight = host.session()->state().value("weight_steps");
    QVERIFY(click(canvas,
                  host.window()->findChild<QPushButton *>(weight->value() == weight->maximum()
                                                                  ? "appearanceLighter"
                                                                  : "appearanceHeavier")));
    apply();
    QVERIFY(host.session()->state().value("weight_steps") != oldWeight);
    QVERIFY(menu());
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationLayout")));
    QVERIFY(!host.session()->busy());
    auto *margin = host.window()->findChild<QSlider *>("appearanceMargins");
    QVERIFY(margin);
    const auto oldMargin = host.session()->state().value("margin_pixels");
    QVERIFY(click(canvas,
                  host.window()->findChild<QPushButton *>(margin->value() == margin->maximum()
                                                                  ? "appearanceNarrower"
                                                                  : "appearanceWider")));
    apply();
    QVERIFY(host.session()->state().value("margin_pixels") != oldMargin);
    QVERIFY(settings());
    auto *bionic = host.window()->findChild<QCheckBox *>("settingsBionicReading");
    QVERIFY(bionic && !bionic->isChecked());
    QVERIFY(click(canvas, bionic));
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy()
                                     && host.session()->state().value("bold_reading").toString()
                                             == "bold",
                             30000);
    QVERIFY(closeSettings());
    preserved();
    QCOMPARE(host.session()->state().value("bold_reading").toString(), QString("bold"));
    settingsToggle("settingsDarkMode", "dark_mode");
    settingsToggle("settingsDarkMode", "dark_mode");
    for (const auto &size : { QSize(800, 1200), QSize(1400, 1000) }) {
        host.window()->setFixedSize(size);
        QTRY_COMPARE_WITH_TIMEOUT(inspect().value("viewport_width").toInt(), size.width(), 10000);
        preserved();
    }
}

void ReaderLifecycleTests::overflowClosesCurrentPanel_data()
{
    QTest::addColumn<QString>("target");
    for (const auto *target : { "text", "text-after-fonts", "fonts", "layout", "stats" })
        QTest::newRow(target) << QString::fromLatin1(target);
}

void ReaderLifecycleTests::overflowClosesCurrentPanel()
{
    QFETCH(QString, target);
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
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    const auto action = target == "layout" ? "navigationLayout"
            : target == "light"            ? "navigationLight"
            : target == "stats"            ? "navigationStats"
                                           : "navigationText";
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>(action)));
    QVERIFY(!host.session()->busy());
    if (target == "fonts" || target == "text-after-fonts") {
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("appearanceFont")));
        QTRY_VERIFY(panelVisible(host.window(), "choices"));
        if (target == "text-after-fonts")
            QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("fontClose")));
    }
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    QTRY_VERIFY(host.window()->findChild<QWidget *>("settingsPanel")->isVisible());
    for (const auto *name : { "readingMenuPanel", "choices", "lightPanel", "chapterGraph",
                              "bookmarkList", "search", "bottomNavigation" }) {
        auto *panel = host.window()->findChild<QWidget *>(name);
        QVERIFY(panel);
        QVERIFY2(!panel->isVisible(), name);
    }
    QVERIFY(!host.window()->findChild<QPushButton *>("navigationText")->isChecked());
    QVERIFY(!host.window()->findChild<QPushButton *>("navigationLayout")->isChecked());
}

void ReaderLifecycleTests::appearanceSettingsRetainsDraft()
{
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
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    QVERIFY(click(canvas, text));
    QVERIFY(!host.session()->busy());
    auto *larger = sizeStep(host);
    QVERIFY(larger);
    QTRY_VERIFY(larger->isEnabled());
    QVERIFY(click(canvas, larger));
    QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                && !inspectReader(host)["preview_busy"].toBool());
    const auto draft = inspectReader(host)["preview_settings"].toObject();
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("appearanceFont")));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("fontClose")));
    auto *settings = host.window()->findChild<QPushButton *>("readingMenuSettings");
    QVERIFY(settings);
    QVERIFY(click(canvas, settings));
    auto *panel = host.window()->findChild<QWidget *>("settingsPanel");
    QVERIFY(panel);
    QTRY_VERIFY(panel->isVisible());
    QVERIFY(!host.window()->findChild<QWidget *>("readingMenuPanel")->isVisible());
    QCOMPARE(inspectReader(host)["preview_settings"].toObject(), draft);
    QCOMPARE(host.session()->state()["font_pixels"], original["font_pixels"]);
    QVERIFY(!text->isVisible());
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
    auto *counter = host.window()->findChild<QLabel *>("settingsOptionsPage");
    QVERIFY(counter && counter->isVisible());
    const auto settingsPage = counter->text();

    struct ResumeWorker
    {
        ~ResumeWorker() { engineActivity().pause(false); }
    } resumeWorker;

    engineActivity().pause(true);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
    QTRY_VERIFY(host.session()->busy() && panel->isVisible());
    host.window()->pageButton(1);
    QCOMPARE(counter->text(), settingsPage);
    host.window()->pageButton(-1);
    QCOMPARE(counter->text(), settingsPage);
    engineActivity().pause(false);
    QTRY_VERIFY_WITH_TIMEOUT(!panel->isVisible() && !host.session()->busy(), 10000);
    QCOMPARE(host.session()->state()["font_pixels"], draft["font_pixels"]);
    QVERIFY(!host.window()->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, text));
    QTRY_VERIFY_WITH_TIMEOUT(larger->isVisible() && larger->isEnabled() && !host.session()->busy(),
                             10000);
    QCOMPARE(host.session()->state()["font_pixels"], draft["font_pixels"]);
}

void ReaderLifecycleTests::appearanceWriteFailureRetainsDraft_data()
{
    QTest::addColumn<bool>("exit");
    QTest::addColumn<bool>("discard");
    QTest::newRow("sleep-retry") << false << false;
    QTest::newRow("exit-retry") << true << false;
    QTest::newRow("exit-discard") << true << true;
}

void ReaderLifecycleTests::appearanceWriteFailureRetainsDraft()
{
    QFETCH(bool, exit);
    QFETCH(bool, discard);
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
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *layout = host.window()->findChild<QPushButton *>("navigationLayout");
    QVERIFY(layout);
    QVERIFY(click(canvas, layout));
    auto *wider = host.window()->findChild<QPushButton *>("appearanceWider");
    QVERIFY(wider);
    QTRY_VERIFY(wider->isEnabled());
    QVERIFY(click(canvas, wider));
    QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                && !inspectReader(host)["preview_busy"].toBool());
    const auto draft = inspectReader(host)["preview_settings"].toObject();
    // Rotation is the Layout preference saved when the panel closes. The
    // test host records the turn without rotating the screen.
    auto *portrait = host.window()->findChild<QPushButton *>("orientation1");
    auto *landscape = host.window()->findChild<QPushButton *>("orientation2");
    QVERIFY(portrait);
    QVERIFY(landscape);
    const int orientation = landscape->isChecked() ? 1 : 2;
    QVERIFY(click(canvas, orientation == 1 ? portrait : landscape));
    QTRY_VERIFY(!inspectReader(host)["preview_busy"].toBool());
    QTRY_VERIFY(host.window()->readyForPresentation());
    const QString path = testPaths().preferences();
    QFile savedFile(path);
    const bool existed = savedFile.exists();
    QByteArray savedBytes;
    if (existed) {
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        savedBytes = savedFile.readAll();
        savedFile.close();
        QVERIFY(savedFile.remove());
    }
    QVERIFY(QDir().mkpath(path));

    struct RestoreFile
    {
        QString path;
        bool existed;
        QByteArray bytes;

        ~RestoreFile()
        {
            if (QFileInfo(path).isDir())
                QDir(path).removeRecursively();
            else
                QFile::remove(path);
            if (existed) {
                QFile file(path);
                if (file.open(QIODevice::WriteOnly))
                    file.write(bytes);
            }
        }
    } restore{ path, existed, savedBytes };

    auto *search = host.window()->findChild<QPushButton *>("readingMenuSearchOpen");
    QVERIFY(search);
    // Leaving Layout applies the draft before reporting the failed write.
    QVERIFY(click(canvas, search));
    QTRY_VERIFY(panelVisible(host.window(), "search") && !host.session()->busy());
    QCOMPARE(host.session()->state()["margin_pixels"], draft["margin_pixels"]);
    auto confirm = [&] {
        return host.window()->findChild<QPushButton *>("settingsWriteErrorConfirm");
    };
    QTRY_VERIFY(confirm() && confirm()->isVisible());
    QVERIFY(click(canvas, confirm()));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("settingsWriteError"));
    if (exit) {
        host.window()->close();
        QTRY_VERIFY(host.window() && host.window()->findChild<QPushButton *>("closeSaveRetry"));
        QVERIFY(!confirm());
        QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
        if (discard) {
            const auto identity = host.book()->identity();
            const auto position = host.session()->state().value("position");
            // A newer profile blocks preference edits but allows the book checkpoint.
            QVERIFY(QDir(path).removeRecursively());
            QVERIFY(savedFile.open(QIODevice::WriteOnly));
            QCOMPARE(savedFile.write("{\"schema\":2}"), qint64(12));
            savedFile.close();
            // The first close may already have saved this position.
            QTRY_VERIFY(!host.window()->pendingStorageSave());
            auto prior = storage::readBookState(testPaths(), identity).object;
            prior["position"] = "previous";
            QVERIFY(storage::writeBookState(testPaths(), identity, prior));
            QVERIFY(storage::readBookState(testPaths(), identity).object.value("position")
                    != position);
            host.window()->findChild<QPushButton *>("closeSaveRetry")->click();
            QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveQuit"));
            host.window()->findChild<QPushButton *>("closeSaveQuit")->click();
            QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
            QCOMPARE(storage::readBookState(testPaths(), identity).object.value("position"),
                     position);
            return;
        }
        QVERIFY(QDir(path).removeRecursively());
        host.window()->findChild<QPushButton *>("closeSaveRetry")->click();
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        host.open(fixture(), nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    } else {
        QVERIFY(QDir(path).removeRecursively());
        host.window()->sleepReader();
        QTRY_VERIFY(!host.window()->pendingStorageSave());
        host.window()->wakeReader();
    }
    QTRY_COMPARE(storage::readJson(path).value("orientation").toInt(), orientation);
    QCOMPARE(host.session()->state()["margin_pixels"], draft["margin_pixels"]);
}

void ReaderLifecycleTests::appearanceSleepRetainsDraft()
{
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
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    QVERIFY(click(canvas, text));
    QVERIFY(!host.session()->busy());
    auto *larger = sizeStep(host);
    QVERIFY(larger);
    QTRY_VERIFY(larger->isEnabled());
    QVERIFY(click(canvas, larger));
    QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                && !inspectReader(host)["preview_busy"].toBool());
    const auto draft = inspectReader(host)["preview_settings"].toObject();
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    QCOMPARE(host.session()->state()["font_pixels"], original["font_pixels"]);
    QCOMPARE(inspectReader(host)["preview_settings"].toObject(), draft);
    auto *search = host.window()->findChild<QPushButton *>("readingMenuSearchOpen");
    QVERIFY(search);
    QTRY_VERIFY(search->isVisible());
    QVERIFY(click(canvas, search));
    QTRY_VERIFY_WITH_TIMEOUT(panelVisible(host.window(), "search") && !host.session()->busy(),
                             10000);
    QCOMPARE(host.session()->state()["font_pixels"], draft["font_pixels"]);
}

void ReaderLifecycleTests::appearanceFailedPreviewDismisses_data()
{
    QTest::addColumn<bool>("exit");
    QTest::newRow("navigation") << false;
    QTest::newRow("exit") << true;
}

void ReaderLifecycleTests::appearanceFailedPreviewDismisses()
{
    QFETCH(bool, exit);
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
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    // Revoke the real source lease after opening to fail the next preview deterministically.
    host.session()->revokeSource();
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    QVERIFY(click(canvas, text));
    auto *step = sizeStep(host);
    QVERIFY(step);
    QVERIFY(click(canvas, step));
    auto *error = host.window()->findChild<QLabel *>("previewLabel");
    QVERIFY(error);
    QTRY_VERIFY_WITH_TIMEOUT(error->isVisible() && !error->text().isEmpty(), 10000);
    QVERIFY(!inspectReader(host)["preview_ready"].toBool());
    if (exit) {
        host.window()->close();
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
    } else {
        auto *search = host.window()->findChild<QPushButton *>("readingMenuSearchOpen");
        QVERIFY(search);
        QVERIFY(click(canvas, search));
        QTRY_VERIFY(panelVisible(host.window(), "search"));
        QCOMPARE(host.session()->state()["font_pixels"], original["font_pixels"]);
        QVERIFY(!inspectReader(host)["preview_busy"].toBool());
    }
}

void ReaderLifecycleTests::appearanceApplyFailureCanExit()
{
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
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    QVERIFY(click(canvas, text));
    QVERIFY(!host.session()->busy());
    auto *step = sizeStep(host);
    QVERIFY(step);
    QTRY_VERIFY(step->isEnabled());
    QVERIFY(click(canvas, step));
    QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                && !inspectReader(host)["preview_busy"].toBool());
    // Reject a real engine update before Reader observes apply completion.
    // Revoking a source alone cannot fail a reflow of an already cached document.
    const auto productionUpdated = host.session()->updated;
    bool rejectUpdate = true;

    struct RestoreUpdated
    {
        QPointer<ReaderSession> session;
        std::function<void()> callback;

        ~RestoreUpdated()
        {
            if (session)
                session->updated = callback;
        }
    } restore{ host.session(), productionUpdated };

    host.session()->updated = [&, productionUpdated] {
        if (rejectUpdate) {
            rejectUpdate = false;
            auto invalid = host.session()->state();
            invalid["font_pixels"] = 0;
            host.session()->editAppearance(kobalt::appearance::Patch(invalid));
        } else if (productionUpdated)
            productionUpdated();
    };
    auto *search = host.window()->findChild<QPushButton *>("readingMenuSearchOpen");
    QVERIFY(search);
    QVERIFY(click(canvas, search));
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy() && !host.session()->error().isEmpty(), 10000);
    QVERIFY(host.window()->isEnabled());
    QVERIFY(!panelVisible(host.window(), "search"));
    host.window()->close();
    QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
}

// A failed resource read must allow another page turn and closing Settings.
void ReaderLifecycleTests::appearanceResourceFailureKeepsPageTurnsAndSettings()
{
    const auto path = fixture();
    std::weak_ptr<ResourceCache> resources;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.resources = [&](std::shared_ptr<SourceLease> lease) {
        return [&, factory = localResourceFactory(path, lease)](
                       QMap<QString, qint64> sizes, const QString &font,
                       std::shared_ptr<std::atomic_bool> rejected) {
            sizes.insert("missing.png", 1024);
            auto cache = factory(sizes, font, rejected);
            resources = cache;
            return cache;
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    // Fail an actual ZIP read after opening. The document still has usable pages.
    bool failed = false;
    qt::invoke(
            engineWorker(),
            [&] {
                if (auto cache = resources.lock()) {
                    cache->readBounded("missing.png", ResourceCache::budgetBytes);
                    failed = cache->failure() == ResourceCache::Failure::Transfer;
                }
            },
            Qt::BlockingQueuedConnection);
    QVERIFY(failed);
    for (int direction : { 1, 1, -1 }) {
        const auto previous = host.session()->image().cacheKey();
        QVERIFY(host.session()->turn(direction));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(host.session()->image().cacheKey() != previous);
        QCOMPARE(host.session()->turnDirection(), direction);
        QVERIFY(host.session()->error().isEmpty());
        QVERIFY(!host.session()->notice().isEmpty());
    }
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    QPointer<QPushButton> close = host.window()->findChild<QPushButton *>("settingsClose");
    QVERIFY(close && close->isVisible());
    QVERIFY(click(canvas, close));
    QTRY_VERIFY(!close || !close->isVisible());
}

void ReaderLifecycleTests::appearanceCloseDuringPreview_data()
{
    QTest::addColumn<bool>("edit");
    QTest::addColumn<bool>("shutdown");
    QTest::newRow("exit-unedited") << false << false;
    QTest::newRow("exit-reflow") << true << false;
    QTest::newRow("shutdown-unedited") << false << true;
    QTest::newRow("shutdown-reflow") << true << true;
}

void ReaderLifecycleTests::appearanceCloseDuringPreview()
{
    QFETCH(bool, edit);
    QFETCH(bool, shutdown);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    int expectedPixels = original["font_pixels"].toInt();
    if (edit) {
        QVERIFY(click(canvas, text));
        auto *larger = sizeStep(host);
        auto *size = host.window()->findChild<QSlider *>("textSize");
        QVERIFY(larger);
        QVERIFY(size);
        QTRY_VERIFY(larger->isEnabled());
        larger->click();
        if (!shutdown)
            expectedPixels = halfPointPixels(size->value());
    } else
        text->click();
    if (edit)
        QVERIFY(inspectReader(host)["preview_busy"].toBool()
                || inspectReader(host)["preview_queued"].toBool());
    if (shutdown)
        host.shutdown();
    else
        host.window()->close();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QVERIFY(host.idle());
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QCOMPARE(host.session()->state()["font_pixels"].toInt(), expectedPixels);
}

void ReaderLifecycleTests::appearanceSleepDuringFirstEdit()
{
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
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *text = host.window()->findChild<QPushButton *>("navigationText");
    QVERIFY(text);
    text->click();
    QVERIFY(!host.session()->busy());
    auto *step = sizeStep(host);
    QVERIFY(step);
    step->click();
    QVERIFY(inspectReader(host)["preview_busy"].toBool()
            || inspectReader(host)["preview_queued"].toBool());
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    QTRY_VERIFY(inspectReader(host)["preview_ready"].toBool()
                && !inspectReader(host)["preview_busy"].toBool());
    host.window()->wakeReader();
    auto *font = host.window()->findChild<QPushButton *>("appearanceFont");
    QVERIFY(font);
    QTRY_VERIFY(font->isVisible() && font->isEnabled());
    QCOMPARE(host.session()->state()["font_pixels"], original["font_pixels"]);
}

// Physical Clara BW reports: a second drag right after the first did
// nothing, and Overflow ignored taps while the preview rendered.
void ReaderLifecycleTests::appearanceDragsDuringPreview_data()
{
    QTest::addColumn<bool>("slow");
    QTest::newRow("preview-ready") << false;
    // A held engine worker stands in for the Clara BW, where the preview
    // is still opening and rendering while the finger moves.
    QTest::newRow("preview-rendering") << true;
}

void ReaderLifecycleTests::appearanceDragsDuringPreview()
{
    QFETCH(bool, slow);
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
    const auto original = host.session()->state();
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationText")));
    auto *weight = host.window()->findChild<QSlider *>("fontWeight");
    auto *size = host.window()->findChild<QSlider *>("textSize");
    auto *overflow = host.window()->findChild<QPushButton *>("readingMenuSettings");
    QVERIFY(weight && size && overflow);
    QTRY_VERIFY(weight->isVisible());

    struct Release
    {
        ~Release() { engineActivity().pause(false); }
    } release;

    if (slow)
        engineActivity().pause(true);
    // Drag before the preview has opened, then drag again at once.
    QStringList disabled;
    const auto watch = [&] {
        for (auto *widget : { static_cast<QWidget *>(weight), static_cast<QWidget *>(size),
                              static_cast<QWidget *>(overflow) })
            if (!widget->isEnabled() && !disabled.contains(widget->objectName()))
                disabled.append(widget->objectName());
    };
    const int thickness = weight->value();
    drag(canvas, weight, thickness, thickness + 3, watch);
    watch();
    QCOMPARE(weight->value(), thickness + 3);
    drag(canvas, weight, thickness + 3, thickness + 1, watch);
    watch();
    QCOMPARE(weight->value(), thickness + 1);
    // Text size snaps to stops, so keep the value the finger lands on.
    const int halfPoints = size->value();
    // An earlier row may have saved a large size for this book.
    const bool smaller = halfPoints > (size->minimum() + size->maximum()) / 2;
    dragAcross(canvas, size, smaller ? .8 : .3, smaller ? .2 : .8, watch);
    watch();
    const int landed = size->value();
    QVERIFY(landed != halfPoints);
    QVERIFY2(disabled.isEmpty(), qPrintable(disabled.join(',')));
    // The latest values stay on the controls while the preview renders.
    QCoreApplication::processEvents();
    QCOMPARE(weight->value(), thickness + 1);
    QCOMPARE(size->value(), landed);
    // Overflow opens at once and keeps the pending edits.
    QVERIFY(click(canvas, overflow));
    auto *general = host.window()->findChild<QWidget *>("settingsPanel");
    QVERIFY(general);
    QTRY_VERIFY(general->isVisible());
    if (slow) {
        // The edits are still queued: closing Settings waits for the
        // preview instead of applying the unedited book settings.
        QVERIFY(!inspectReader(host)["preview_ready"].toBool());
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
        QCoreApplication::processEvents();
        QVERIFY(general->isVisible());
        QVERIFY(!host.session()->busy());
        engineActivity().pause(false);
    } else
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
    QTRY_VERIFY_WITH_TIMEOUT(!general->isVisible() && !host.session()->busy()
                                     && !inspectReader(host)["appearance_panel_open"].toBool(),
                             15000);
    QCOMPARE(host.session()->state()["weight_steps"].toInt(), thickness + 1);
    QCOMPARE(host.session()->state()["font_pixels"].toInt(), kobalt::halfPointPixels(landed));
    QVERIFY(host.session()->state()["font_pixels"] != original["font_pixels"]);
}

// A preview of the same book preempts estimates without abandoning their
// continuation or changing the reading position.
void ReaderLifecycleTests::appearancePreviewInterruptsEstimate()
{
    renderingMode::setOverride(1);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QTemporaryDir logs;
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);

    struct Trace
    {
        std::atomic_bool armed{ false }, started{ false }, interrupted{ false }, sample{ false };
        std::atomic_int completed{ 0 };
    };

    auto trace = std::make_shared<Trace>();
    setDiagnosticObserver([trace](const QJsonObject &event) {
        if (event.value("work") != "Page estimates")
            return;
        if (event.value("event") == "engine-work-start" && !trace->armed.exchange(true)) {
            engineActivity().pause(true);
            trace->started = true;
        }
        if (event.value("event") == "engine-work-end") {
            if (event.value("completed").toBool())
                ++trace->completed;
            else
                trace->interrupted = true;
        }
    });
    const auto reset = qScopeGuard([] {
        engineActivity().pause(false);
        setDiagnosticObserver({});
        pauseDiagnostics(true);
        renderingMode::setOverride(-1);
    });
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(trace->started.load(), 10000);
    const auto position = host.session()->state().value("position");
    StyleSampleRequest request;
    request.settings = styleSampleSettings(host.session()->state());
    request.key = "font_pixels";
    request.values = { 28 };
    request.page = { 600, 800 };
    request.thumbnail = { 120, 160 };
    renderStyleSample(host.session()->fontInputs(), request, host.window(),
                      [trace](StyleSample sample) { trace->sample = sample.valid(); });
    engineActivity().pause(false);
    QTRY_VERIFY_WITH_TIMEOUT(trace->interrupted.load() && trace->sample.load()
                                     && trace->completed.load() > 0
                                     && host.session()->totalWords() > 0,
                             10000);
    QCOMPARE(host.session()->state().value("position"), position);
}

// Checks that a failed appearance save stops after three attempts, page turns and background saves do not retry it, and a commit does.
void ReaderLifecycleTests::appearanceRetryCooldown()
{
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy() && !host.book()->savesPending());

    std::atomic<int> failures{ 0 }, attempts{ 0 };
    initializeDiagnostics(root.path() + "/diagnostics", false);
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == QStringLiteral("appearance-settings-unsaved")) {
            attempts = event.value("attempts").toInt();
            ++failures;
        }
    });

    struct ResetDiagnostics
    {
        ~ResetDiagnostics()
        {
            setDiagnosticObserver({});
            pauseDiagnostics(true);
        }
    } resetDiagnostics;

    const auto preferences = paths.preferences(), backup = preferences + ".retry-test";
    const auto original = storage::readPreferences(preferences).object;
    QVERIFY(QFile::rename(preferences, backup));

    struct RestorePreferences
    {
        QString preferences, backup;

        ~RestorePreferences()
        {
            QDir().rmdir(preferences);
            QFile::rename(backup, preferences);
        }
    } restore{ preferences, backup };

    QVERIFY(QDir().mkpath(preferences));
    QVERIFY(host.session()->setVerticalMargins(readingPixels(40)));
    QTRY_VERIFY(!host.session()->busy());
    host.book()->rememberAppearance();
    QTRY_VERIFY(!host.book()->savesPending());
    flushDiagnostics();
    QCOMPARE(failures.load(), 1);
    QCOMPARE(attempts.load(), 3);

    const auto turn = [&](int direction) {
        const auto before = host.session()->state().value("position");
        test::skipPageTurnWindow();
        host.window()->pageButton(direction);
        QTRY_VERIFY(!host.session()->busy() && host.session()->state().value("position") != before);
        QTRY_VERIFY(!host.book()->savesPending());
    };
    for (int i = 0; i < 24; ++i)
        turn(i % 2 ? -1 : 1);
    // A new edit replaces the retained snapshot without resetting cooldown.
    QVERIFY(host.session()->setVerticalMargins(readingPixels(48)));
    QTRY_VERIFY(!host.session()->busy());
    host.book()->rememberAppearance();
    const auto expectedMargin = host.book()->checkpointState().value("top_margin_pixels");
    for (int i = 0; i < 3; ++i) {
        host.book()->saveReadingActivity();
        QTRY_VERIFY(!host.book()->savesPending());
    }
    // A pending appearance retry keeps savesPending() true, so none can
    // follow once it is false.
    QCoreApplication::processEvents();
    flushDiagnostics();
    QCOMPARE(failures.load(), 1);

    QVERIFY(QDir().rmdir(preferences));
    QVERIFY(QFile::rename(backup, preferences));
    // Background progress must not bypass the appearance retry policy.
    QCOMPARE(host.book()->queueCheckpoint().value("top_margin_pixels"), expectedMargin);
    QTRY_VERIFY(!host.book()->savesPending());
    for (int i = 0; i < 6; ++i)
        turn(i % 2 ? -1 : 1);
    host.book()->saveReadingActivity();
    QTRY_VERIFY(!host.book()->savesPending());
    QCOMPARE(storage::readPreferences(preferences).object, original);

    // A different writer changed only the side margin during the cooldown.
    const int side =
            host.session()->state().value("margin_pixels").toInt() == readingPixels(73) ? 61 : 73;
    const QJsonObject edit{ { appearance::pageMarginsKey,
                              QJsonObject{ { "margin_pixels", side } } } };
    QVERIFY(storage::updatePreferences(preferences, {}, edit));

    // An explicit commit can save during cooldown and clears its failure.
    host.window()->checkpoint();
    QCOMPARE(storage::readPreferences(preferences)
                     .object.value(appearance::pageMarginsKey)
                     .toObject()
                     .value("top_margin_pixels"),
             expectedMargin);
    QVERIFY(host.session()->setVerticalMargins(readingPixels(56)));
    QTRY_VERIFY(!host.session()->busy());
    host.book()->rememberAppearance();
    QTRY_VERIFY(!host.book()->savesPending());
    QCOMPARE(storage::readPreferences(preferences)
                     .object.value(appearance::pageMarginsKey)
                     .toObject()
                     .value("top_margin_pixels"),
             host.book()->checkpointState().value("top_margin_pixels"));

    QSignalSpy closed(&host, &ReaderFixture::closed);
    host.window()->close();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QVERIFY(host.idle());
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QCOMPARE(host.session()->state().value("margin_pixels").toInt(), readingPixels(side));
    QCOMPARE(host.session()->state().value("top_margin_pixels").toInt(), readingPixels(56));
}

void ReaderLifecycleTests::appearanceOpeningDoesNotRepaintToolbar_data()
{
    QTest::addColumn<QString>("buttonName");
    QTest::newRow("text") << "navigationText";
    QTest::newRow("layout") << "navigationLayout";
    QTest::newRow("stats") << "navigationStats";
    QTest::newRow("font-picker-back") << "fontClose";
}

void ReaderLifecycleTests::appearanceOpeningDoesNotRepaintToolbar()
{
    QFETCH(QString, buttonName);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(host.window()));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    page->tapped(page->rect().center());
    if (buttonName == "fontClose") {
        host.window()->findChild<QPushButton *>("navigationText")->click();
        host.window()->findChild<QPushButton *>("appearanceFont")->click();
    }
    auto *toolbar = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    auto *button = host.window()->findChild<QPushButton *>(buttonName);
    QVERIFY(toolbar);
    QVERIFY(button);
    QCoreApplication::processEvents();
    PaintRegions paints;
    toolbar->installEventFilter(&paints);
    for (auto *widget : toolbar->findChildren<QWidget *>())
        widget->installEventFilter(&paints);
    // Measure the view transition without button press/release feedback.
    button->click();
    QVERIFY(!host.session()->busy());
    QCoreApplication::processEvents();
    QCOMPARE(paints.count, 0);
}
