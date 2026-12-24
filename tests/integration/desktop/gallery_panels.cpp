#include "ui/controls/text.h"
#include "app/reader/window/save_error_view.h"
#include "app/reader/window/opening.h"
#include "app/messages/recovery_message.h"
#include "ui/controls/buttons/button.h"
#include "ui/dialogs/modal_overlay.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::widgetKeyboard_data()
{
    screenshotVariants();
}

void ScreenshotTests::widgetKeyboard()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const QLocale originalLocale;
    const auto restoreLocale =
            qScopeGuard([originalLocale] { QLocale::setDefault(originalLocale); });
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    Fixture fixture(dark, false, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible() && view->width() > 600);
    view->findChild<QPushButton *>("librarySearch")->click();
    auto *editor = view->findChild<QLineEdit *>("librarySearchQuery");
    QVERIFY(editor && editor->isVisible());
    auto *keyboard = view->findChild<QWidget *>("widgetKeyboard");
    QVERIFY(keyboard && keyboard->isVisible());
    auto *characterKey = keyboard->findChild<QPushButton *>("widgetKey1_0");
    QVERIFY(characterKey);
    QCOMPARE(characterKey->font().family(), ui::interfaceFont().family());
    QCOMPARE(characterKey->font().pixelSize(), ui::px(48));
    auto *shift = keyboard->findChild<QPushButton *>("widgetKeyboardShift");
    QVERIFY(shift);
    // A short screen settles the keyboard after the results above it reflow.
    QSize settled;
    QTRY_VERIFY(std::exchange(settled, shift->size()) == shift->size());
    const auto original = shift->grab().toImage();
    view->setDark(!dark);
    const auto inverted = shift->grab().toImage();
    QCOMPARE(inverted.pixelColor(5, 5), ui::themeColors(!dark).paper);
    QVERIFY(inverted != original);
    int ink = 0;
    for (int y = inverted.height() / 4; y < 3 * inverted.height() / 4; ++y)
        for (int x = inverted.width() / 4; x < 3 * inverted.width() / 4; ++x)
            if (inverted.pixelColor(x, y) == ui::themeColors(!dark).ink)
                ++ink;
    QVERIFY(ink > 4);
    view->setDark(dark);
    QCOMPARE(shift->grab().toImage(), original);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark)) + "-widget-keyboard";
    QVERIFY(capture(fixture, name));
    shift->click();
    QVERIFY(capture(fixture, name + "-shift"));
    shift->click();
    QVERIFY(capture(fixture, name + "-caps-lock"));
    shift->click();
    {
        const QSize expected = librarySize(preset);
        QCOMPARE(view->size(), expected);
        QVERIFY(capture(fixture, name + "-300ppi", view));
        const QImage native(captureDirectory + '/' + name + "-300ppi.png");
        QCOMPARE(native.size(), screenshotSize(preset));
        QCOMPARE(native.dotsPerMeterX(), qRound(300 / 0.0254));
        QCOMPARE(native.dotsPerMeterY(), qRound(300 / 0.0254));
        const auto family = ui::chromeFont().family();
        QMap<QPushButton *, ui::Look> originalLooks;
        const auto keyLook = [](const QString &face) {
            return ui::Look().typeface(ui::Face::Named, face).size(ui::px(48)).rounded(ui::px(12));
        };
        for (auto *key : keyboard->findChildren<QPushButton *>()) {
            if (!key->isVisible() || !key->property("keyboard.character").isValid())
                continue;
            originalLooks[key] = ui::ownLook(key);
            ui::setLook(key, keyLook(family));
            QCOMPARE(key->font().family(), family);
        }
        QVERIFY(capture(fixture, name + "-mono-300ppi", view));
        const int libron = QFontDatabase::addApplicationFont(
                assets->file(QStringLiteral("fonts/ebook-core/Libron-Regular.ttf")));
        QVERIFY(libron >= 0);
        const auto removeLibron =
                qScopeGuard([libron] { QFontDatabase::removeApplicationFont(libron); });
        for (auto it = originalLooks.begin(); it != originalLooks.end(); ++it) {
            ui::setLook(it.key(), keyLook(QStringLiteral("Libron")));
            QCOMPARE(QFontInfo(it.key()->font()).family(), QString("Libron"));
        }
        QVERIFY(capture(fixture, name + "-libron-300ppi", view));
        for (auto it = originalLooks.begin(); it != originalLooks.end(); ++it)
            ui::setLook(it.key(), it.value());
    }
    auto *letter = view->findChild<QPushButton *>("widgetKey2_0");
    QVERIFY(letter);
    QTest::mousePress(letter, Qt::LeftButton);
    QTRY_VERIFY(view->findChild<QWidget *>("widgetKeyboardAccents"));
    QTest::mouseRelease(letter, Qt::LeftButton);
    QVERIFY(capture(fixture, name + "-accents"));
    auto *symbols = view->findChild<QPushButton *>("widgetKeyboardSymbols");
    QVERIFY(symbols);
    symbols->click();
    QVERIFY(capture(fixture, name + "-symbols"));
    const auto submitText = keyboard->findChild<QPushButton *>("widgetKeyboardDone")->text();
    keyboard->hide();
    for (const auto &locale : { QStringLiteral("de_DE"), QStringLiteral("fr_FR") }) {
        QLocale::setDefault(QLocale(locale));
        auto regional = ui::makeWidgetKeyboard(view, editor);
        regional->setSubmitText(submitText);
        QVERIFY(regional->show());
        QVERIFY(capture(fixture, name + (locale == "de_DE" ? "-qwertz" : "-azerty")));
    }
}

void ScreenshotTests::lightDarkModeShortcut_data()
{
    screenshotVariants();
}

void ScreenshotTests::lightDarkModeShortcut()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(dark, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    if (!fixture.visible("settingsDisplayOptions"))
        QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLight"));
    QTRY_VERIFY(fixture.visible("lightDarkMode"));
    QCoreApplication::processEvents();
    auto *panel = fixture.widget("lightPanel");
    QVERIFY(fixture.window.readerWindow()->rect().contains(panel->geometry()));
    const auto *navigation = fixture.widget("navigationLight");
    QVERIFY(panel->geometry().bottom()
            < navigation->mapTo(fixture.window.readerWindow(), QPoint()).y());
    auto *toolbarAction = fixture.widget("readingMenuSettings");
    QVERIFY(panel->geometry().top()
            >= toolbarAction
                       ->mapTo(fixture.window.readerWindow(), QPoint(0, toolbarAction->height()))
                       .y());
    const auto *automatic = fixture.widget("automaticWarmth");
    const auto *darkToggle = fixture.widget("lightDarkMode");
    QVERIFY(darkToggle->mapTo(panel, QPoint()).y()
            >= automatic->mapTo(panel, QPoint(0, automatic->height())).y());
    for (const auto *control : { "brightness", "warmth", "automaticWarmth", "lightDarkMode" }) {
        auto *widget = fixture.widget(control);
        QVERIFY(widget->isVisible());
        QVERIFY2(widget->visibleRegion().boundingRect().contains(widget->rect()), control);
        QVERIFY2(widget->height() >= widget->heightForWidth(widget->width()),
                 qPrintable(QString("%1: height %2, needs %3")
                                    .arg(control)
                                    .arg(widget->height())
                                    .arg(widget->heightForWidth(widget->width()))));
    }
    QVERIFY(capture(fixture, name + "-light-dark-mode"));
    QVERIFY(fixture.press("navigationLight"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsDisableWarmthSwipes"));
    QVERIFY(fixture.press("settingsDisableWarmthSwipes"));
    QVERIFY(capture(fixture, name + "-settings-disable-warmth-swipes"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLight"));
    QTRY_VERIFY(fixture.visible("lightPanel"));
    QVERIFY(fixture.visible("warmth"));
    QVERIFY(capture(fixture, name + "-light-brightness-swipe-only"));
}

void ScreenshotTests::lightGestureFeedback_data()
{
    screenshotVariants();
}

void ScreenshotTests::lightGestureFeedback()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(dark, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsLightGestureFeedback"));
    QVERIFY(capture(fixture, name + "-settings-light-feedback"));
    QVERIFY(fixture.press("settingsLightGestureFeedback"));
    QVERIFY(capture(fixture, name + "-settings-light-feedback-hidden"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page->lightStarted(false));
    page->lightChanged(.2);
    QVERIFY(!fixture.visible("brightnessNotice"));
    QVERIFY(capture(fixture, name + "-light-feedback-hidden"));
    page->lightFinished(true);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsLightGestureFeedback"));
    QVERIFY(fixture.press("settingsLightGestureFeedback"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    for (bool warmth : { false, true }) {
        QVERIFY(page->lightStarted(warmth));
        page->lightChanged(.2);
        QTRY_VERIFY(fixture.visible("brightnessNotice"));
        QVERIFY(capture(
                fixture,
                name + (warmth ? "-warmth-gesture-feedback" : "-brightness-gesture-feedback")));
        page->lightFinished(false);
    }
}

void ScreenshotTests::dictionarySettings_data()
{
    screenshotVariants();
}

void ScreenshotTests::dictionarySettings()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDictionaries"));
    auto *dictionaries = dynamic_cast<reader::DictionariesPage *>(fixture.widget("dictionaries"));
    QVERIFY(dictionaries);
    dictionaries->setStorage({}, 32000000000LL);
    QTRY_VERIFY(fixture.visible("dictionaryRow0"));
    QCoreApplication::processEvents();
    QVERIFY(capture(fixture, name + "-dictionaries"));
    for (auto *label :
         dictionaries->findChildren<QLabel *>(QRegularExpression("^dictionaryName[0-9]+$"))) {
        if (!label->isVisible())
            continue;
        QVERIFY2(label->height() >= ui::wrappedInterfaceTextHeight(label->text(), label->font(),
                                                                   label->width()),
                 qPrintable(label->text()));
        QVERIFY(label->parentWidget()->rect().contains(label->geometry()));
        auto metadataName = label->objectName();
        metadataName.replace("Name", "Metadata");
        auto *metadata = label->parentWidget()->findChild<QLabel *>(metadataName);
        QVERIFY(metadata);
        QVERIFY(metadata->y() > label->geometry().bottom());
        QVERIFY(metadata->y() - label->geometry().bottom() <= ui::px(8));
        const int groupHeight = metadata->geometry().bottom() + 1 - label->y();
        QCOMPARE(label->y(), (label->parentWidget()->height() - groupHeight) / 2);
        auto *action = label->parentWidget()
                               ->findChildren<QPushButton *>(
                                       QRegularExpression("^dictionaryAction[0-9]+$"))
                               .value(0);
        QVERIFY(action);
        QVERIFY2(label->geometry().right() < action->geometry().left(),
                 qPrintable(QString("%1: label right %2, action left %3, row width %4")
                                    .arg(label->text())
                                    .arg(label->geometry().right())
                                    .arg(action->geometry().left())
                                    .arg(label->parentWidget()->width())));
        QVERIFY(action->width() >= ui::px(60) && action->height() >= ui::px(60));
    }
    auto *downloadRow = fixture.widget("dictionaryRow0");
    QVERIFY(downloadRow);
    const auto id = downloadRow->property("dictionary_id").toString();
    dictionaries->setTransfer({ id, 2000000, 3500000 });
    dictionaries->setState({}, true, {});
    QCoreApplication::processEvents();
    QVERIFY(capture(fixture, name + "-dictionary-downloading"));
    auto *stopButton = dynamic_cast<ui::Button *>(fixture.widget("dictionaryAction0"));
    QVERIFY(stopButton);
    QVERIFY2(!stopButton->icon().isNull(),
             "Transfer progress must reserve an icon slot beside Stop");
    QVERIFY(ui::interfaceTextWidth(stopButton->text(), stopButton->font())
                    + stopButton->iconSize().width() + ui::px(12)
            <= stopButton->width());
    dictionaries->setTransfer({ id, 1, 3, DictionaryTransfer::Extracting });
    QCoreApplication::processEvents();
    QVERIFY(capture(fixture, name + "-dictionary-extracting"));
    dictionaries->setTransfer({ id, 3, 4, DictionaryTransfer::Indexing });
    QCoreApplication::processEvents();
    QVERIFY(capture(fixture, name + "-dictionary-indexing"));
    dictionaries->setTransfer({});
    dictionaries->setState({}, false, {});
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(!fixture.visible("settingsDictionaryFontSize"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFontSize"));
    QVERIFY(capture(fixture, name + "-dictionary-ui"));
    QVERIFY(fixture.press("settingsDictionaryFontSize"));
    QTRY_VERIFY(fixture.visible("settingsDictionaryFontSizePopup"));
    QVERIFY(capture(fixture, name + "-dictionary-font-sizes"));
    QTest::keyClick(fixture.widget("settingsDictionaryFontSizePopup"), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("settingsDictionaryFontSizePopup"));
    QVERIFY(revealSettingsOption(fixture, "settingsThemingTextSize"));
    QVERIFY(capture(fixture, name + "-text-size-row"));
    QVERIFY(fixture.press("settingsThemingTextSize"));
    QTRY_VERIFY(fixture.visible("uiTextSizeDialog"));
    QVERIFY(capture(fixture, name + "-text-size-dialog"));
    QVERIFY(fixture.press("uiTextSizeCancel"));
    QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
    QVERIFY(revealSettingsOption(fixture, "settingsSofterDividers"));
    QVERIFY(fixture.press("settingsSofterDividers"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(revealSettingsOption(fixture, "settingsSofterDividers"));
    QVERIFY(capture(fixture, name + "-softer-dividers"));
}

void ScreenshotTests::loadingScreens_data()
{
    screenshotVariants();
}

void ScreenshotTests::loadingScreens()
{
    QVERIFY2(captureBook.isEmpty(), "A previous gallery case left its book metadata behind");
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = fixture.window.readerWindow();
    QFile source(book);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const auto metadata = library::readBookMetadata(source);
    QVERIFY(!metadata.cover.isNull());
    auto opening =
            createEmbeddedOpening(reader, desktop::readerHostServices().display.presentation);
    opening->setCover(metadata.cover);
    auto *view = opening->window();
    view->setGeometry(reader->rect());
    view->show();
    view->raise();
    QVERIFY(!view->findChild<QLabel *>("openingBrand")->isVisible());
    auto *progress = view->findChild<QProgressBar *>("openingProgress");
    progress->setValue(45);
    if (phonePreset(preset)) {
        auto *label = view->findChild<QLabel *>("openingLabel");
        QVERIFY(label->font().pixelSize() >= int(ui::px(32)));
        QVERIFY(label->height() >= ui::interfaceLineHeight(label->font()));
    }
    QVERIFY(capture(fixture, name + "-loading-cover", view));
    auto *hint = view->findChild<QLabel *>("openingHint");
    opening->setReopening();
    QCOMPARE(hint->text(), QLocale().toUpper(strings::get("opening.reopening")));
    QVERIFY(capture(fixture, name + "-loading-cover-reopening", view));
    QTRY_COMPARE_WITH_TIMEOUT(hint->text(),
                              QLocale().toUpper(strings::get("opening.may_take_a_while")), 5000);
    if (phonePreset(preset))
        QVERIFY(hint->font().pixelSize() >= int(ui::px(22)));
    QVERIFY(capture(fixture, name + "-loading-cover-slow", view));
    view->hide();
    auto handoff =
            createEmbeddedOpening(reader, desktop::readerHostServices().display.presentation);
    handoff->window()->setGeometry(reader->rect());
    handoff->setCover(metadata.cover);
    handoff->showFallback(OpeningFallback::Protected);
    handoff->window()->show();
    handoff->window()->raise();
    QVERIFY(capture(fixture, name + "-loading-handoff-cover", handoff->window()));
    handoff.reset();
    auto baseline =
            createEmbeddedOpening(reader, desktop::readerHostServices().display.presentation);
    baseline->window()->setGeometry(reader->rect());
    baseline->setCover({});
    baseline->setProgress(45);
    baseline->window()->show();
    baseline->window()->raise();
    QVERIFY(baseline->window()->findChild<QLabel *>("openingBrand")->isVisible());
    QVERIFY(capture(fixture, name + "-loading-no-cover", baseline->window()));
    baseline.reset();
    auto logo =
            createOpeningSurface(reader, dark, desktop::readerHostServices().display.presentation);
    logo->window()->setGeometry(reader->rect());
    logo->window()->show();
    logo->window()->raise();
    QVERIFY(capture(fixture, name + "-loading-logo-splash", logo->window()));
    logo->prepareControls({ { "dark_mode", dark } }, OpeningControls::Slow);
    logo->setProgress(45);
    for (const auto *name : { "openingLabel", "openingHint" }) {
        auto *text = logo->window()->findChild<QLabel *>(name);
        QVERIFY(ui::interfaceTextWidth(text->text(), text->font()) <= text->width());
    }
    QVERIFY(capture(fixture, name + "-loading-slow", logo->window()));
    logo.reset();
    auto splash = createEmbeddedOpening(reader, desktop::readerHostServices().display.presentation);
    splash->window()->setGeometry(reader->rect());
    splash->setProgress(45);
    splash->window()->show();
    splash->window()->raise();
    QVERIFY(splash->window()->findChild<QLabel *>("openingBrand")->isVisible());
    QVERIFY(capture(fixture, name + "-loading-splash", splash->window()));
    splash->setReopening();
    QVERIFY(capture(fixture, name + "-loading-splash-reopening", splash->window()));
    splash.reset();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsHideOpeningCover"));
    QVERIFY(fixture.press("settingsHideOpeningCover"));
    QVERIFY(capture(fixture, name + "-settings-opening-cover-logo"));
}

void ScreenshotTests::savedDataProblems_data()
{
    screenshotVariants();
}

// Damaged saved data, in the Library, while a book opens and in the reader,
// and a book whose file is gone.
void ScreenshotTests::savedDataProblems()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const auto name = screenshotVariant(preset, dark);
    using Problem = storage::ProfileRecovery::Problem;
    {
        // The Library is empty: its books are in the same database.
        Fixture fixture(dark);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        auto *start = fixture.window.findChild<shell::StartScreen *>();
        auto *view = start->library();
        auto *canvas = start->libraryCanvas();
        QTRY_VERIFY(view->isVisible()
                    && view->geometry().bottomRight() + QPoint(1, 1)
                            == canvas->sceneRect().bottomRight().toPoint()
                    && view->width() > 600);
        QTRY_VERIFY_WITH_TIMEOUT(!view->isScanning(), 10000);
        const auto title = strings::get("opening.storage_failed");
        view->showChoice(title, profileProblemMessage(Problem::Damaged),
                         strings::get("recovery.start_fresh"), [] { });
        QTRY_VERIFY(view->findChild<QPushButton *>("libraryChoiceConfirm")->isVisible());
        QVERIFY(capture(fixture, name + "-library-database-damaged"));
        QVERIFY(view->dismiss());
        for (const auto problem : { Problem::Space, Problem::Storage }) {
            view->showNotice(title, profileProblemMessage(problem));
            QTRY_VERIFY(view->findChild<QPushButton *>("libraryNoticeOk")->isVisible());
            QVERIFY(capture(fixture,
                            name
                                    + (problem == Problem::Space ? "-library-database-space"
                                                                 : "-library-storage-failed")));
            QVERIFY(view->dismiss());
        }
    }
    for (const bool imported : { false, true }) {
        storage::ProfileRecovery recovery;
        recovery.database = imported;
        recovery.importFailed = !imported;
        Fixture fixture(dark, false, true);
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        const auto copy = fixture.directory.filePath("Songbook.epub");
        QVERIFY(QFile::copy(book, copy));
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(copy);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        auto *reader = fixture.window.readerWindow();
        QTRY_VERIFY(reader->readyForPresentation());
        QVERIFY(reader->showNotice(profileRecoveryNotice(recovery, "Kobalt/backups")));
        QTRY_VERIFY(fixture.visible("recoveryNotice"));
        QVERIFY(capture(fixture, name + (imported ? "-saved-data-reset" : "-import-incomplete")));
        if (!imported)
            continue;
        for (const auto &state : { qMakePair(OpeningFallback::Damaged, "-loading-database-damaged"),
                                   qMakePair(OpeningFallback::Space, "-loading-database-space") }) {
            const auto opening = createEmbeddedOpening(
                    reader, desktop::readerHostServices().display.presentation);
            opening->window()->setGeometry(reader->rect());
            opening->showFallback(state.first);
            opening->window()->show();
            opening->window()->raise();
            QVERIFY(capture(fixture, name + state.second, opening->window()));
        }
        // The book was opened on its own. Without its file it stays, with a label.
        QVERIFY(QFile::remove(copy));
        QVERIFY(fixture.press("recoveryNoticeConfirm"));
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuReturn"));
        auto *view = fixture.window.findChild<shell::StartScreen *>()->library();
        QTRY_VERIFY(!fixture.window.readerWindow() && view->isVisible());
        view->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!view->isScanning(), 10000);
        QVERIFY(capture(fixture, name + "-library-unavailable-grid"));
        view->findChild<QAbstractButton *>("libraryViewList")->click();
        QVERIFY(capture(fixture, name + "-library-unavailable-list"));
    }
}

void ScreenshotTests::saving_data()
{
    screenshotVariants();
}

void ScreenshotTests::saving()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.integrations.nickelSyncing = [] { return true; };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    QTRY_VERIFY(reader->readyForPresentation());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.visible("exitWaitForSync"));
    QVERIFY(!fixture.visible("bottomNavigation"));
    QVERIFY(!fixture.visible("pageScrubber"));
    QVERIFY(capture(fixture, name + "-exit-during-sync"));
    QVERIFY(fixture.press("exitWaitForSync"));
    QVERIFY(fixture.visible("exitLocalOnly"));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!fixture.visible("exitLocalOnly"));
    for (bool retried : { false, true }) {
        using Quit = SaveErrorOptions::Quit;
        const SaveErrorOptions options{ SaveErrorOptions::Cause::Failed,
                                        retried ? Quit::Discard : Quit::Unavailable };
        auto failure = std::make_unique<SaveErrorView>(reader, QString(), options);
        failure->setGeometry(reader->rect());
        failure->show();
        failure->raise();
        QCOMPARE(failure->quitButton() != nullptr, retried);
        if (retried)
            QVERIFY(failure->quitButton()->height() >= failure->secondaryButton()->height());
        QVERIFY(failure->card()->height() < reader->height());
        QVERIFY(capture(fixture, name + (retried ? "-save-retry-failed" : "-save-failed")));
    }
    SaveErrorView wakeFailure(reader);
    wakeFailure.setGeometry(reader->rect());
    wakeFailure.show();
    wakeFailure.raise();
    QVERIFY(wakeFailure.card()->height() < reader->height());
    QVERIFY(capture(fixture, name + "-sleep-save-failed"));
}

void ScreenshotTests::finish_data()
{
    screenshotVariants();
}

void ScreenshotTests::finish()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotDevice(preset) + ('-' + screenshotTheme(dark));
    const auto files = test::publisherPackage(
            "en", "Finish confirmation",
            { { "text.xhtml",
                test::publisherHtml(
                        "<h1>The end</h1><p>A short book for the finish confirmation.</p>") } },
            "<itemref idref=\"text.xhtml\"/>");
    QVERIFY(writeBook(fixture.directory.path(), "finish.epub", files));
    captureBook = { { "title", "Finish confirmation" }, { "fixture", "offline single-page EPUB" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/finish.epub");
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("pages").toInt(), 1);
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY(fixture.visible("finishBook"));
    auto *option = fixture.window.readerWindow()->findChild<QCheckBox *>("suppressFinishPrompt");
    QVERIFY(option && option->isVisible() && !option->isChecked());
    const auto *dialog = static_cast<ui::ModalOverlay *>(
            fixture.window.readerWindow()->findChild<QWidget *>("finishBook"));
    QVERIFY(dialog && dialog->card()->rect().contains(option->geometry()));
    QVERIFY(capture(fixture, name + "-finish-book"));
    QCOMPARE(option->height(), int(ui::metrics::chrome::actionHeight));
    const auto *primary = dialog->findChild<QPushButton *>("markFinished");
    const auto *secondary = dialog->findChild<QPushButton *>("stillReading");
    QCOMPARE(option->height(), primary->height());
    QCOMPARE(option->height(), secondary->height());
    QCOMPARE(secondary->geometry().bottom(), dialog->card()->height() - 3);
    const auto frame = dialog->card()->grab().toImage();
    QCOMPARE(frame.pixelColor(option->x() + 10, option->y()), ui::dividerColor(option));
    if (primary->y() == secondary->y())
        QCOMPARE(frame.pixelColor(primary->x(), primary->geometry().bottom()),
                 ui::dividerColor(primary));
    QVERIFY(fixture.press("stillReading"));
}
