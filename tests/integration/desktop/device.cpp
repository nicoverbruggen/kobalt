#include "platform/api/reader_refresh.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// The status bar sizes the device. Automatic fits it to the window; a
// fixed zoom gives it a share of its real size and lets the stage scroll.
void DesktopTests::deviceZoom()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *automatic = fixture.window.findChild<QCheckBox *>("desktopZoomAutomatic");
    auto *slider = fixture.window.findChild<QSlider *>("desktopZoomSlider");
    auto *label = fixture.window.findChild<QLabel *>("desktopZoomLabel");
    auto *frame = fixture.window.findChild<QWidget *>("desktopDeviceFrame");
    auto *scroller = fixture.window.findChild<QScrollArea *>("desktopStageScroller");
    auto *statusBar = fixture.window.findChild<QStatusBar *>("desktopStatusBar");
    auto *showStatusBar = fixture.window.findChild<QAction *>("desktopShowStatusBar");
    QVERIFY(automatic && slider && label && frame && scroller && statusBar && showStatusBar);
    QVERIFY(automatic->isChecked());
    QTRY_VERIFY(frame->isVisible());
    const auto fits = [&] {
        const QRect viewport(QPoint(), scroller->viewport()->size());
        return scroller->widget()->size() == viewport.size()
                && viewport.contains(frame->geometry());
    };
    QTRY_VERIFY(fits());
    // Automatic keeps the fixed size still, greyed, while the window resizes.
    QCOMPARE(slider->value(), 100);
    QCOMPARE(label->text(), QStringLiteral("100%"));
    QVERIFY(!label->isEnabled());
    const int fitted = frame->width();
    fixture.window.resize(fixture.window.minimumSize());
    QTRY_VERIFY(frame->width() < fitted && fits());
    QCOMPARE(slider->value(), 100);
    QCOMPARE(label->text(), QStringLiteral("100%"));

    // Clara is 1323 device pixels wide at 300 PPI.
    const qreal real = 1323 * fixture.window.screen()->physicalDotsPerInch() / 300.0;
    automatic->setChecked(false);
    QVERIFY(label->isEnabled());
    QTRY_VERIFY(qAbs(frame->width() - real) <= 1);
    const int fixedWidth = frame->width();
    slider->setValue(200);
    QVERIFY(!automatic->isChecked());
    QCOMPARE(label->text(), QStringLiteral("200%"));
    QTRY_VERIFY(qAbs(frame->width() - 2 * real) <= 1);
    // The toolbar sets the minimum window width. The stage keeps its margin
    // and scrolls by the amount that exceeds the available viewport.
    QVERIFY(scroller->widget()->width() >= frame->width() + 40);
    QVERIFY(scroller->widget()->height() >= frame->height() + 40);
    QTRY_COMPARE(scroller->horizontalScrollBar()->maximum(),
                 scroller->widget()->width() - scroller->viewport()->width());
    QTRY_COMPARE(scroller->verticalScrollBar()->maximum(),
                 scroller->widget()->height() - scroller->viewport()->height());
    slider->setValue(100);
    QTRY_COMPARE(frame->width(), fixedWidth);

    automatic->setChecked(true);
    QTRY_VERIFY(fits());
    QVERIFY(!label->isEnabled());
    // Moving the slider leaves Automatic.
    slider->setValue(150);
    QVERIFY(!automatic->isChecked());
    QTRY_VERIFY(qAbs(frame->width() - 1.5 * real) <= 1);

    // Fill window has no device to size.
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QTRY_VERIFY(!slider->isEnabled() && !automatic->isEnabled() && !label->isEnabled());

    showStatusBar->trigger();
    QTRY_VERIFY(!statusBar->isVisible());
    showStatusBar->trigger();
    QTRY_VERIFY(statusBar->isVisible());
}

// Every preview uses the same power controls in the Library and the reader.
void DesktopTests::deviceEmulation()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readPreferences(fixture.paths.preferences()).object;
    sleep::setDesign(preferences, sleep::Design::Bookmark);
    QVERIFY(storage::writePreferences(fixture.paths.preferences(), preferences));
    auto *picker = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    picker->setCurrentIndex(1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *sleep = fixture.window.findChild<QAction *>("desktopSleep");
    auto *shutdown = fixture.window.findChild<QAction *>("desktopShutDown");
    auto *power = fixture.window.findChild<QPushButton *>("desktopPowerButton");
    auto *off = fixture.window.findChild<QLabel *>("desktopOffScreen");
    QVERIFY(sleep && shutdown && power && off);
    QVERIFY(power->isVisible() && power->isEnabled() && shutdown->isEnabled());
    const auto captures = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    const auto capture = [&](const QString &name) {
        return captures.isEmpty() || fixture.window.grab().save(captures + "/" + name + ".png");
    };
    QVERIFY(capture("desktop-power-toolbar"));
    const auto position = fixture.state().value("position");
    power->click();
    QVERIFY(!off->isHidden() && !off->pixmap().isNull());
    QVERIFY(capture("desktop-power-asleep"));
    QVERIFY(fixture.window.readerWindow()->isHidden());
    QVERIFY(!picker->isEnabled() && power->isEnabled());
    QCOMPARE(sleep->text(), QStringLiteral("Wake"));
    power->click();
    QVERIFY(off->isHidden());
    QTRY_VERIFY(!fixture.window.readerWindow()->isHidden());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(picker->isEnabled());
    QCOMPARE(fixture.state().value("position"), position);
    QTest::mousePress(power, Qt::LeftButton);
    QTRY_COMPARE(shutdown->text(), QStringLiteral("Power On"));
    QTRY_VERIFY(power->isEnabled());
    QTest::mouseRelease(power, Qt::LeftButton);
    QVERIFY(!off->isHidden() && !sleep->isEnabled() && !off->pixmap().isNull());
    QVERIFY(capture("desktop-power-off"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 10000);
    QVERIFY(!fixture.window.readerWindow());
    QCOMPARE(power->accessibleName(), QStringLiteral("Power On"));
    power->click();
    QVERIFY(off->isHidden() && picker->isEnabled());
    auto *lock = fixture.window.findChild<QAction *>("desktopLockOnWake");
    QVERIFY(lock);
    lock->setChecked(true);
    for (const int preset : { 3, 0 }) {
        picker->setCurrentIndex(preset);
        QVERIFY(sleep->isVisible() && power->isVisible() && sleep->isEnabled());
        sleep->trigger();
        QVERIFY(off->isVisible() && !picker->isEnabled() && !off->pixmap().isNull());
        power->click();
        QCOMPARE(sleep->text(), QStringLiteral("Unlock"));
        QVERIFY(off->pixmap().isNull());
        QVERIFY(capture("desktop-power-locked"));
        fixture.window.openBook(book);
        QVERIFY(fixture.window.idle());
        power->click();
        QVERIFY(off->isHidden() && picker->isEnabled());
    }
    shutdown->trigger();
    QVERIFY(off->isVisible() && !sleep->isEnabled());
    shutdown->trigger();
    QVERIFY(off->isHidden());

    // Power Off disables the reader. A failed save must not wait for a
    // confirmation behind that screen or leave the Power On button disabled.
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    reader->checkpoint();
    const auto current = fixture.state().value("position");
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("position") != current);
    QVERIFY(sql("CREATE TRIGGER refuse_power_off BEFORE UPDATE ON book_state "
                "BEGIN SELECT RAISE(ABORT,'test'); END"));
    shutdown->trigger();
    QVERIFY(off->isVisible());
    const auto retry = [&] {
        return reader ? reader->findChild<QPushButton *>("closeSaveRetry") : nullptr;
    };
    QTRY_VERIFY(fixture.window.idle() || retry());
    if (!fixture.window.idle()) {
        QVERIFY(sql("DROP TRIGGER refuse_power_off"));
        retry()->click();
        QTRY_VERIFY(fixture.window.idle());
        QFAIL("Power Off left a save prompt behind the power screen");
    }
    QVERIFY(power->isEnabled());
    power->click();
    QVERIFY(off->isHidden() && picker->isEnabled());
}

void DesktopTests::refreshPreview()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readPreferences(fixture.paths.preferences()).object;
    preferences["screen_refresh"] = "1";
    preferences[pageTurn::preferenceKey] = pageTurn::value(pageTurn::Style::Sweep);
    QVERIFY(storage::writePreferences(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);

    auto *picker = fixture.window.findChild<QComboBox *>("desktopEinkSimulation");
    auto *effect = fixture.window.findChild<QVariantAnimation *>("desktopEinkTransition");
    auto *flash = fixture.window.findChild<QLabel *>("desktopRefreshFlash");
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    auto *animation = page->findChild<QTimeLine *>("pageTurn");
    QVERIFY(picker && picker->isVisible() && flash && animation && effect);
    QCOMPARE(picker->count(), 3);
    QCOMPARE(picker->currentText(), QString("No Simulation"));
    QVERIFY(flash->isHidden());
    QVERIFY(flash->testAttribute(Qt::WA_TransparentForMouseEvents));
    const auto frame = [flash] { return flash->pixmap().toImage(); };
    const auto settled = [effect] { return effect->state() == QAbstractAnimation::Stopped; };
    const auto finish = [effect] {
        effect->resume();
        effect->setCurrentTime(effect->duration());
    };
    const auto beginStep = [effect](int time) {
        effect->pause();
        effect->setCurrentTime(time);
    };
    QVERIFY(fixture.turnPage(1));
    QVERIFY(flash->isHidden());
    QTRY_COMPARE(animation->state(), QTimeLine::NotRunning);
    picker->setCurrentIndex(1);
    QCOMPARE(picker->currentText(), QString("Fake Kaleido"));
    QTRY_VERIFY(flash->isVisible());
    // Submit the profile's own repaint and its queued capture before comparing
    // the retained frame with the cleanup that the next page turn requests.
    flash->parentWidget()->repaint();
    QCoreApplication::processEvents();
    QTRY_VERIFY(settled());
    const auto old = frame();
    QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 750);
    QCOMPARE(animation->state(), QTimeLine::NotRunning);
    beginStep(50);
    QVERIFY(frame() == old);
    effect->setCurrentTime(225);
    auto inverted = old;
    inverted.invertPixels();
    QVERIFY(frame() == inverted);
    const auto captures = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    if (!captures.isEmpty())
        QVERIFY(fixture.window.grab().save(captures + "/desktop-eink-full-refresh.png"));
    effect->setCurrentTime(425);
    auto paper = old;
    paper.fill(Qt::white);
    QVERIFY(frame() == paper);
    effect->setCurrentTime(500);
    const auto cleaned = frame();
    QVERIFY(cleaned != old && cleaned != paper && cleaned != inverted);
    finish();
    QTRY_VERIFY(settled());
    QVERIFY(flash->isVisible());
    QVERIFY(frame() == cleaned);

    // The inversion stays in the prepared damage even when Qt also repaints the viewport.
    // The simulator must get the page from the reader even without a widget name.
    const auto pageName = page->objectName();
    page->setObjectName(QString());
    const auto beforeStrong = frame();
    page->preparedFrom = page->image.cacheKey();
    page->preparedDamage = QRect(70, 108, 140, 70);
    page->refreshContent(true, false, PageTurnRefreshStrength::Strong, true);
    flash->parentWidget()->update();
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 300);
    beginStep(90);
    const auto changed = render::imageDamage(beforeStrong, frame());
    QVERIFY(!changed.isEmpty());
    QVERIFY(!changed.contains(QPoint(1, 1)));
    QVERIFY(changed.width() < frame().width() / 2);
    finish();
    QTRY_VERIFY(settled());
    QVERIFY(frame() == beforeStrong);
    QVERIFY(page->pendingStrongPageTurnDamage().isEmpty());
    page->setObjectName(pageName);

    auto *reader = fixture.window.readerWindow();
    const auto beforeDrag = frame();
    kobalt::platform::setAnnotationDragging(reader, true);
    page->annotate({ QRect(90, 120, 90, 35) }, {}, {});
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 200);
    beginStep(25);
    QVERIFY(frame() == beforeDrag);
    finish();
    QTRY_VERIFY(settled());
    const auto direct = render::imageDamage(beforeDrag, frame());
    QVERIFY(!direct.isEmpty() && direct.width() < frame().width() / 2);
    const auto threshold = frame();
    for (int y = direct.top(); y <= direct.bottom(); ++y) {
        for (int x = direct.left(); x <= direct.right(); ++x) {
            const auto pixel = threshold.pixel(x, y);
            QVERIFY(pixel == qRgb(0, 0, 0) || pixel == qRgb(255, 255, 255));
        }
    }
    QVERIFY(frame() == threshold);
    kobalt::platform::setAnnotationDragging(reader, false);
    page->annotate({}, {}, {});
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 350);
    QTRY_VERIFY(settled());
    QVERIFY(frame() == beforeDrag);

    const auto revealControls = [&] {
        const auto before = frame();
        QTRY_VERIFY(!settled());
        QCOMPARE(effect->duration(), 240);
        beginStep(150);
        QVERIFY(frame() == before);
        finish();
        QTRY_VERIFY(settled());
        QVERIFY(frame() != before);
    };
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    revealControls();
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    revealControls();
    QVERIFY(fixture.press("contentsClose"));
    QTRY_VERIFY(!fixture.visible("contents"));
    QTRY_VERIFY(!settled());
    QTRY_VERIFY(settled());

    QVERIFY(fixture.press("readingMenuSettings"));
    if (!fixture.visible("settingsScreenRefresh"))
        QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(revealSettingsOption(fixture, "settingsScreenRefresh"));
    QVERIFY(fixture.press("settingsScreenRefresh"));
    QVERIFY(fixture.press("refresh_manual"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(settled());
    QVERIFY(fixture.turnPage(1));
    QTRY_COMPARE(animation->state(), QTimeLine::Running);
    QCOMPARE(animation->easingCurve().type(), QEasingCurve::Linear);
    const auto sweepPage = fixture.state().value("page").toInt();
    // A center tap opens the menu only after the last band has finished.
    QVERIFY(fixture.press("readingPage"));
    QCOMPARE(animation->state(), QTimeLine::Running);
    QCOMPARE(fixture.state().value("page").toInt(), sweepPage);
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QTRY_COMPARE(animation->state(), QTimeLine::NotRunning);
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    revealControls();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    // Closing the menu requests a cleanup. Let Qt submit it before checking
    // the ordinary page waveform on its own.
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 750);
    QTRY_VERIFY(settled());

    // A colour update skips the sweep without requesting a cleanup flash.
    const auto beforeText = frame();
    page->image.setText("kobalt.animation_text_only", "false");
    page->image.setText("kobalt.colour_regions", "[[24,24,40,40]]");
    {
        QPainter colour(&page->image);
        colour.fillRect(QRect(24, 24, 40, 40), Qt::red);
    }
    page->animationDirection = 1;
    page->refreshContent(true, true, PageTurnRefreshStrength::Standard, true);
    QCOMPARE(animation->state(), QTimeLine::NotRunning);
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 350);
    beginStep(275);
    QVERIFY(frame() == beforeText);
    finish();
    QTRY_VERIFY(settled());
    QVERIFY(frame() != beforeText);

    picker->setCurrentIndex(2);
    QCOMPARE(picker->currentText(), QString("Fake Carta 1300"));
    kobalt::platform::setAnnotationDragging(reader, true);
    page->annotate({ QRect(90, 120, 90, 35) }, {}, {});
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 140);
    kobalt::platform::setAnnotationDragging(reader, false);
    page->annotate({}, {}, {});
    QTRY_VERIFY(settled());

    const auto previous = page->image;
    page->image.fill(Qt::red);
    page->refreshContent(true, true, PageTurnRefreshStrength::Standard, true, false);
    QTRY_VERIFY(!settled());
    QCOMPARE(effect->duration(), 260);
    QTRY_VERIFY(settled());
    const auto previewPixel = [&] {
        const auto pixmap = fixture.window.grab();
        const auto center = flash->mapTo(&fixture.window, flash->rect().center());
        return pixmap.toImage().pixelColor(center * pixmap.devicePixelRatio());
    };
    const auto gray = previewPixel();
    QCOMPARE(gray.red(), gray.green());
    QCOMPARE(gray.green(), gray.blue());
    picker->setCurrentIndex(0);
    QVERIFY(flash->isHidden());
    QCOMPARE(previewPixel(), QColor(Qt::red));
    page->image = previous;
    page->refreshContent(false, true);
    QVERIFY(fixture.turnPage(1));
    QVERIFY(settled());

    // The white flash at 425 ms asks the reader for its current theme.
    // Closing before that step must retire the animation with the reader.
    QTRY_COMPARE(animation->state(), QTimeLine::NotRunning);
    picker->setCurrentIndex(1);
    QTRY_VERIFY(flash->isVisible());
    flash->parentWidget()->repaint();
    QCoreApplication::processEvents();
    QTRY_VERIFY(settled());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    revealControls();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QTRY_VERIFY(!settled() && effect->duration() == 750);
    beginStep(225);
    reader->close();
    QTRY_VERIFY(fixture.window.idle());
    QVERIFY(settled());
    QVERIFY(flash->isHidden());
}

// Reset requires confirmation, drains an open book, and removes only the active profile.
void DesktopTests::desktopProfileReset()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString parent = QFileInfo(temporary.path()).canonicalFilePath();
    const QString root = parent + "/Kobalt";
    const storage::Paths paths{ root + "/config" };
    const QString outside = parent + "/book.epub";
    QVERIFY(QFile::copy(book, outside));
    QVERIFY(QDir().mkpath(root + "/fonts"));
    QVERIFY(QFile::link(outside, root + "/fonts/external-link"));
    {
        desktop::Window window(paths, fixtureFonts(), fixturePlaceholder());
        window.show();
        const QJsonObject marker{ { "reset_marker", true } };
        QVERIFY(storage::writeJson(paths.preferences(), marker));
        auto *reset = window.findChild<QAction *>("desktopResetProfile");
        QVERIFY(reset && reset->shortcut().isEmpty());
        QVERIFY(qobject_cast<QMenu *>(reset->parent()));
        QSignalSpy confirmed(&window, &desktop::Window::profileResetConfirmed);
        const auto choose = [&window, reset](bool accept) {
            QTimer::singleShot(0, &window, [accept] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                QCOMPARE(box->defaultButton(), box->button(QMessageBox::Cancel));
                if (!accept) {
                    box->reject();
                    return;
                }
                for (auto *button : box->buttons()) {
                    if (box->buttonRole(button) == QMessageBox::DestructiveRole) {
                        button->click();
                        return;
                    }
                }
                box->reject();
                QFAIL("Reset confirmation is missing");
            });
            reset->trigger();
        };
        choose(false);
        QCOMPARE(confirmed.count(), 0);
        QCOMPARE(storage::readJson(paths.preferences()), marker);
        QSignalSpy opened(&window, &desktop::Window::bookOpened);
        window.openBook(outside);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        choose(true);
        QTRY_COMPARE_WITH_TIMEOUT(confirmed.count(), 1, 30000);
        QVERIFY(window.idle());
    }
    QVERIFY(QFileInfo::exists(paths.database()));
    QCOMPARE(desktop::removeDesktopProfile(root), QString());
    QVERIFY(!QFileInfo::exists(root));
    QVERIFY(QFileInfo::exists(outside));
    desktop::Window fresh(paths, fixtureFonts(), fixturePlaceholder());
    QVERIFY(QFileInfo::exists(paths.database()));
    QVERIFY(!storage::readJson(paths.preferences()).contains("reset_marker"));
    QVERIFY(!QFileInfo::exists(root + "/fonts/external-link"));
}

// Checks the desktop preview controls: resolution and rotation keep the position, and the return divider at each gap.
void DesktopTests::desktopControls()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *resolution = fixture.window.findChild<QComboBox *>("desktopResolutionPicker");
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    auto *toolbar = fixture.window.findChild<QAction *>("desktopShowToolbar");
    QVERIFY(resolution && rotate && toolbar);
    auto *dpiMenu = fixture.window.findChild<QMenu *>("desktopResolutionMenu");
    QVERIFY(dpiMenu);
    QCOMPARE(dpiMenu->actions().size(), resolution->count());
    const auto original = fixture.state();
    for (int index : { 0, 2, 1 }) {
        if (index == 0)
            dpiMenu->actions().at(index)->trigger();
        else
            resolution->setCurrentIndex(index);
        QCOMPARE(resolution->currentIndex(), index);
        for (auto *action : dpiMenu->actions())
            QCOMPARE(action->isChecked(), action->data().toInt() == index);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QCOMPARE(fixture.state().value("position"), original.value("position"));
        QCOMPARE(fixture.state().value("pages"), original.value("pages"));
    }
    const auto portrait = fixture.window.readerWindow()->size();
    rotate->trigger();
    QTRY_COMPARE(fixture.window.readerWindow()->size(), portrait.transposed());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(opened.count(), 1); // Reflow reuses the open publication.
    rotate->trigger();
    QTRY_COMPARE(fixture.window.readerWindow()->size(), portrait);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position"), original.value("position"));
    toolbar->trigger();
    QTRY_VERIFY(!fixture.window.findChild<QWidget *>("desktopPreviewToolbar")->isVisible());
    toolbar->trigger();
    QTRY_VERIFY(fixture.window.findChild<QWidget *>("desktopPreviewToolbar")->isVisible());
    auto *screen = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    auto *deviceMenu = fixture.window.findChild<QMenu *>("desktopDeviceMenu");
    QVERIFY(screen && deviceMenu);
    QCOMPARE(deviceMenu->actions().size(), screen->count());
    QVERIFY(fixture.buildAppearance());
    for (int preset : { 3, 1 }) {
        if (preset == 3)
            deviceMenu->actions().at(preset)->trigger();
        else
            screen->setCurrentIndex(preset);
        QCOMPARE(screen->currentIndex(), preset);
        for (auto *action : deviceMenu->actions())
            QCOMPARE(action->isChecked(), action->data().toInt() == preset);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        auto *phoneCard = fixture.widget("headerFooterPreset_phone");
        QVERIFY(phoneCard);
        QCOMPARE(!phoneCard->isHidden(), preset == 3);
        QCOMPARE(fixture.state().value("header_footer_preset").toString(),
                 preset == 3 ? QString("phone") : QString("default"));
        QCOMPARE(opened.count(), 1);
    }
    screen->setCurrentIndex(2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const int page = fixture.state().value("page").toInt();
    auto *next = fixture.window.findChild<QPushButton *>("desktopDeviceNext");
    QVERIFY(next && next->isVisible());
    QTest::mouseClick(next, Qt::LeftButton);
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("page").toInt() > page);
    auto *previous = fixture.window.findChild<QPushButton *>("desktopDevicePrevious");
    QVERIFY(previous);
    test::skipPageTurnWindow();
    QTest::mouseClick(previous, Qt::LeftButton);
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("page").toInt() == page);
    // A host without switching draws the return divider only when the gap
    // reaches a full cell. With Recent books beside Back it always draws one.
    fixture.window.readerWindow()->openRecentBook = {};
    screen->setCurrentIndex(0);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    auto *reader = fixture.window.readerWindow();
    auto *back = reader->findChild<QPushButton *>("readingMenuReturn");
    QVERIFY(back && back->isVisible());
    QList<QPushButton *> actions;
    int actionWidth = 0;
    for (auto *button :
         back->parentWidget()->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly))
        if (button != back && button->isVisible() && button->y() == back->y()) {
            actions.append(button);
            actionWidth += button->width();
        }
    QVERIFY(!actions.isEmpty());
    const int cell = actions.first()->width();
    for (int gap : { cell + 1, cell - 1, cell }) {
        reader->resize(back->sizeHint().width() + actionWidth + gap, reader->height());
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        int first = reader->width();
        for (auto *button : actions)
            first = qMin(first, button->x());
        QCOMPARE(first - back->geometry().right() - 1, gap);
        const auto image = back->grab().toImage();
        QCOMPARE(image.pixelColor(image.width() - 1, 5),
                 back->palette().color(gap >= cell ? QPalette::Mid : QPalette::Window));
    }
}
