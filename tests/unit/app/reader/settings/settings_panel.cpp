#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/progress_bar.h"
#include "ui/style/theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/controls/preset_card.h"
#include "support/strings.h"
#include "ui/style/private_text.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QWindow>
#include <QVariant>
#include <QMouseEvent>
#include <QtMath>
#include <QTouchEvent>
#include <private/qeventpoint_p.h>
#include "check.h"

// The changed Custom layout keeps its whole name and star on a narrow phone card.
static void checkNarrowPresetCard()
{
    using namespace kobalt;
    const auto font = ui::interfaceFont(ui::metrics::text::secondary);
    const int name =
            ui::interfaceTextWidth(strings::get("header_footer.preset.modified")
                                           .arg(strings::get("header_footer.preset.custom")),
                                   font);
    const auto draw = [name](int width) {
        reader::PresetCard card(headerfooter::Preset::Custom, nullptr);
        card.setModified(true);
        // Short enough that the height, not the width, limits the page.
        card.resize(width, card.sizeHint().height() - ui::px(80));
        QImage image(card.size(), QImage::Format_RGB32);
        card.render(&image);
        const int height = ui::metrics::headerFooter::nameHeight;
        return image.copy((width - name) / 2, image.height() - height, name, height);
    };
    const int narrow = name + 2 * ui::px(4);
    require(draw(narrow) == draw(narrow + 2 * ui::px(40)),
            "A narrow header and footer preset card shortened its name");
}

// Hide unneeded features counts its pages the same before and after the first turn.
static void checkFeaturePageCount(QApplication &app)
{
    using namespace kobalt;
    const qreal scale = ui::textScale();
    ui::setTextScale(1.25);
    {
        QWidget host;
        ui::styleRoot(&host);
        host.resize(1448, 1072);
        host.show();
        reader::SettingsPanel settings(&host, {});
        settings.setGeometry(host.rect());
        settings.show();
        settings.findChild<QPushButton *>("settingsSystem")->click();
        app.processEvents();
        settings.findChild<QPushButton *>("settingsDisabledFeatures")->click();
        app.processEvents();
        const auto *counter =
                settings.sheet->findChild<QLabel *>("settingsDisabledFeaturesPopupPage");
        require(counter && counter->isVisible(), "Large text did not page the feature list");
        const auto pages = [counter] { return counter->text().section(' ', -1); };
        const auto opened = pages();
        settings.sheet->findChild<QPushButton *>("settingsDisabledFeaturesPopupNext")->click();
        app.processEvents();
        require(pages() == opened, "The feature list changed its page count after a turn");
        settings.dismissSheet();
    }
    ui::setTextScale(scale);
}

void checkSettingsPanel(QApplication &app, QWidget &reader)
{
    checkNarrowPresetCard();
    checkFeaturePageCount(app);
    {
        using namespace kobalt::reader;
        SettingsPanel settings(&reader, {});
        SettingsPanel::DraftSnapshot input;
        input.system.saveWords = true;
        input.controls.edgeLight = true;
        input.styling.wordSpacing = 125;
        input.nitpicks.publisherPages = true;
        settings.systemPage.setDraft(input.system);
        settings.controlsPage.setDraft(input.controls);
        settings.stylingPage.setDraft(input.styling);
        settings.nitpicksPage.setDraft(input.nitpicks);
        const auto snapshot = settings.detachForRebuild();
        require(snapshot.system.saveWords && snapshot.controls.edgeLight
                        && snapshot.styling.wordSpacing == 125 && snapshot.nitpicks.publisherPages,
                "Rebuilding settings lost an unbuilt page draft");
        require(!settings.pageIsBuilt(SettingsPage::Controls)
                        && !settings.pageIsBuilt(SettingsPage::Styling),
                "Draft capture built an unused page");
    }
    {
        int edits = 0;
        QPointer<QPushButton> previous;
        {
            kobalt::reader::SettingsPanel settings(&reader, {});
            settings.setGeometry(reader.rect());
            settings.showPageSpacingChoices(1, 0, [&](int, int) { ++edits; });
            previous = settings.sheet->findChild<QPushButton *>(
                    "settingsVerticalSpacingScope_protection");
            require(previous, "Missing spacing scope control");
            previous->click();
            require(edits == 1, "The active styling sheet did not receive an edit");
            settings.dismissSheet();
            settings.showPageSpacingChoices(1, 0, [&](int, int) { ++edits; });
            if (previous)
                previous->click();
            require(edits == 1, "An old styling control changed a reopened draft");
            settings.dismissSheet();
        }
        if (previous)
            previous->click();
        require(edits == 1, "A styling edit reached a destroyed panel");
    }
    {
        kobalt::reader::SettingsPanel settings(&reader, {});
        settings.setGeometry(reader.rect());
        settings.show();
        auto *tab = settings.findChild<QPushButton *>("settingsDisplay");
        auto *title = settings.findChild<QLabel *>("settingsTitle");
        const auto label = kobalt::strings::get("settings.display");
        require(tab && title && tab->text() == label.toUpper() && !tab->icon().isNull(),
                "Display rail tab lost its uppercase label or icon");
        settings.fitContent({ kobalt::ui::px(720), reader.height() });
        require(tab->text() == label && title->text() == label && !tab->icon().isNull(),
                "Narrow settings lost the original section name or icon");
        settings.fitContent({ kobalt::ui::px(1440), reader.height() });
        require(tab->text() == label.toUpper() && !tab->icon().isNull(),
                "Restoring the rail lost the uppercase label or icon");
    }
    {
        kobalt::reader::SettingsPanel settings(&reader, {});
        settings.setGeometry(reader.rect());
        settings.show();
        app.processEvents();
        const auto sampleHeight = [&settings](const char *name) {
            auto *option = settings.sheet->findChild<QWidget *>(name);
            require(option && option->isVisible(), "Dictionary size preview is missing");
            const auto image = option->grab().toImage().convertToFormat(QImage::Format_RGB32);
            int first = image.height(), last = -1;
            for (int y = 4; y < image.height() - 4; ++y)
                for (int x = image.width() / 2; x < image.width() - 4; ++x)
                    if (qGray(image.pixel(x, y)) < 80) {
                        first = qMin(first, y);
                        last = qMax(last, y);
                    }
            return last >= first ? last - first + 1 : 0;
        };
        for (const auto &family :
             { kobalt::ui::interfaceFont().family(), kobalt::ui::brandFont(30).family() }) {
            settings.showDictionaryFontSizes(100, family, true, [](int) { });
            app.processEvents();
            const int small = sampleHeight("settingsDictionaryFontSize80");
            require(small > 0 && sampleHeight("settingsDictionaryFontSize140") > small,
                    "Dictionary size previews do not draw the selected text sizes");
            auto *option = settings.sheet->findChild<QWidget *>("settingsDictionaryFontSize140");
            auto *preview = option->findChild<QWidget *>("settingsDictionaryFontPreview140");
            require(preview && option->rect().contains(preview->geometry()),
                    "Extra large dictionary preview escapes its row");
            for (int percent : { 80, 100, 120, 140 }) {
                auto *choice = settings.sheet->findChild<QAbstractButton *>(
                        QString("settingsDictionaryFontSize%1").arg(percent));
                require(choice
                                && choice->text()
                                        == kobalt::reader::ThemingPage::dictionaryFontSizeLabel(
                                                percent),
                        "Standard interface text lost the dictionary size label");
                require(choice->accessibleName()
                                == kobalt::reader::ThemingPage::dictionaryFontSizeLabel(percent),
                        "Dictionary size choice lost its accessible name");
                auto *sample = settings.sheet->findChild<QWidget *>(
                        QString("settingsDictionaryFontPreview%1").arg(percent));
                auto *label = sample->findChild<QLabel *>();
                require(label, "Dictionary preview has no sample label");
                const int textWidth =
                        qCeil(QFontMetricsF(label->font()).horizontalAdvance(label->text()));
                require(label->width() >= textWidth, "Dictionary preview elides its sample text");
                const auto pixels = sample->grab().toImage().convertToFormat(QImage::Format_RGB32);
                QRect ink;
                for (int y = 0; y < pixels.height(); ++y)
                    for (int x = 0; x < pixels.width(); ++x)
                        if (qGray(pixels.pixel(x, y)) < 80)
                            ink |= QRect(x, y, 1, 1);
                require(!ink.isEmpty(), "Dictionary preview has no painted text");
                const auto bounds =
                        QRect(sample->mapTo(sample->parentWidget(), ink.topLeft()), ink.size());
                require(qAbs(bounds.top()
                             - (sample->parentWidget()->height() - bounds.bottom() - 1))
                                <= 2,
                        "Dictionary preview ink is not centered vertically in its row");
                require(ink.left() >= kobalt::ui::px(8) && ink.top() >= kobalt::ui::px(8)
                                && pixels.width() - ink.right() - 1 >= kobalt::ui::px(8)
                                && pixels.height() - ink.bottom() - 1 >= kobalt::ui::px(8),
                        "Dictionary preview ink has insufficient padding");
            }
            settings.dismissSheet();
        }
        const auto savedScale = kobalt::ui::textScale();
        const auto savedSize = reader.size();
        for (const auto &size : { QSize(1072, 1448), QSize(720, 1600), QSize(1600, 720) }) {
            reader.resize(size);
            const bool phone = size != QSize(1072, 1448);
            for (qreal scale : { 1.0, 1.25 }) {
                kobalt::ui::setLargeText(scale);
                settings.showDictionaryFontSizes(100, {}, false, [](int) { });
                app.processEvents();
                const QStringList shortNames{ "S", "M", "L", "XL" };
                int index = 0;
                for (int percent : { 80, 100, 120, 140 }) {
                    auto *choice = settings.sheet->findChild<QAbstractButton *>(
                            QString("settingsDictionaryFontSize%1").arg(percent));
                    const auto name = kobalt::reader::ThemingPage::dictionaryFontSizeLabel(percent);
                    const auto shown = phone || scale > 1 ? shortNames[index] : name;
                    require(choice && choice->text() == shown,
                            "Dictionary size label does not match the screen and interface text size");
                    require(choice->accessibleName() == name,
                            "Dictionary size choice lost its full accessible name");
                    ++index;
                }
                settings.dismissSheet();
            }
        }
        reader.resize(savedSize);
        kobalt::ui::setLargeText(savedScale);
        int paragraphCommits = 0, chosenGap = -2, chosenIndent = -2;
        settings.showParagraphAdjustments(-1, 60, false, [&](int gap, int indent, bool) {
            ++paragraphCommits;
            chosenGap = gap;
            chosenIndent = indent;
        });
        app.processEvents();
        auto *indent = static_cast<kobalt::ui::SettingSlider *>(
                settings.sheet->findChild<QSlider *>("settingsParagraphIndentSlider"));
        auto *gap = static_cast<kobalt::ui::SettingSlider *>(
                settings.sheet->findChild<QSlider *>("settingsParagraphSpacingSlider"));
        require(indent && gap, "Paragraph adjustment sliders are missing");
        const int inset = kobalt::ui::metrics::control::sliderInset;
        const auto xAt = [inset](kobalt::ui::SettingSlider *control, double position) {
            return inset + qRound((control->width() - 2 * inset) * position);
        };
        const auto mouse = [](kobalt::ui::SettingSlider *control, QEvent::Type type, int x) {
            const QPointF local(x, control->height() / 2),
                    global = control->mapToGlobal(local.toPoint());
            QMouseEvent event(type, local, global,
                              type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                              type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                              Qt::NoModifier);
            QApplication::sendEvent(control, &event);
        };
        const QVector<int> indentStops{ -1, 0, 25, 50, 75, 100, 125, 150, 175, 200, 300 };
        const QVector<double> indentPositions{ 0,     .25,  .3125, .375, .4375, .5,
                                               .5625, .625, .6875, .75,  1 };
        for (int i = 0; i < indentStops.size(); ++i) {
            const int before = paragraphCommits;
            indent->setValue(60);
            const int x = xAt(indent, indentPositions[i]);
            mouse(indent, QEvent::MouseButtonPress, x);
            require(indent->value() == indentStops[i] && paragraphCommits == before,
                    "Indent drag missed a hidden quarter stop or committed before release");
            mouse(indent, QEvent::MouseButtonRelease, x);
            require(paragraphCommits == before + 1 && chosenIndent == indentStops[i]
                            && chosenGap == -1,
                    "Indent release did not commit once with the unchanged Publisher gap");
        }
        // Sweep both ways to reject extra subdivisions, including above 200%.
        for (const bool reverse : { false, true }) {
            QVector<int> visited;
            const int before = paragraphCommits;
            const int span = indent->width() - 2 * inset;
            mouse(indent, QEvent::MouseButtonPress, reverse ? indent->width() : 0);
            for (int offset = 0; offset <= span; ++offset) {
                mouse(indent, QEvent::MouseMove, inset + (reverse ? span - offset : offset));
                if (visited.isEmpty() || visited.last() != indent->value())
                    visited.append(indent->value());
            }
            auto expected = indentStops;
            if (reverse)
                std::reverse(expected.begin(), expected.end());
            require(visited == expected && paragraphCommits == before,
                    "Indent drag added stops, skipped quarter stops or committed a draft");
            mouse(indent, QEvent::MouseButtonRelease, reverse ? 0 : indent->width());
        }
        for (const bool hide : { false, true }) {
            indent->setValue(60);
            const int before = paragraphCommits;
            mouse(indent, QEvent::MouseButtonPress, xAt(indent, .375));
            if (hide) {
                indent->hide();
                indent->show();
            } else {
                QEvent cancel(QEvent::TouchCancel);
                QApplication::sendEvent(indent, &cancel);
            }
            mouse(indent, QEvent::MouseButtonRelease, xAt(indent, .375));
            require(indent->value() == 60 && paragraphCommits == before,
                    "Abandoned indent drag lost its fine value or committed");
        }
        QPointingDevice touchDevice("indentation test", 1, QInputDevice::DeviceType::TouchScreen,
                                    QPointingDevice::PointerType::Finger,
                                    QInputDevice::Capability::Position, 2, 0);
        const auto touch = [&](kobalt::ui::SettingSlider *control, QEvent::Type type,
                               QPoint position, bool secondFinger = false) {
            const auto state = type == QEvent::TouchBegin ? QEventPoint::Pressed
                    : type == QEvent::TouchEnd            ? QEventPoint::Released
                                                          : QEventPoint::Updated;
            QEventPoint point(0, state, position, control->mapToGlobal(position));
            QMutableEventPoint::setPosition(point, position);
            QList<QEventPoint> points{ point };
            if (secondFinger)
                points.append(QEventPoint(1, QEventPoint::Pressed, position,
                                          control->mapToGlobal(position)));
            QTouchEvent event(type, &touchDevice, Qt::NoModifier, points);
            QApplication::sendEvent(control, &event);
        };
        for (int i = 0; i < indentStops.size(); ++i) {
            indent->setValue(60);
            const int before = paragraphCommits;
            const QPoint point(xAt(indent, indentPositions[i]), indent->height() / 2);
            touch(indent, QEvent::TouchBegin, point);
            require(indent->value() == indentStops[i] && paragraphCommits == before,
                    "Touch indent drag differs from mouse snapping");
            touch(indent, QEvent::TouchEnd, point);
            require(paragraphCommits == before + 1 && chosenIndent == indentStops[i],
                    "Touch indent release did not commit its stop once");
        }
        indent->setValue(60);
        const int beforeTouchCancel = paragraphCommits;
        const QPoint quarter(xAt(indent, .3125), indent->height() / 2);
        const QPoint half(xAt(indent, .375), indent->height() / 2);
        touch(indent, QEvent::TouchBegin, quarter);
        touch(indent, QEvent::TouchUpdate, half);
        require(indent->value() == 50 && paragraphCommits == beforeTouchCancel,
                "Touch movement did not reach a hidden stop without committing");
        QTouchEvent touchCancel(QEvent::TouchCancel, &touchDevice);
        QApplication::sendEvent(indent, &touchCancel);
        touch(indent, QEvent::TouchEnd, half);
        require(indent->value() == 60 && paragraphCommits == beforeTouchCancel,
                "Cancelled touch drag lost its fine value or committed");
        touch(indent, QEvent::TouchBegin, quarter);
        touch(indent, QEvent::TouchUpdate, half, true);
        touch(indent, QEvent::TouchEnd, half);
        require(indent->value() == 60 && paragraphCommits == beforeTouchCancel,
                "Multi-touch indent drag lost its fine value or committed");
        indent->setValue(60);
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentMore")->click();
        require(chosenIndent == 61, "Indent plus did not keep one-percent adjustment");
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentLess")->click();
        require(chosenIndent == 60, "Indent minus snapped instead of adjusting one percent");
        indent->setValue(0);
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentLess")->click();
        require(chosenIndent == -1, "Indent minus did not reach Publisher");
        settings.sheet->findChild<QPushButton *>("settingsParagraphIndentMore")->click();
        require(chosenIndent == 0, "Indent plus did not leave Publisher at zero");
        const QVector<int> gapStops{ -1, 0, 25, 50, 75, 100, 125, 150, 175, 200 };
        const QVector<double> gapPositions{ 0, .2, .3, .4, .5, .6, .7, .8, .9, 1 };
        for (int i = 0; i < gapStops.size(); ++i) {
            const QPoint point(xAt(gap, gapPositions[i]), gap->height() / 2);
            for (const bool useTouch : { false, true }) {
                gap->setValue(60);
                const int before = paragraphCommits;
                if (useTouch)
                    touch(gap, QEvent::TouchBegin, point);
                else
                    mouse(gap, QEvent::MouseButtonPress, point.x());
                require(gap->value() == gapStops[i] && paragraphCommits == before,
                        "Paragraph gap missed a quarter stop or committed before release");
                if (useTouch)
                    touch(gap, QEvent::TouchEnd, point);
                else
                    mouse(gap, QEvent::MouseButtonRelease, point.x());
                require(chosenGap == gapStops[i] && chosenIndent == 0
                                && paragraphCommits == before + 1,
                        "Paragraph gap release did not commit once with unchanged indentation");
            }
        }
        for (const bool reverse : { false, true }) {
            QVector<int> visited;
            const int before = paragraphCommits;
            const int span = gap->width() - 2 * inset;
            mouse(gap, QEvent::MouseButtonPress, reverse ? gap->width() : 0);
            for (int offset = 0; offset <= span; ++offset) {
                mouse(gap, QEvent::MouseMove, inset + (reverse ? span - offset : offset));
                if (visited.isEmpty() || visited.last() != gap->value())
                    visited.append(gap->value());
            }
            auto expected = gapStops;
            if (reverse)
                std::reverse(expected.begin(), expected.end());
            require(visited == expected && paragraphCommits == before,
                    "Paragraph gap drag skipped quarter stops or committed a draft");
            mouse(gap, QEvent::MouseButtonRelease, reverse ? 0 : gap->width());
        }
        gap->setValue(60);
        const int beforeGapCancel = paragraphCommits;
        const QPoint gapQuarter(xAt(gap, .3), gap->height() / 2);
        touch(gap, QEvent::TouchBegin, gapQuarter);
        QTouchEvent gapCancel(QEvent::TouchCancel, &touchDevice);
        QApplication::sendEvent(gap, &gapCancel);
        touch(gap, QEvent::TouchEnd, gapQuarter);
        require(gap->value() == 60 && paragraphCommits == beforeGapCancel,
                "Cancelled paragraph gap drag lost its fine value or committed");
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingMore")->click();
        require(chosenGap == 61, "Paragraph gap plus did not keep one-percent adjustment");
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingLess")->click();
        require(chosenGap == 60, "Paragraph gap minus snapped instead of adjusting one percent");
        gap->setValue(0);
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingLess")->click();
        require(chosenGap == -1, "Paragraph gap minus did not reach Publisher");
        settings.sheet->findChild<QPushButton *>("settingsParagraphSpacingMore")->click();
        require(chosenGap == 0, "Paragraph gap plus did not leave Publisher at zero");
        // Compare complete rail and label pixels with the original visible stops.
        for (auto *control : { indent, gap }) {
            for (const bool dark : { false, true }) {
                QPalette colors = control->palette();
                colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
                colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
                control->setPalette(colors);
                control->setValue(60);
                const auto withStops = control->grab().toImage();
                kobalt::ui::SettingSlider original(nullptr, -1, control->maximum());
                const bool isIndent = control == indent;
                const QVector<int> visible = isIndent ? QVector<int>{ -1, 0, 100, 200, 300 }
                                                      : QVector<int>{ -1, 0, 50, 100, 150, 200 };
                const QStringList labels = isIndent
                        ? QStringList{ kobalt::strings::get("reader.publisher_spacing"), "0",
                                       "100%", "200%", "300%" }
                        : QStringList{ kobalt::strings::get("reader.publisher_spacing"),
                                       "0",
                                       "50%",
                                       "100%",
                                       "150%",
                                       "200%" };
                original.setMarkers(visible, kobalt::ui::SettingSlider::MarkerMode::Stops);
                original.setMarkerLabels(labels);
                original.setPalette(colors);
                original.resize(control->size());
                original.setValue(60);
                require(original.grab().toImage() == withStops,
                        "Paragraph slider differs from the original visible markers and labels");
                control->setAdditionalStops({});
                require(control->grab().toImage() == withStops,
                        "Hidden paragraph stops moved the handle, visible ticks or labels, or drew extra marks");
                control->setAdditionalStops(isIndent ? QVector<int>{ 25, 50, 75, 125, 150, 175 }
                                                     : QVector<int>{ 25, 75, 125, 175 });
                const int markerY = kobalt::ui::metrics::control::sliderLabelHeight
                        + kobalt::ui::metrics::control::sliderMarkerTop
                        + kobalt::ui::metrics::control::sliderMarkerHeight / 2;
                for (int i = 0; i < visible.size(); ++i)
                    require(qGray(withStops.pixel(xAt(control, double(i) / (visible.size() - 1)),
                                                  markerY))
                                    == (dark ? 255 : 0),
                            "Paragraph visible ticks no longer use the original equal spacing");
                for (double position :
                     (isIndent ? QVector<double>{ .3125, .375, .4375, .5625, .625, .6875 }
                               : QVector<double>{ .3, .5, .7, .9 }))
                    require(qGray(withStops.pixel(xAt(control, position), markerY))
                                    == (dark ? 0 : 255),
                            "Hidden paragraph stop drew a visible tick");
            }
        }
        settings.dismissSheet();
    }
}
