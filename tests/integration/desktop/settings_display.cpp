#include "ui/controls/options/described_option.h"
#include "suite.h"
#include "app/reader/settings/pages/zen_page.h"

#include "fixture.h"

using namespace desktop_tests;

// At six-inch and standard text, the whole Display tab fits on one page.
void DesktopTests::settingsDisplayOnePage()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.0);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsModes"));
    QVERIFY(!fixture.visible("settingsOptionsNext")
            || !fixture.widget("settingsOptionsNext")->isEnabled());
    auto *clip = fixture.widget("settingsPageClip");
    auto *animations = fixture.widget("settingsPageAnimations");
    QVERIFY(clip && animations && animations->isVisible());
    // The content is no taller than the page, so it needs no pager.
    QCOMPARE(fixture.widget("settingsPages")->height(), clip->height());
    QVERIFY(clip->rect().contains(QRect(animations->mapTo(clip, QPoint()), animations->size())));
}

void DesktopTests::settingsModesRow_data()
{
    QTest::addColumn<int>("preset");
    QTest::addColumn<int>("textSize");
    QTest::addColumn<bool>("cells");
    QTest::newRow("six-inch") << 1 << 100 << true;
    QTest::newRow("phone") << 3 << 100 << true;
    QTest::newRow("large") << 1 << 125 << true;
    QTest::newRow("seven-inch") << 2 << 100 << false;
    QTest::newRow("seven-inch-large") << 2 << 125 << false;
    QTest::newRow("six-inch-landscape") << 4 << 100 << false;
    QTest::newRow("phone-landscape") << 5 << 100 << false;
}

// On a page up to six inches wide, the three modes share a row of even
// cells. A tap anywhere in a cell toggles its mode, which ticks or clears
// its check box. A wider page shows them as Settings rows instead.
void DesktopTests::settingsModesRow()
{
    QFETCH(int, preset);
    QFETCH(int, textSize);
    QFETCH(bool, cells);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    auto *picker = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    picker->setCurrentIndex(picker->findData(textSize));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(qRound(ui::textScale() * 100), textSize);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsDisplay") || fixture.visible("settingsZenMode"));
    if (!fixture.visible("settingsZenMode"))
        QVERIFY(fixture.press("settingsDisplay"));
    QTRY_VERIFY(fixture.visible("settingsZenMode"));

    const char *const modes[] = { "settingsZenMode", "settingsDarkMode", "settingsBionicReading" };

    auto *darkMode = qobject_cast<QCheckBox *>(fixture.widget("settingsDarkMode"));
    QVERIFY(darkMode);
    QCOMPARE(darkMode->text(), strings::get("settings.dark_mode"));
    QCOMPARE(darkMode->accessibleDescription(), strings::get("settings.dark_mode_subtitle"));

    auto *row = fixture.widget("settingsModes");
    QVERIFY(row);
    QCOMPARE(row->isVisible(), cells);
    if (!cells) {
        // Settings rows: one control per mode, full width, below the
        // section heading, each turned on and off by a tap.
        auto *page = fixture.widget("settingsDisplayOptions");
        for (const auto &mode : modes) {
            auto *option = dynamic_cast<ui::DescribedOption *>(fixture.widget(mode));
            QVERIFY2(option, mode);
            QCOMPARE(page->findChildren<QCheckBox *>(mode).size(), 1);
            QCOMPARE(option->width(), page->width());
            QVERIFY(revealSettingsOption(fixture, mode));
            QVERIFY(!option->isChecked());
            QVERIFY(fixture.click(option));
            QTRY_VERIFY(option->isChecked());
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
            QVERIFY(fixture.click(option));
            QTRY_VERIFY(!option->isChecked());
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
        }
        return;
    }
    // Whether the check box is filled: a point inside its corner, clear
    // of the tick, is not paper.
    const auto boxFilled = [](reader::ModeCell *cell) {
        const auto box = cell->checkBoxBounds();
        const QPoint point(box.left() + ui::px(6), box.top() + ui::px(6));
        const auto image = cell->grab().toImage();
        return image.pixelColor(point) != cell->palette().color(QPalette::Window);
    };
    QStringList wrapped;
    int index = 0;
    for (const auto &mode : modes) {
        auto *cell = dynamic_cast<reader::ModeCell *>(fixture.widget(mode));
        QVERIFY2(cell, mode);
        QCOMPARE(cell->parentWidget(), row);
        QCOMPARE(cell->height(), row->height() - int(ui::metrics::control::border));
        // The subtitle fits on one line, or the row keeps every cell even.
        QFont subtitle = cell->font();
        subtitle.setPixelSize(ui::metrics::chrome::descriptionText);
        const int inset = index++ == 0 ? int(ui::metrics::chrome::inset)
                                       : int(ui::metrics::settings::modeCellSide);
        if (ui::interfaceTextWidth(cell->accessibleDescription(), subtitle)
            > cell->width() - inset - int(ui::metrics::settings::modeCellEnd))
            wrapped << mode;
        QVERIFY(!cell->isChecked());
        QTRY_VERIFY(!boxFilled(cell));
        // A tap away from the icon and the name toggles the mode too.
        QVERIFY(fixture.click(cell, QPoint(ui::px(8), cell->height() - ui::px(8))));
        QTRY_VERIFY(cell->isChecked());
        QTRY_VERIFY(boxFilled(cell));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.click(cell));
        QTRY_VERIFY(!cell->isChecked());
        QTRY_VERIFY(!boxFilled(cell));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    if (!wrapped.isEmpty())
        qInfo("Subtitles on two lines: %s", qPrintable(wrapped.join(", ")));
    // Bold Mode's name keeps its plain text for screen readers.
    QCOMPARE(static_cast<QCheckBox *>(fixture.widget("settingsBionicReading"))->text(),
             strings::get("reader.bold_reading"));
}

// A mode's cell shows its new state in a frame of its own, before the
// mode applies. Bold Mode then changes only the book behind Settings, so
// nothing else on the screen paints.
void DesktopTests::settingsModesFeedback()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsModes"));
    auto *reader = fixture.window.readerWindow();
    auto *bold = qobject_cast<QCheckBox *>(fixture.widget("settingsBionicReading"));
    auto *dark = qobject_cast<QCheckBox *>(fixture.widget("settingsDarkMode"));
    QVERIFY(bold && dark);
    QRegion painted;
    QStringList painters;
    // What the reader was doing when the Dark Mode cell first painted
    // its tick: Dark Mode must not have started.
    int darkTickPaints = 0;
    QJsonObject atDarkTick;
    PaintCounter paints([&](QObject *object, const QRegion &region) {
        auto *widget = qobject_cast<QWidget *>(object);
        if (!widget || (widget != reader && !reader->isAncestorOf(widget)))
            return;
        painted += region.translated(widget == reader ? QPoint() : widget->mapTo(reader, QPoint()));
        painters.append(widget->objectName());
        if (widget == dark && dark->isChecked() && darkTickPaints++ == 0)
            atDarkTick = reader->automation().inspect();
    });
    qApp->installEventFilter(&paints);
    // As in settingsTextSizeDialog: the desktop canvas repaints the whole
    // proxied window once after its first press, a little later.
    const auto settled = [&] {
        for (int i = 0; i < 40; ++i) {
            painted = QRegion();
            QTest::qWait(50);
            if (painted.isEmpty())
                return true;
        }
        return false;
    };
    QVERIFY(settled());
    painters.clear();
    QVERIFY(fixture.click(bold));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("bold_reading").toString(),
                 QString("bold"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const QRegion pending = painted;
    QVERIFY(settled());
    painted += pending;
    // The canvas repaints a few pixels around each change.
    const int margin = qMax(4, int(ui::px(4)));
    const QRect cell = QRect(bold->mapTo(reader, QPoint()), bold->size())
                               .adjusted(-margin, -margin, margin, margin);
    QVERIFY(!painted.isEmpty());
    QVERIFY2((painted - cell).isEmpty(), qPrintable(painters.join(", ")));
    // Dark Mode paints its tick before the screen inverts.
    QVERIFY(fixture.click(dark));
    QTRY_VERIFY(ui::darkTheme(dark));
    QVERIFY(darkTickPaints > 0);
    QVERIFY(atDarkTick.contains("dark_mode_preference"));
    QVERIFY(!atDarkTick.value("busy").toBool());
    QVERIFY(!atDarkTick.value("dark_mode_preference").toBool());
    qApp->removeEventFilter(&paints);
}

// Turning the screen moves the modes between cells and rows. The shown
// shape keeps the mode's state, and a tap on it still applies the mode.
void DesktopTests::settingsModesRotation()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsModes"));
    const auto boldSaved = [&fixture] {
        return storage::readJson(fixture.paths.preferences()).value("bold_reading").toString();
    };
    auto *cell = qobject_cast<QCheckBox *>(fixture.widget("settingsBionicReading"));
    QVERIFY(dynamic_cast<reader::ModeCell *>(cell));
    QVERIFY(fixture.click(cell));
    QTRY_COMPARE(boldSaved(), QString("bold"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    selectPreview(fixture, 4);
    QTRY_VERIFY(!fixture.visible("settingsModes"));
    auto *row = qobject_cast<QCheckBox *>(fixture.widget("settingsBionicReading"));
    QVERIFY(dynamic_cast<ui::DescribedOption *>(row));
    QVERIFY(row->isChecked());
    QVERIFY(revealSettingsOption(fixture, "settingsBionicReading"));
    QVERIFY(fixture.click(row));
    QTRY_COMPARE(boldSaved(), QString("off"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    selectPreview(fixture, 1);
    QTRY_VERIFY(fixture.visible("settingsModes"));
    QCOMPARE(fixture.widget("settingsBionicReading"), cell);
    QVERIFY(!cell->isChecked());
}

// Zen Mode switches between two layouts of Settings. Both stay built, so
// a switch shows the other one instead of building it again.
void DesktopTests::settingsZenLayoutsKept()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openSettings = [&fixture] {
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsPanel"));
    };
    const auto closeSettings = [&fixture] {
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    };
    openSettings();
    QPointer<QWidget> modes = fixture.widget("settingsModes");
    QPointer<QWidget> zenPage = fixture.widget("settingsZenSettings");
    QVERIFY(modes && zenPage);
    QTRY_VERIFY(fixture.visible("settingsModes"));
    QCOMPARE(fixture.widget("settingsModes"), modes.data());
    QVERIFY(fixture.press("settingsZenMode"));
    closeSettings();
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("zen_mode").toBool());
    openSettings();
    QTRY_VERIFY(fixture.visible("settingsZenSettings"));
    QCOMPARE(fixture.widget("settingsZenSettings"), zenPage.data());
    auto *leave = qobject_cast<QPushButton *>(fixture.widget("settingsZenLeave"));
    QVERIFY(leave);
    QVERIFY(kobalt::reader::ZenPage::setHoldInterval(leave, 10));
    QTest::mousePress(leave, Qt::LeftButton);
    QTRY_VERIFY(fixture.visible("settingsModes"));
    QTest::mouseRelease(leave, Qt::LeftButton);
    QVERIFY(modes && zenPage);
    QCOMPARE(fixture.widget("settingsModes"), modes.data());
    QCOMPARE(fixture.widget("settingsZenSettings"), zenPage.data());
    auto *reader = fixture.window.readerWindow();
    QCOMPARE(reader->findChildren<QWidget *>("settingsModes").size(), 1);
    QCOMPARE(reader->findChildren<QWidget *>("settingsZenSettings").size(), 1);
    closeSettings();
}

void DesktopTests::settingsTextSizeDialog_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("preset");
    QTest::newRow("light") << false << 1;
    QTest::newRow("dark") << true << 1;
    QTest::newRow("phone") << false << 3;
}

// Checks the Text size modal's steps, greyed ends, Apply, cancelling and fixed preview height.
void DesktopTests::settingsTextSizeDialog()
{
    QFETCH(bool, dark);
    QFETCH(int, preset);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.window.readerWindow()->size(), screenshotSize(preset));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsPanel"));
    auto *dialog = new reader::TextSizeDialog(fixture.widget("settingsPanel")->parentWidget());
    QList<int> applied;
    int cancelled = 0;
    dialog->applied = [&](int percent) { applied.append(percent); };
    dialog->cancelled = [&] { ++cancelled; };
    dialog->open(100, 100, reader::TextSizeDialog::DefaultNote::None);
    QTRY_VERIFY(fixture.visible("uiTextSizeDialog"));
    auto *slider = static_cast<QSlider *>(fixture.widget("uiTextSizeSlider"));
    auto *value = static_cast<QLabel *>(fixture.widget("uiTextSizeValue"));
    auto *smaller = fixture.widget("uiTextSizeSmaller");
    auto *larger = fixture.widget("uiTextSizeLarger");
    auto *apply = fixture.widget("uiTextSizeApply");
    auto *preview = fixture.widget("uiTextSizePreview");
    QVERIFY(slider && value && smaller && larger && apply && preview);
    QVERIFY(!fixture.visible("uiTextSizeNote"));
    QCOMPARE(slider->value(), 100);
    QCOMPARE(value->text(), strings::localizedPercent(100));
    QVERIFY(!smaller->isEnabled());
    QVERIFY(larger->isEnabled());
    QVERIFY(!apply->isEnabled());
    const int cardHeight = dialog->card()->height(), previewHeight = preview->height();
    const auto smallest = preview->grab().toImage();
    {
        // One step repaints only what it changed: the readout, the
        // slider, the preview and the buttons it enabled or pressed.
        // On the desktop the first press repaints the whole proxied
        // window once, soon after, so a step and its way back come first
        // and the paints settle.
        QVERIFY(fixture.press("uiTextSizeLarger"));
        QVERIFY(fixture.press("uiTextSizeSmaller"));
        auto *reader = fixture.window.readerWindow();
        QRegion painted;
        QStringList painters;
        PaintCounter paints([&](QObject *object, const QRegion &region) {
            auto *widget = qobject_cast<QWidget *>(object);
            if (!widget || (widget != reader && !reader->isAncestorOf(widget)))
                return;
            painted += region.translated(widget == reader ? QPoint()
                                                          : widget->mapTo(reader, QPoint()));
            painters.append(widget->objectName());
        });
        qApp->installEventFilter(&paints);
        const auto settled = [&] {
            for (int i = 0; i < 40; ++i) {
                painted = QRegion();
                QTest::qWait(50);
                if (painted.isEmpty())
                    return true;
            }
            return false;
        };
        QVERIFY(settled());
        painters.clear();
        QVERIFY(fixture.press("uiTextSizeLarger"));
        QCOMPARE(slider->value(), 105);
        QTRY_VERIFY(!painted.isEmpty());
        QCoreApplication::processEvents();
        qApp->removeEventFilter(&paints);
        // The canvas repaints a few pixels around each change.
        const int margin = qMax(4, int(ui::px(4)));
        QRegion changed;
        for (auto *widget : { static_cast<QWidget *>(value), static_cast<QWidget *>(slider),
                              preview, smaller, larger, apply })
            changed += QRect(widget->mapTo(reader, QPoint()), widget->size())
                               .adjusted(-margin, -margin, margin, margin);
        QVERIFY2((painted - changed).isEmpty(), qPrintable(painters.join(", ")));
        QVERIFY(fixture.press("uiTextSizeSmaller"));
        QCOMPARE(slider->value(), 100);
    }
    for (int percent = 105; percent <= 125; percent += 5) {
        QVERIFY(fixture.press("uiTextSizeLarger"));
        QCOMPARE(slider->value(), percent);
        QCOMPARE(value->text(), strings::localizedPercent(percent));
        QVERIFY(smaller->isEnabled());
        QVERIFY(apply->isEnabled());
        QCOMPARE(dialog->card()->height(), cardHeight);
        QCOMPARE(preview->height(), previewHeight);
    }
    QVERIFY(!larger->isEnabled());
    QVERIFY(!fixture.press("uiTextSizeLarger"));
    QCOMPARE(slider->value(), 125);
    QVERIFY(preview->grab().toImage() != smallest);
    // Back at the size passed in, Apply has nothing to apply.
    for (int percent = 120; percent >= 100; percent -= 5) {
        QVERIFY(fixture.press("uiTextSizeSmaller"));
        QCOMPARE(slider->value(), percent);
    }
    QVERIFY(!smaller->isEnabled());
    QVERIFY(!apply->isEnabled());
    QCOMPARE(preview->grab().toImage(), smallest);

    for (int i = 0; i < 4; ++i)
        QVERIFY(fixture.press("uiTextSizeLarger"));
    QVERIFY(fixture.press("uiTextSizeApply"));
    QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
    QCOMPARE(applied, QList<int>{ 120 });
    QCOMPARE(cancelled, 0);

    // A tap on the backdrop cancels a changed size.
    dialog->open(120, 100, reader::TextSizeDialog::DefaultNote::None);
    QTRY_VERIFY(fixture.visible("uiTextSizeDialog"));
    QCOMPARE(slider->value(), 120);
    QVERIFY(!apply->isEnabled());
    QVERIFY(fixture.press("uiTextSizeSmaller"));
    QVERIFY(apply->isEnabled());
    const auto card = dialog->card()->geometry();
    QVERIFY(card.top() > ui::px(40));
    QVERIFY(fixture.click(dialog, QPoint(card.center().x(), card.top() / 2)));
    QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
    QCOMPARE(cancelled, 1);
    QCOMPARE(applied, QList<int>{ 120 });

    // With Large Print, the note shows and the card grows by its line only.
    dialog->open(125, 125, reader::TextSizeDialog::DefaultNote::LargePrint);
    QTRY_VERIFY(fixture.visible("uiTextSizeNote"));
    auto *note = static_cast<QLabel *>(fixture.widget("uiTextSizeNote"));
    QCOMPARE(note->text(),
             strings::get("settings.text_size_large_print").arg(strings::localizedPercent(125)));
    QCOMPARE(slider->value(), 125);
    QVERIFY(!larger->isEnabled());
    QVERIFY(!apply->isEnabled());
    QVERIFY(dialog->card()->height() > cardHeight);
    QCOMPARE(preview->height(), previewHeight);
    QVERIFY(fixture.press("uiTextSizeCancel"));
    QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
    QCOMPARE(cancelled, 2);
    QCOMPARE(applied, QList<int>{ 120 });
    // A larger system text size has its own line.
    dialog->open(125, 125, reader::TextSizeDialog::DefaultNote::SystemTextSize);
    QTRY_VERIFY(fixture.visible("uiTextSizeNote"));
    QCOMPARE(note->text(),
             strings::get("settings.text_size_system").arg(strings::localizedPercent(125)));
    QVERIFY(fixture.press("uiTextSizeCancel"));
    QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
    QCOMPARE(cancelled, 3);
    delete dialog;
}

void DesktopTests::settingsSectionCaptions_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void DesktopTests::settingsSectionCaptions()
{
    QFETCH(bool, dark);
    // The desktop preview has a sleep screen. A presentation without one
    // disables the Sleep screen row, so the test can check disabled ink.
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.display.presentation = desktop::windowPresentation();
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *reader = fixture.window.readerWindow();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsDisplay"));
    static const QRegularExpression sectionName("^settings\\w+Heading$");
    const auto &colors = ui::themeColors(dark);
    const QColor ink = dark ? colors.secondaryInk : colors.ink;
    QStringList seen, wrong;
    for (const char *tab :
         { "settingsDisplay", "settingsControls", "settingsDefaults", "settingsStyling",
           "settingsDictionaries", "settingsSystem", "settingsAbout", "settingsKosync" }) {
        if (!fixture.visible(tab))
            continue;
        QVERIFY(fixture.press(tab));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        if (QString::fromLatin1(tab) == QLatin1String("settingsSystem")) {
            auto *sleep = fixture.widget("settingsSleepScreen");
            QVERIFY(sleep);
            QVERIFY(!sleep->isEnabled());
            QCOMPARE(ui::labelInk(sleep), colors.disabledLabel);
        }
        rewindPager(fixture, "settingsOptionsPrevious");
        for (int page = 0; page < 20; ++page) {
            QCoreApplication::processEvents();
            const auto image = reader->grab().toImage().convertToFormat(QImage::Format_RGB32);
            for (auto *section : reader->findChildren<QWidget *>(sectionName)) {
                auto *label = section->findChild<QLabel *>();
                // Pages next to the current one are laid out but clipped.
                if (!label || label->text().isEmpty() || !label->isVisible()
                    || label->visibleRegion().boundingRect() != label->rect())
                    continue;
                const QRect area =
                        QRect(label->mapTo(reader, QPoint()), label->size()) & image.rect();
                // Read the ink from the letters against the section background.
                QRgb lettering = dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
                for (int y = area.top(); y <= area.bottom(); ++y)
                    for (int x = area.left(); x <= area.right(); ++x) {
                        const auto pixel = image.pixel(x, y);
                        if (dark ? qGray(pixel) > qGray(lettering)
                                 : qGray(pixel) < qGray(lettering))
                            lettering = pixel;
                    }
                const QString entry =
                        QString("%1 %2 %3").arg(tab, label->text(), QColor(lettering).name());
                seen << entry;
                if (QColor(lettering) != ink)
                    wrong << entry;
            }
            if (!fixture.visible("settingsOptionsNext")
                || !fixture.widget("settingsOptionsNext")->isEnabled())
                break;
            QVERIFY(fixture.press("settingsOptionsNext"));
        }
    }
    QVERIFY2(seen.size() > 1, qPrintable(seen.join('\n')));
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join('\n')));
}
