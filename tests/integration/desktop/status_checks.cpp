#include "app/reader/settings/dialogs/field_chooser.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/page_scrubber.h"
#include "fixture.h"

namespace desktop_tests {
void checkPercentageFormat(int preset, bool dark, bool screenshots)
{
    const QLocale previousLocale;
    const auto restoreLocale =
            qScopeGuard([previousLocale] { QLocale::setDefault(previousLocale); });
    QLocale::setDefault(QLocale(QLocale::French, QLocale::France));
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto layout = headerfooter::presetLayout(headerfooter::Preset::Default);
    layout.slotFields[2] = headerfooter::Field::BookPercent;
    layout.slotFields[0] = headerfooter::Field::ChapterPercent;
    auto saved = storage::readJson(fixture.paths.preferences());
    saved[headerfooter::presetKey] = "custom";
    saved[headerfooter::customKey] = headerfooter::toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto before = fixture.state();
    const auto progress = page->progressFraction;
    const auto name = screenshotVariant(preset, dark);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsPercentageFormat"));
    auto *button = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsPercentageFormat"));
    auto *time = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsTimeRemainingFormat"));
    QVERIFY(button && time);
    QCOMPARE(button->font(), time->font());
    QCOMPARE(button->height(), time->height());
    QCOMPARE(button->caption(), strings::get("settings.percentage_whole").toUpper());
    if (screenshots)
        QVERIFY(capture(fixture, name + "-settings-progress-percentages"));
    QVERIFY(fixture.press("settingsPercentageFormat"));
    QTRY_VERIFY(fixture.visible("settingsPercentageFormatPopup"));
    const auto *wholeOption = fixture.widget("settingsPercentageFormat_whole");
    const auto *decimalOption = fixture.widget("settingsPercentageFormat_decimal");
    QVERIFY(wholeOption && decimalOption);
    // A French device still uses the English interface's number format.
    QCOMPARE(wholeOption->accessibleDescription(), QStringLiteral("For example, 8%"));
    QCOMPARE(decimalOption->accessibleDescription(), QStringLiteral("For example, 8.1%"));
    if (screenshots)
        QVERIFY(capture(fixture, name + "-settings-percentage-format"));
    QVERIFY(fixture.press("settingsPercentageFormat_decimal"));
    QTRY_VERIFY(!fixture.visible("settingsPercentageFormatPopup"));
    QCOMPARE(button->caption(), strings::get("settings.percentage_decimal").toUpper());
    QVERIFY(!storage::readJson(fixture.paths.preferences())
                     .contains(headerfooter::percentageFormatKey));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(
            storage::readJson(fixture.paths.preferences()).value(headerfooter::percentageFormatKey),
            QJsonValue("decimal"));
    QVERIFY(page->slotContents[5].text.contains('.'));
    QCOMPARE(page->slotContents[2].text, page->slotContents[5].text);
    QVERIFY(page->slotContents[0].text.contains('.'));
    QCOMPARE(page->progressFraction, progress);
    QCOMPARE(fixture.state().value("page"), before.value("page"));
    QCOMPARE(fixture.state().value("pages"), before.value("pages"));
    QCOMPARE(fixture.state().value("position"), before.value("position"));
    if (screenshots)
        QVERIFY(capture(fixture, name + "-reading-decimal-progress"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    auto *sample = fixture.widget("headerFooterSlot5");
    QVERIFY(sample);
    QVERIFY(sample->accessibleName().contains(page->slotContents[5].text));
    if (screenshots) {
        capturePages(fixture, name + "-header-footer-decimal-progress", "headerFooter");
        while (fixture.visible("headerFooterPrevious")
               && fixture.widget("headerFooterPrevious")->isEnabled())
            QVERIFY(fixture.press("headerFooterPrevious"));
        QVERIFY(fixture.press("headerFooterSlot5"));
        QTRY_VERIFY(fixture.visible("headerFooterChooser"));
        QVERIFY(capture(fixture, name + "-header-footer-decimal-fields"));
        QVERIFY(fixture.press("headerFooterFieldsClose"));
    }
    QVERIFY(fixture.press("headerFooterClose"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page->slotContents[5].text.contains('.'));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsPercentageFormat"));
    button = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsPercentageFormat"));
    QVERIFY(button);
    QCOMPARE(button->caption(), strings::get("settings.percentage_decimal").toUpper());
    QVERIFY(fixture.press("settingsPercentageFormat"));
    QTRY_VERIFY(fixture.visible("settingsPercentageFormatPopup"));
    QVERIFY(fixture.press("settingsPercentageFormat_whole"));
    QVERIFY(revealNitpick(fixture, "settingsSecondaryNumbers"));
    QVERIFY(fixture.press("settingsSecondaryNumbers"));
    QTRY_VERIFY(fixture.visible("settingsSecondaryNumbersPopup"));
    for (const auto &style : secondaryNumberStyles()) {
        auto *option = fixture.widget(qPrintable("settingsSecondaryNumbers_" + style));
        QVERIFY(option);
        QStringList front, back;
        for (int n : { 1, 2, 27 }) {
            front.append(bookPageLabel(n - 1, 27, 27, style));
            back.append(bookPageLabel(27 + n, 27, 27, style));
        }
        QCOMPARE(option->accessibleDescription(),
                 strings::get("settings.secondary_preview").arg(front.join(", "), back.join(", ")));
    }
    if (screenshots)
        capturePages(fixture, name + "-settings-secondary-numbers", "settingsSecondaryNumbers");
    QVERIFY(fixture.press("settingsSecondaryNumbers_prefixed"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(
            storage::readJson(fixture.paths.preferences()).value(headerfooter::percentageFormatKey),
            QJsonValue("whole"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value(secondaryNumberKey).toString(),
             QString("prefixed"));
    QVERIFY(!page->slotContents[5].text.contains('.'));
}

void checkHeaderFooterSizes(int preset, bool dark)
{
    using namespace headerfooter;
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    if (phonePreset(preset))
        preferences[headerfooter::presetKey] = "default";
    preferences["default_menu_view"] = "none";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && !fixture.state().value("preview_busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.visible("readingMenuProgress"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    auto *previewMap = fixture.widget("headerFooterCustomMap");
    const int originalLines = previewBodyLineCount(previewMap);
    QVERIFY(originalLines >= 2);
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QCOMPARE(previewBodyLineCount(previewMap), originalLines);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *header = static_cast<ui::SettingSlider *>(fixture.widget("headerTextSize"));
    auto *footer = static_cast<ui::SettingSlider *>(fixture.widget("footerTextSize"));
    QVERIFY(header && footer && page);
    QCOMPARE(page->font().family(), QStringLiteral("NV Jost"));
    // Captions stack above the controls on the narrow portrait phone only.
    if (preset == 3) {
        QVERIFY(fixture.reveal(header));
        QVERIFY(header->width() >= ui::px(400));
        QVERIFY(header->parentWidget()->parentWidget()->property("caption_stacked").toBool());
    }

    const auto captureState = [&](const char *suffix) {
        if (captureDirectory.isEmpty())
            return true;
        return capture(fixture, screenshotVariant(preset, dark) + '-' + suffix);
    };
    auto *view = fixture.widget("headerFooterView");
    const int initialHeight = view->height();
    if (preset == 1) {
        auto *clock = fixture.widget("menuClock");
        QVERIFY(clock && clock->isVisible());
        QVERIFY(clock->mapTo(view->parentWidget(), clock->rect().bottomLeft()).y() < view->y());
        QCOMPARE(view->y(), int(ui::metrics::chrome::statusHeight));
    }
    auto *padding = static_cast<ui::SettingSlider *>(fixture.widget("stripPadding"));
    QVERIFY(padding);
    QCOMPARE(padding->value(), 0);
    auto *paddingValue = qobject_cast<QLabel *>(fixture.widget("stripPaddingValue"));
    QVERIFY(paddingValue);
    QCOMPARE(paddingValue->text(), strings::get("reader.strip_size_value").arg(0));
    if (preset == 1 && !largeTextVariant()) {
        QVERIFY(!fixture.visible("headerFooterNext"));
        const auto buttonGap = [view](QWidget *above, QWidget *below) {
            return below->mapTo(view, QPoint()).y() - above->mapTo(view, QPoint()).y()
                    - above->height();
        };
        auto *headerButton = fixture.widget("headerTextSizeMore");
        auto *footerButton = fixture.widget("footerTextSizeMore");
        auto *paddingButton = fixture.widget("stripPaddingMore");
        QVERIFY(headerButton && footerButton && paddingButton);
        QCOMPARE(buttonGap(footerButton, paddingButton), buttonGap(headerButton, footerButton));
        auto *clip = fixture.widget("headerFooterClip");
        for (QWidget *item :
             QList<QWidget *>{ fixture.widget("headerFooterCustomMap"), header, footer, padding })
            QVERIFY(clip->rect().contains(QRect(item->mapTo(clip, QPoint()), item->size())));
    }
    QVERIFY(fixture.reveal(padding));
    QVERIFY(fixture.press("stripPaddingMore"));
    QTRY_COMPARE(page->chrome.stripPadding, 1);
    QCOMPARE(page->chrome.headerSize, mediumSize);
    QCOMPARE(page->chrome.footerSize, mediumSize);
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("stripPaddingLess"));
    QTRY_COMPARE(page->chrome.stripPadding, 0);
    QTRY_VERIFY(view->isEnabled());
    auto *map = fixture.widget("headerFooterCustomMap");
    QVERIFY(map);
    const int paddingInset = ui::metrics::control::sliderInset;
    for (int stop : { 1, 2, 3, 4, 0 }) {
        const int x = paddingInset + qRound((padding->width() - 2 * paddingInset) * stop / 4.0);
        QVERIFY(fixture.click(padding, QPoint(x, padding->height() / 2)));
        QTRY_COMPARE(page->chrome.stripPadding, stop * 12);
        QCOMPARE(paddingValue->text(), strings::get("reader.strip_size_value").arg(stop * 12));
        QTRY_VERIFY(view->isEnabled());
        if (preset == 1 && !largeTextVariant()) {
            const auto image = map->grab().toImage();
            const auto paper = map->palette().color(QPalette::Window);
            const auto band = ui::themeColors(map).overviewPaper;
            const int top = page->topHeight(), bottom = map->height() - page->bottomHeight();
            // Sample just inside and outside each boundary, clear of the dots and slot labels.
            QCOMPARE(image.pixelColor(1, top - 4), band);
            QCOMPARE(image.pixelColor(1, top + 4), paper);
            QCOMPARE(image.pixelColor(1, bottom - 4), paper);
            QCOMPARE(image.pixelColor(1, bottom + 4), band);
            // The clock and footer label must land at the same coordinates as on the page.
            const auto actual = page->snapshot();
            const auto ink = map->palette().color(QPalette::WindowText);
            const auto labelBounds = [&](const QImage &pixels, const QRect &strip) {
                QRect bounds;
                for (int y = 2; y < strip.height() - 2; ++y)
                    for (int x = 2; x < strip.width() / 3 - 2; ++x)
                        if (pixels.pixelColor(x, strip.y() + y) == ink)
                            bounds |= QRect(x, y, 1, 1);
                return bounds;
            };
            for (bool footerSlot : { false, true }) {
                auto strip = footerSlot ? page->footerTextRect() : page->headerTextRect();
                const auto expected = labelBounds(actual, strip);
                QVERIFY(!expected.isEmpty());
                if (footerSlot)
                    strip.translate(0, map->height() - page->height());
                QCOMPARE(labelBounds(image, strip), expected);
            }
        }
        if (stop == 2)
            QVERIFY(captureState("header-footer-padding"));
    }
    QVERIFY(fixture.reveal(map));
    QCOMPARE(map->mapTo(view, QPoint()).x(), 0);
    QCOMPARE(map->width(), view->width());
    QVERIFY(map->height() >= map->sizeHint().height());
    QVector<QRect> slotBounds;
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        auto *cell = fixture.widget(qPrintable(QString("headerFooterSlot%1").arg(slot)));
        QVERIFY(cell && cell->width() >= ui::px(60) && cell->height() >= ui::px(60));
        QVERIFY(map->rect().contains(cell->geometry()));
        for (const auto &other : slotBounds)
            QVERIFY(!other.intersects(cell->geometry()));
        slotBounds.append(cell->geometry());
    }
    auto *progress = fixture.widget("headerFooterProgressBar_bottom");
    QVERIFY(fixture.reveal(progress));
    QVERIFY(view->rect().contains(QRect(progress->mapTo(view, QPoint()), progress->size())));
    // A six-inch screen in landscape shows this row first on its second page,
    // with the first page's space above it.
    if (preset == 4) {
        QVERIFY(fixture.widget("headerFooterPrevious")->isEnabled());
        auto *heading = fixture.widget("headerFooterTitle")->parentWidget();
        QVERIFY(progress->mapTo(view, QPoint()).y() - heading->height() >= ui::px(48));
    }
    QCOMPARE(header->mapTo(view, QPoint()).x(), footer->mapTo(view, QPoint()).x());
    QCOMPARE(header->width(), footer->width());
    auto *divider = fixture.widget("headerFooterSizeDivider");
    QVERIFY(divider);
    QVERIFY(progress->mapTo(view, progress->rect().bottomLeft()).y()
            < divider->mapTo(view, QPoint()).y());
    QVERIFY(divider->mapTo(view, QPoint()).y() < header->mapTo(view, QPoint()).y());
    for (const auto name : { QString("headerTextSize"), QString("footerTextSize") }) {
        auto *slider = static_cast<ui::SettingSlider *>(fixture.widget(qPrintable(name)));
        QCOMPARE(slider->value(), mediumSize);
        auto *value = qobject_cast<QLabel *>(fixture.widget(qPrintable(name + "Value")));
        QVERIFY(value);
        QCOMPARE(value->text(), strings::get("reader.strip_size_value").arg(26));
        QTRY_VERIFY(view->isEnabled());
        QVERIFY(fixture.press(qPrintable(name + "More")));
        QTRY_COMPARE(slider->value(), mediumSize + 1);
        QTRY_VERIFY(view->isEnabled());
        QVERIFY(fixture.press(qPrintable(name + "Less")));
        QTRY_COMPARE(slider->value(), mediumSize);
        QTRY_VERIFY(view->isEnabled());
        const int inset = ui::metrics::control::sliderInset;
        QVERIFY(fixture.click(slider, QPoint(inset, slider->height() / 2)));
        QTRY_COMPARE(slider->value(), offSize);
        QTRY_VERIFY(view->isEnabled());
        QVERIFY(fixture.press(qPrintable(name + "More")));
        QTRY_COMPARE(slider->value(), smallSize);
        // Tap the actual canvas slider at every named checkpoint, then beyond L.
        const int span = slider->width() - 2 * inset;
        for (const auto point : { QPoint(1, smallSize), QPoint(2, mediumSize), QPoint(3, largeSize),
                                  QPoint(4, maximumSize) }) {
            QTRY_VERIFY(view->isEnabled());
            QVERIFY(fixture.click(
                    slider, QPoint(inset + qRound(span * point.x() / 4.0), slider->height() / 2)));
            QTRY_COMPARE(slider->value(), point.y());
        }
        QTRY_VERIFY(view->isEnabled() && !fixture.state().value("busy").toBool()
                    && !fixture.state().value("preview_busy").toBool());
    }
    QCOMPARE(page->chrome.headerSize, maximumSize);
    QCOMPARE(page->chrome.footerSize, maximumSize);
    QVERIFY(fixture.reveal(padding));
    QVERIFY(fixture.click(padding, QPoint(padding->width() - paddingInset, padding->height() / 2)));
    QTRY_COMPARE(page->chrome.stripPadding, maximumExtraHeight);
    QVERIFY(fixture.press("headerFooterClose"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QVERIFY(fixture.reveal(previewMap));
    QVERIFY(previewBodyLineCount(previewMap) >= 1);
    QVERIFY(fixture.widget("headerFooterSlot0")->height() >= page->topHeight());
    QVERIFY(fixture.widget("headerFooterSlot5")->height() >= page->bottomHeight());
    QVERIFY(fixture.reveal(padding));
    QVERIFY(fixture.click(padding, QPoint(paddingInset, padding->height() / 2)));
    QTRY_COMPARE(page->chrome.stripPadding, 0);
    QCOMPARE(page->headerTextPixels(), page->footerTextPixels());
    QCOMPARE(view->height(), initialHeight);
    QVERIFY(page->headerTextRect().height() >= page->headerTextPixels());
    QVERIFY(page->footerTextRect().height() >= page->footerTextPixels());
    QCOMPARE(fixture.state().value("header_footer_preset").toString(), QString("default"));
    auto *customCard = fixture.widget("headerFooterPreset_default");
    QVERIFY(fixture.reveal(customCard));
    const auto cardImage = customCard->grab().toImage();
    QVERIFY(qobject_cast<QAbstractButton *>(customCard)->isChecked());
    QVERIFY(hasText(cardImage));
    QVERIFY(captureState("header-footer-large"));
    const auto selectSize = [&](ui::SettingSlider *slider, bool maximum) {
        const int inset = ui::metrics::control::sliderInset;
        return fixture.click(
                slider, QPoint(maximum ? slider->width() - inset : inset, slider->height() / 2));
    };
    QTRY_VERIFY(view->isEnabled());
    const auto checkSlots = [&](bool headerOn, bool footerOn, const char *hint) {
        for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
            auto *cell = fixture.widget(qPrintable(QString("headerFooterSlot%1").arg(slot)));
            const bool visible = slot < 3 ? headerOn : footerOn;
            QCOMPARE(!cell->isHidden(), visible);
            QCOMPARE(map->childAt(cell->geometry().center()) == cell, visible);
        }
        QCOMPARE(static_cast<QLabel *>(fixture.widget("headerFooterHint"))->text(),
                 strings::get(hint));
    };
    QVERIFY(selectSize(header, false));
    QTRY_VERIFY(!page->chrome.headerEnabled);
    checkSlots(false, true, "header_footer.header_off_hint");
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(selectSize(footer, false));
    QTRY_VERIFY(!page->chrome.footerEnabled);
    QCOMPARE(page->topHeight(), 0);
    QCOMPARE(page->bottomHeight(), 0);
    checkSlots(false, false, "header_footer.both_off_hint");
    QVERIFY(captureState("header-footer-off"));
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    const auto savedPreferences = storage::readJson(fixture.paths.preferences());
    const auto saved = savedPreferences.value(textKey).toObject();
    QCOMPARE(saved.value("header_font_size").toInt(), maximumSize);
    QCOMPARE(saved.value("footer_font_size").toInt(), maximumSize);
    QVERIFY(!savedPreferences.contains(customKey));
    // Preset changes preserve independent text sizes and Off states.
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerFooterPreset_alternative_a"));
    QTRY_COMPARE(header->value(), offSize);
    QTRY_COMPARE(footer->value(), offSize);
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerFooterProgressBar_off"));
    QTRY_COMPARE(fixture.state().value("header_footer_preset").toString(), QString("custom"));
    if (preset == 1 && !dark && !largeTextVariant()) {
        QVERIFY(selectSize(header, true));
        checkSlots(true, false, "header_footer.footer_off_hint");
        QVERIFY(selectSize(footer, true));
        checkSlots(true, true, "header_footer.custom_hint");
        for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
            auto *cell = fixture.widget(qPrintable(QString("headerFooterSlot%1").arg(slot)));
            const QPoint edge(cell->width() / 2, slot < 3 ? cell->height() - 3 : 2);
            QCOMPARE(map->childAt(cell->mapTo(map, edge)), cell);
            QTRY_VERIFY(view->isEnabled());
            QVERIFY(fixture.click(cell, edge));
            QTRY_VERIFY(fixture.visible("headerFooterChooser"));
            auto *chooser =
                    static_cast<reader::FieldChooser *>(fixture.widget("headerFooterChooser"));
            QCOMPARE(chooser->slot(), slot);
            QVERIFY(fixture.press("headerFooterFieldsClose"));
            QTRY_VERIFY(fixture.visible("headerFooterView"));
        }
        QVERIFY(selectSize(header, false));
        QVERIFY(selectSize(footer, false));
    }
    // The size changes save on the profile writer. Read the file only after
    // those saves end; before that it can lack the saved value.
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    const auto savedCustom = storage::readJson(fixture.paths.preferences()).value(customKey);
    QVERIFY(savedCustom.isObject());
    QCoreApplication::processEvents();
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerFooterPreset_default"));
    QTRY_COMPARE(fixture.state().value("header_footer_preset").toString(), QString("default"));
    QTRY_COMPARE(header->value(), offSize);
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerTextSizeMore"));
    QTRY_COMPARE(header->value(), smallSize);
    QVERIFY(!fixture.visible("replaceCustom"));
    QCOMPARE(fixture.state().value("header_footer_preset").toString(), QString("default"));
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value(customKey), savedCustom);
    // Editing a preset asks before overwriting an existing custom layout.
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerFooterProgressBar_top"));
    QTRY_VERIFY(fixture.visible("keepCustomLayout"));
    QVERIFY(fixture.press("keepCustomLayout"));
    QTRY_VERIFY(!fixture.visible("replaceCustom"));
    QVERIFY(!page->progressAtTop());
    QCOMPARE(fixture.state().value("header_footer_preset").toString(), QString("default"));
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value(customKey), savedCustom);
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerFooterProgressBar_top"));
    QTRY_VERIFY(fixture.visible("replaceCustomLayout"));
    QVERIFY(fixture.press("replaceCustomLayout"));
    QTRY_VERIFY(!fixture.visible("replaceCustom") && page->progressAtTop());
    QTRY_COMPARE(fixture.state().value("header_footer_preset").toString(), QString("custom"));
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    QCOMPARE(storage::readJson(fixture.paths.preferences())
                     .value(customKey)
                     .toObject()
                     .value("progress_bar_position")
                     .toString(),
             QString("top"));
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(selectSize(header, true));
    QTRY_COMPARE(header->value(), maximumSize);
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(selectSize(footer, true));
    QTRY_COMPARE(footer->value(), maximumSize);
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(selectSize(header, false));
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(view->isEnabled());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && !fixture.state().value("preview_busy").toBool());
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && !fixture.state().value("preview_busy").toBool());
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(!page->chrome.headerEnabled && page->chrome.footerEnabled);
    QCOMPARE(fixture.state().value("header_footer_preset").toString(), QString("custom"));
    QVERIFY(page->progressAtTop());
    QCOMPARE(page->chrome.headerSize, maximumSize);
    QCOMPARE(page->chrome.footerSize, maximumSize);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.visible("readingMenuProgress"));
}

void checkMenuBookProgress(int preset, bool dark)
{
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);

    auto *strip = fixture.widget("readingMenuProgress");
    auto *toolbar = fixture.widget("readingMenuControlsTop");
    auto *tabs = fixture.widget("bottomNavigation");
    QVERIFY(strip && toolbar && tabs && !strip->isVisible());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(toolbar->isVisible() && tabs->isVisible() && !strip->isVisible());
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultMenuView"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-settings-reading-menu"));
    QVERIFY(fixture.press("settingsDefaultMenuView"));
    QTRY_VERIFY(fixture.visible("menuView_minimal"));
    QVERIFY(fixture.widget("menuView_minimal")->property("checked").toBool());
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-settings-menu-style"));
    const auto savedMenuView = [&fixture] {
        return storage::readJson(fixture.paths.preferences()).value("default_menu_view");
    };
    const auto menuCaption = [&fixture] {
        auto *row = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsDefaultMenuView"));
        return row ? row->caption() : QString();
    };
    QVERIFY(fixture.press("menuView_none"));
    QTRY_VERIFY(!fixture.visible("menuViewPopup"));
    QCOMPARE(menuCaption(), strings::get("settings.menu_view_standard").toUpper());
    QVERIFY(savedMenuView().isUndefined());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !toolbar->isVisible());
    QCOMPARE(savedMenuView(), QJsonValue("none"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(strip->isVisible());
    QCOMPARE(tabs->geometry().topLeft(), strip->geometry().bottomLeft() + QPoint(0, 1));
    QCOMPARE(strip->width(), tabs->width());
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber && scrubber->geometry().bottom() > strip->y());
    QVERIFY(scrubber->geometry().bottom() < strip->geometry().bottom());
    QTRY_VERIFY(strip->accessibleName().startsWith(QStringLiteral("PAGE ")));
    QVERIFY(strip->accessibleName().endsWith(QLatin1Char('%')));
    const auto image = strip->grab().toImage();
    const int heavyRule = ui::metrics::chrome::heavyRule;
    const int thinRule = ui::metrics::control::border;
    const auto ink = strip->palette().color(QPalette::WindowText);
    QCOMPARE(image.pixelColor(1, 0), ink);
    QCOMPARE(image.pixelColor(1, heavyRule - 1), ink);
    QCOMPARE(image.pixelColor(1, heavyRule), strip->palette().color(QPalette::Window));
    QCOMPARE(image.pixelColor(1, image.height() - 1), strip->palette().color(QPalette::Window));
    const int rail = scrubber->geometry().bottom() + 1 - strip->y() + ui::px(6);
    QCOMPARE(image.pixelColor(0, rail), ink);
    QCOMPARE(image.pixelColor(image.width() - 1, rail), ui::dividerColor(strip));
    const auto paper = strip->palette().color(QPalette::Window);
    bool chapterBreak = false;
    for (int x = 1; x < image.width() - 1 && !chapterBreak; ++x)
        chapterBreak = image.pixelColor(x, rail) == paper;
    QVERIFY(chapterBreak);
    const auto menuFrame = fixture.window.readerWindow()->grab().toImage();
    QCOMPARE(menuFrame.pixelColor(1, toolbar->geometry().bottom()), ink);
    QCOMPARE(menuFrame.pixelColor(1, tabs->y()), ui::dividerColor(tabs));
    QCOMPARE(menuFrame.pixelColor(1, tabs->y() + thinRule - 1), ui::dividerColor(tabs));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-menu-book-progress"));

    auto *returnAction = qobject_cast<QPushButton *>(fixture.widget("scrubberReturn"));
    auto *linksAction = qobject_cast<QPushButton *>(fixture.widget("scrubberLinks"));
    QVERIFY(returnAction && returnAction->isVisible() && linksAction);
    const auto fullReturn = strings::get("reader.return_page").arg("I");
    const auto fullLinks = strings::get("reader.highlight_links").arg(3);
    const auto compactLinks = strings::get("reader.highlight_links_short");
    QCOMPARE(returnAction->text(), fullReturn);
    auto *dismiss = fixture.widget("scrubberStay");
    QVERIFY(dismiss && dismiss->isVisible());
    const auto checkCentered = [strip, thinRule](QWidget *first, QWidget *last) {
        auto *parent = strip->parentWidget();
        const int left = first->mapTo(parent, QPoint()).x() - strip->x() - thinRule;
        const int right = last->mapTo(parent, QPoint(last->width(), 0)).x() - strip->x() + thinRule;
        QVERIFY(qAbs(left - (strip->width() - right)) <= 1);
    };
    checkCentered(returnAction, dismiss);
    scrubber->setLinksAction(fullLinks, phonePreset(preset) ? compactLinks : QString());
    QVERIFY(linksAction->isVisible());
    QCOMPARE(linksAction->text(), preset == 3 ? compactLinks : fullLinks);
    QCOMPARE(returnAction->text(),
             preset == 3 ? strings::get("search_panel.page_number").arg("I") : fullReturn);
    QCOMPARE(linksAction->accessibleName(), fullLinks);
    QCOMPARE(returnAction->accessibleName(), fullReturn);
    checkCentered(linksAction, dismiss);
    const int gap = returnAction->x() - linksAction->geometry().right() - 1;
    QCOMPARE(gap, int(ui::metrics::scrubber::gap) + 2 * thinRule);
    QVERIFY(strip->geometry().contains(
            QRect(returnAction->mapTo(strip->parentWidget(), QPoint()), returnAction->size())));
    const auto pairedFrame = fixture.window.readerWindow()->grab().toImage();
    for (const auto *action : { linksAction, returnAction }) {
        const auto edge = action->mapTo(strip->parentWidget(), QPoint(ui::px(8), -1));
        QCOMPARE(pairedFrame.pixelColor(edge), ink);
    }
    if (preset == 3)
        QCOMPARE(linksAction->width(),
                 linksAction->sizeHint().width() + int(ui::metrics::scrubber::padding));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-menu-paired-actions"));
    scrubber->setReturnAction({}, {});
    QVERIFY(linksAction->isVisible() && !returnAction->isVisible());
    checkCentered(linksAction, linksAction);
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-menu-highlight-action"));
    scrubber->setReturnAction(
            fullReturn, {},
            phonePreset(preset) ? strings::get("search_panel.page_number").arg("I") : QString());
    scrubber->setLinksAction({});
    QCOMPARE(returnAction->text(), fullReturn);

    for (const char *tab : { "navigationSeek", "navigationStats", "navigationChapters" }) {
        QVERIFY(fixture.press(tab));
        QTRY_VERIFY(!strip->isVisible());
        QVERIFY(fixture.press(tab));
        QTRY_VERIFY(strip->isVisible());
    }
    const auto position = strip->accessibleName();
    auto *reader = fixture.window.readerWindow();
    auto *page = fixture.widget("readingPage");
    QVERIFY(page);
    const auto passage = fixture.state().value("position");
    for (int tenth : { 1, 5, 9 }) {
        const QPoint tap(page->width() * tenth / 10, page->height() / 2);
        QVERIFY(reader->childAt(page->mapTo(reader, tap)) == page);
        QVERIFY(fixture.click(page, tap));
        QVERIFY2(!toolbar->isVisible(), qPrintable(QString("Tap at %1% width").arg(tenth * 10)));
        QCOMPARE(fixture.state().value("position"), passage);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(strip->isVisible());
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!strip->isVisible());
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(strip->isVisible() && strip->accessibleName() != position);

    if (!captureDirectory.isEmpty()) {
        QVERIFY(fixture.press("navigationChapters"));
        for (int page = 0; page < 5 && !fixture.visible("chapter5"); ++page)
            QVERIFY(fixture.press("contentsNext"));
        QVERIFY(fixture.press("chapter5"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool() && !toolbar->isVisible());
        advanceIntoBody(fixture);
        QVERIFY(fixture.press("readingPage"));
    }
    QTRY_VERIFY(fixture.visible("scrubberStay"));
    const int withActions = strip->height();
    QVERIFY(fixture.press("scrubberStay"));
    QTRY_VERIFY(strip->isVisible() && !scrubber->isVisible());
    QCOMPARE(withActions - strip->height(),
             int(ui::metrics::scrubber::actionHeight) + 2 * int(ui::metrics::scrubber::gap)
                     + ui::px(6) - ui::px(22));
    const auto emptyPanel = strip->grab().toImage();
    QCOMPARE(emptyPanel.pixelColor(1, 0), ink);
    QCOMPARE(emptyPanel.pixelColor(emptyPanel.width() - 1, heavyRule), paper);
    QCOMPARE(emptyPanel.pixelColor(emptyPanel.width() - 1, heavyRule + ui::px(22)),
             ui::dividerColor(strip));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-menu-progress-no-actions"));

    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultMenuView"));
    QVERIFY(fixture.press("settingsDefaultMenuView"));
    QTRY_VERIFY(fixture.widget("menuView_minimal"));
    QVERIFY(fixture.press("menuView_minimal"));
    QTRY_VERIFY(!fixture.visible("menuViewPopup"));
    QCOMPARE(menuCaption(), strings::get("settings.menu_view_minimal").toUpper());
    QCOMPARE(savedMenuView(), QJsonValue("none"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !toolbar->isVisible());
    QCOMPARE(savedMenuView(), QJsonValue("minimal"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(toolbar->isVisible() && tabs->isVisible() && !strip->isVisible());
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-menu-minimal"));
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("bookPosition"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph") && !strip->isVisible());
}
} // namespace desktop_tests
