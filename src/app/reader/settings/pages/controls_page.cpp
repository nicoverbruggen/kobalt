#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/described_option.h"
#include "controls_page.h"
#include "app/reader/settings/settings_rows.h"
#include "settings/preferences.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include <QVBoxLayout>

namespace kobalt::reader {
using settingsRows::section;
using settingsRows::settingsOption;

ControlsPage::Draft ControlsPage::Draft::load(const QJsonObject &preferences)
{
    return { preferences.value("edge_light_gestures").toBool(true),
             preferences.value("show_light_gesture_feedback").toBool(true),
             preferences.value("minimal_annotation_mode").toBool(false) };
}

void ControlsPage::Draft::applyToPreferences(QJsonObject &next) const
{
    next["edge_light_gestures"] = edgeLight;
    next["show_light_gesture_feedback"] = lightFeedback;
    next["minimal_annotation_mode"] = minimalAnnotation;
    next.remove(pageNavigation::barVisibleKey);
}

void ControlsPage::build(QWidget *controlsPage, bool lightSupported, bool screenBrightness,
                         bool warmthSupported)
{
    controlsPage->setObjectName("settingsControlsOptions");
    auto *controlsRows = new QVBoxLayout(controlsPage);
    controlsRows->setContentsMargins(0, 0, 0, 0);
    controlsRows->setSpacing(0);
    const auto add = [this, controlsPage, controlsRows](Row row, const char *name,
                                                        const QString &label,
                                                        ui::ControlIcon icon) {
        auto *button = ui::listAction(controlsPage, controlsRows, name, label, [this, row] {
            if (requested)
                requested(row);
        });
        rowButtons[int(row)] = button;
        button->setIconVisible(true);
        ui::buttonIcon(button, icon);
    };
    section(controlsPage, controlsRows, "settingsControlsNavigationHeading",
            strings::get("settings.section_navigation"));
    add(Row::PageNavigation, "settingsPageNavigation", strings::get("settings.page_navigation"),
        ui::ControlIcon::SpreadHorizontal);
    add(Row::HardwareButtons, "settingsButtonControls", strings::get("buttons.hardware_title"),
        ui::ControlIcon::HardwareButtons);
    add(Row::TapZones, "settingsTapZones", strings::get("settings.tap_zones"),
        ui::ControlIcon::HandTap);
    add(Row::LongPress, "settingsLongPress", strings::get("settings.long_press_duration"),
        ui::ControlIcon::ClockCountdown);
    section(controlsPage, controlsRows, "settingsControlsMenuHeading",
            strings::get("settings.section_reading_menu"));
    add(Row::MenuView, "settingsDefaultMenuView", strings::get("settings.default_menu_view"),
        ui::ControlIcon::Layout);
    section(controlsPage, controlsRows, "settingsControlsLinksHeading",
            strings::get("settings.section_links"));
    add(Row::TappableLinks, "settingsTappableLinks", strings::get("settings.tappable_links"),
        ui::ControlIcon::Link);
    add(Row::FootnoteDetection, "settingsFootnoteDetection",
        strings::get("settings.footnote_detection"), ui::ControlIcon::Note);
    annotationHeading = section(controlsPage, controlsRows, "settingsControlsAnnotationsHeading",
                                strings::get("settings.section_annotations"));
    add(Row::AnnotationInteraction, "settingsAnnotationInteraction",
        strings::get("settings.annotation_interaction"), ui::ControlIcon::Annotate);
    section(controlsPage, controlsRows, "settingsControlsChapterListHeading",
            strings::get("settings.section_chapter_list"));
    add(Row::ChapterGroups, "settingsChapterGroups", strings::get("settings.chapter_groups"),
        ui::ControlIcon::ChapterTree);
    navigationBarHeading =
            section(controlsPage, controlsRows, "settingsControlsNavigationBarHeading",
                    strings::get("settings.section_navigation_bar"));
    add(Row::NavigationBar, "settingsNavigationBarButtons",
        strings::get("settings.navigation_bar_buttons"), ui::ControlIcon::SearchAfter);
    minimalAnnotationOption =
            settingsOption(controlsPage, "settingsMinimalAnnotationMode",
                           strings::get("settings.minimal_annotation_mode"),
                           strings::get("settings.minimal_annotation_mode_description"));
    minimalAnnotationOption->hide();
    const bool screenWarmth = screenBrightness && warmthSupported;
    section(controlsPage, controlsRows, "settingsControlsLightHeading",
            strings::get(screenWarmth               ? "reader.brightness_and_warmth"
                                 : screenBrightness ? "light_panel.brightness"
                                                    : "settings.section_frontlight"));
    // The full label does not fit a six-inch screen once the interface text grows.
    const char *edgeLight = ui::textScale() > 1 ? "reader.edge_light_short" : "reader.edge_light";
    edgeLightOption = settingsOption(
            controlsPage, "settingsEdgeLight",
            strings::get(screenWarmth               ? "reader.edge_brightness_and_warmth"
                                 : screenBrightness ? "reader.edge_brightness"
                                                    : edgeLight),
            !lightSupported           ? strings::get("settings.unsupported_description")
                    : warmthSupported ? strings::get("settings.edge_light_description")
                                      : strings::get("settings.edge_brightness_description"));
    edgeLightOption->setEnabled(lightSupported);
    controlsRows->addWidget(edgeLightOption);
    lightGestureFeedbackOption = settingsOption(
            controlsPage, "settingsLightGestureFeedback",
            strings::get(screenWarmth ? "settings.brightness_and_warmth_gesture_feedback"
                                 : screenBrightness ? "settings.brightness_gesture_feedback"
                                                    : "settings.light_gesture_feedback"),
            strings::get("settings.light_gesture_feedback_description"));
    lightGestureFeedbackOption->setEnabled(lightSupported);
    controlsRows->addWidget(lightGestureFeedbackOption);
    edgeLightOption->setLeadingIcon(ui::ControlIcon::Light);
    lightGestureFeedbackOption->setLeadingIcon(ui::ControlIcon::Gauge);
    controlsRows->addStretch(1);
    setDraft(initial);
}

void ControlsPage::setDraft(Draft value)
{
    initial = value;
    if (!edgeLightOption)
        return;
    edgeLightOption->setChecked(value.edgeLight);
    lightGestureFeedbackOption->setChecked(value.lightFeedback);
    minimalAnnotationOption->setChecked(value.minimalAnnotation);
}

ControlsPage::Draft ControlsPage::draft() const
{
    if (!edgeLightOption)
        return initial;
    return { edgeLightOption->isChecked(), lightGestureFeedbackOption->isChecked(),
             minimalAnnotationOption->isChecked() };
}

void ControlsPage::showFeatures(bool navigate, bool annotations)
{
    if (!navigationBarHeading)
        return;
    navigationBarHeading->setVisible(navigate);
    rowButtons[int(Row::NavigationBar)]->setVisible(navigate);
    rowButtons[int(Row::AnnotationInteraction)]->setVisible(annotations);
    annotationHeading->setVisible(annotations);
}

void ControlsPage::setCaption(Row row, const QString &label)
{
    rowButtons[int(row)]->setCaption(label.toUpper());
}

namespace controlLabels {
QString barButtons(pageNavigation::BarButtons mode)
{
    return strings::get(mode == pageNavigation::BarButtons::Chapters
                                ? "settings.navigation_bar_chapters"
                                : "settings.navigation_bar_pages");
}

QString navigation(pageNavigation::Mode mode)
{
    switch (mode) {
    case pageNavigation::Mode::TapsAndSwipes:
        return strings::get("settings.navigation_taps_and_swipes");
    case pageNavigation::Mode::TapsOnly:
        return strings::get("settings.navigation_taps_only");
    case pageNavigation::Mode::SwipesOnly:
        return strings::get("settings.navigation_swipes_only");
    case pageNavigation::Mode::ButtonsOnly:
        return strings::get("settings.navigation_buttons_only");
    }
    return {};
}

QString tapZone(tapZones::Layout layout)
{
    switch (layout) {
    case tapZones::Layout::LeftRight:
        return strings::get("settings.tap_left_right");
    case tapZones::Layout::Reversed:
        return strings::get("settings.tap_reversed");
    case tapZones::Layout::TopBottom:
        return strings::get("settings.tap_top_bottom");
    case tapZones::Layout::OneHanded:
        return strings::get("settings.tap_one_handed");
    }
    return {};
}

QString menuView(pageNavigation::MenuView mode)
{
    switch (mode) {
    case pageNavigation::MenuView::Seek:
        return strings::get("settings.menu_view_seek");
    case pageNavigation::MenuView::Stats:
        return strings::get("settings.menu_view_stats");
    case pageNavigation::MenuView::Minimal:
        return strings::get("settings.menu_view_minimal");
    case pageNavigation::MenuView::Standard:
        return strings::get("settings.menu_view_standard");
    }
    return {};
}

QString tappableLinks(const QString &mode)
{
    return strings::get(mode == "footnotes"     ? "settings.tappable_links_footnotes"
                                : mode == "all" ? "settings.tappable_links_all"
                                                : "settings.tappable_links_off");
}

QString footnoteDetection(bool more)
{
    return strings::get(more ? "settings.footnote_detection_more"
                             : "settings.footnote_detection_standard");
}

QString annotationInteraction(const QString &mode)
{
    return strings::get(mode == "quick" ? "settings.annotation_interaction_quick"
                                        : "settings.annotation_interaction_toggle");
}

QString chapterGroups(const QString &mode)
{
    return strings::get(mode == "off"           ? "settings.chapter_groups_off"
                                : mode == "all" ? "settings.chapter_groups_all"
                                                : "settings.chapter_groups_current");
}
} // namespace controlLabels

void ControlsPage::showCaptions(const QJsonObject &preferences, bool pageButtons,
                                const std::function<void()> &showNavigationBar)
{
    showPageNavigation(preferences, pageButtons);
    showTapZones(preferences);
    showLongPress(pageNavigation::longPressDuration(preferences));
    showTappableLinks(preferences);
    showFootnoteDetection(preferences);
    showAnnotationInteraction(preferences);
    showNavigationBar();
    showChapterGroups(preferences);
    showMenuView(preferences);
}

void ControlsPage::showPageNavigation(const QJsonObject &preferences, bool pageButtons)
{
    setCaption(Row::PageNavigation,
               controlLabels::navigation(pageNavigation::mode(preferences, pageButtons)));
}

void ControlsPage::showTapZones(const QJsonObject &preferences)
{
    setCaption(Row::TapZones, controlLabels::tapZone(pageNavigation::tapLayout(preferences)));
}

void ControlsPage::showLongPress(int duration)
{
    setCaption(Row::LongPress, strings::get("header_footer.milliseconds").arg(duration));
}

void ControlsPage::showTappableLinks(const QJsonObject &preferences)
{
    setCaption(Row::TappableLinks,
               controlLabels::tappableLinks(
                       preferences.value("tappable_links").toString("footnotes")));
}

void ControlsPage::showFootnoteDetection(const QJsonObject &preferences)
{
    setCaption(Row::FootnoteDetection,
               controlLabels::footnoteDetection(
                       preferences.value(appearance::moreFootnotesKey).toBool()));
}

void ControlsPage::showAnnotationInteraction(const QJsonObject &preferences)
{
    setCaption(Row::AnnotationInteraction,
               controlLabels::annotationInteraction(
                       preferences.value("annotation_interaction").toString("toggle")));
}

void ControlsPage::showNavigationBar(pageNavigation::BarButtons mode)
{
    setCaption(Row::NavigationBar, controlLabels::barButtons(mode));
}

void ControlsPage::showChapterGroups(const QJsonObject &preferences)
{
    setCaption(Row::ChapterGroups,
               controlLabels::chapterGroups(preferences.value("chapter_groups").toString()));
}

void ControlsPage::showMenuView(const QJsonObject &preferences)
{
    setCaption(Row::MenuView, controlLabels::menuView(pageNavigation::menuView(preferences)));
}

QString controlLabels::actionLabel(int direction)
{
    return strings::get(direction < 0           ? "buttons.previous"
                                : direction > 0 ? "buttons.next"
                                                : "buttons.none");
}

void ControlsPage::updateButtonControls(const pageButtons::Buttons &buttons,
                                        const QJsonObject &preferences)
{
    auto *buttonControlsButton = rowButtons[int(Row::HardwareButtons)];
    buttonControlsButton->setVisible(!buttons.isEmpty());
    buttonControlsButton->setEnabled(!buttons.isEmpty());
    QStringList actions;
    for (const auto &button : buttons)
        actions.append(controlLabels::actionLabel(
                pageButtons::direction(preferences, button.id, button.defaultDirection)));
    buttonControlsButton->setCaption(actions.join(" / ").toUpper());
}

} // namespace kobalt::reader
