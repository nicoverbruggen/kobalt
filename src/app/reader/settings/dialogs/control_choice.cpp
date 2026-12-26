#include "control_choice.h"
#include "platform/api/reader_host_services.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/modal_content.h"
#include <QKeyEvent>
#include <QVBoxLayout>
#include "app/reader/settings/choice_labels.h"
#include "settings/features.h"
#include "settings/preferences.h"
#include "support/strings.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/rows/list_header.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/metrics.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;

pageButtons::Buttons heldButtonControls(const ReaderHardware &hardware)
{
    auto buttons = hardware.buttonControls
            ? pageButtons::held(hardware.buttonControls(),
                                hardware.pageButtonsRotated && hardware.pageButtonsRotated())
            : pageButtons::Buttons{};
    if (!hardware.pageButtonDirection)
        return buttons;
    for (auto &button : buttons) {
        QKeyEvent event(QEvent::KeyPress, button.key, Qt::NoModifier);
        const int nativeDirection = hardware.pageButtonDirection(&event);
        if (nativeDirection)
            button.defaultDirection = nativeDirection;
    }
    return buttons;
}

namespace {
struct ChoiceOption
{
    QString name, label, description;
    bool enabled = true;
};

ui::ModalOverlay *navigationSheet(QWidget *parent, const QJsonObject &preferences, bool buttons,
                                  ControlChosen chosen)
{
    QVector<ChoiceOption> options;
    QVector<pageNavigation::Mode> modes;
    int current = -1;
    for (const auto mode : pageNavigation::modes) {
        if (mode == pageNavigation::Mode::ButtonsOnly && !buttons)
            continue;
        const bool needsSwipes =
                pageNavigation::tapLayout(preferences) == tapZones::Layout::OneHanded
                && !pageNavigation::swipes(mode);
        if (mode == pageNavigation::mode(preferences, buttons))
            current = options.size();
        modes.append(mode);
        options.append({ "navigation_" + pageNavigation::value(mode),
                         controlLabels::navigation(mode),
                         needsSwipes ? strings::get("settings.navigation_needs_swipes")
                                     : navigationExplanation(mode),
                         !needsSwipes });
    }
    const auto sheet = ui::makeChoiceSheet(
            parent, "settingsPageNavigation", strings::get("settings.page_navigation"),
            strings::get("settings.navigation_menu_hint"), "settingsPageNavigationTitle",
            "settingsPageNavigationHint");
    // Leave room for the section strips on short landscape screens. Text still
    // determines each row's height when it needs more than this compact minimum.
    if (parent->width() > parent->height())
        sheet.list->setMinimumRowHeight(metrics::settings::optionHeight);
    for (const auto &option : options)
        sheet.list->add(option.name, option.label, option.description)->setEnabled(option.enabled);
    sheet.list->setCurrent(current);
    sheet.list->chosen = [chosen, modes](int index) {
        chosen(pageNavigation::preferenceKey, pageNavigation::value(modes[index]));
    };
    auto *card = sheet.overlay->card();
    // Each header pages with its controls on short screens.
    const auto section = [card](const QString &caption, const QString &name, QWidget *control) {
        card->rows()->removeWidget(control);
        auto *group = new QWidget(card);
        auto *rows = new QVBoxLayout(group);
        rows->setContentsMargins(0, 0, 0, 0);
        rows->setSpacing(0);
        auto *header = new ui::ListHeader(group);
        header->setObjectName(name);
        header->setShaded(true);
        header->setCaptions(caption.toUpper());
        header->setFixedHeight(header->sizeHint().height());
        rows->addWidget(header);
        rows->addWidget(control);
        card->rows()->addWidget(group);
    };
    section(strings::get("settings.navigation_choice"), "navigationChoiceSection", sheet.list);
    auto *reverse =
            new ui::DescribedOption(strings::get("settings.reverse_swipe_direction"),
                                    strings::get("settings.reverse_swipe_direction_hint"), card);
    reverse->setObjectName("reverseSwipeDirection");
    auto look = sheet.list->options().first()->presentation();
    look.indicator = ui::DescribedOption::Indicator::Square;
    look.dividers = {};
    reverse->setPresentation(look);
    reverse->setChecked(preferences.value(pageNavigation::reverseSwipesKey).toBool());
    // Direction is independent of the navigation mode, including when swipes are disabled.
    QObject::connect(reverse, &QCheckBox::clicked, reverse,
                     [chosen](bool checked) { chosen(pageNavigation::reverseSwipesKey, checked); });
    section(strings::get("settings.swipe_direction"), "swipeDirectionSection", reverse);
    const int width = qMin<int>(metrics::notice::cardWidth,
                                parent->width() - 2 * metrics::notice::sideClearance);
    card->fitToWidth(width);
    sheet.overlay->centerCard();
    return sheet.overlay;
}

} // namespace

ui::ModalOverlay *controlChoice(QWidget *parent, ControlsPage::Row row,
                                const QJsonObject &preferences,
                                const QJsonObject &featurePreferences, bool buttons,
                                ControlChosen chosen)
{
    using Row = ControlsPage::Row;
    const auto list = [parent, chosen](const QString &name, const QString &title,
                                       const QString &hint, const QVector<ChoiceOption> &options,
                                       int current, const QString &key,
                                       std::function<QJsonValue(int)> value) {
        const auto sheet =
                ui::makeChoiceSheet(parent, name, title, hint, name + "Title", name + "Hint");
        for (const auto &option : options)
            sheet.list->add(option.name, option.label, option.description)
                    ->setEnabled(option.enabled);
        if (current >= 0)
            sheet.list->setCurrent(current);
        sheet.list->chosen = [chosen, key, value](int index) { chosen(key, value(index)); };
        ui::fitChoiceSheet(sheet.overlay, sheet.list);
        return sheet.overlay;
    };
    switch (row) {
    case Row::PageNavigation:
        return navigationSheet(parent, preferences, buttons, chosen);
    case Row::LongPress: {
        QVector<ChoiceOption> options;
        int current = 0;
        for (const int duration : pageNavigation::longPressDurations) {
            if (duration == pageNavigation::longPressDuration(preferences))
                current = options.size();
            options.append({ QStringLiteral("settingsLongPress_%1").arg(duration),
                             strings::get("header_footer.milliseconds").arg(duration),
                             {} });
        }
        return list("settingsLongPress", strings::get("settings.long_press_duration"),
                    strings::get("settings.long_press_hint"), options, current,
                    pageNavigation::longPressKey, [](int index) {
                        return QJsonValue(pageNavigation::longPressDurations[index]);
                    });
    }
    case Row::ChapterGroups: {
        const QStringList modes{ "current", "all", "off" };
        QVector<ChoiceOption> options;
        for (const auto &mode : modes)
            options.append(
                    { "settingsChapterGroups_" + mode, controlLabels::chapterGroups(mode),
                      strings::get(mode == "off" ? "settings.chapter_groups_off_description"
                                           : mode == "all"
                                           ? "settings.chapter_groups_all_description"
                                           : "settings.chapter_groups_current_description") });
        return list("settingsChapterGroups", strings::get("settings.chapter_groups"),
                    strings::get("settings.chapter_groups_hint"), options,
                    modes.indexOf(preferences.value("chapter_groups").toString("current")),
                    "chapter_groups", [modes](int index) { return QJsonValue(modes[index]); });
    }
    case Row::TappableLinks: {
        const QStringList modes{ "footnotes", "all", "off" };
        QVector<ChoiceOption> options;
        for (const auto &mode : modes)
            options.append({ "settingsTappableLinks_" + mode, controlLabels::tappableLinks(mode),
                             tappableLinksDescription(mode) });
        return list("settingsTappableLinks", strings::get("settings.tappable_links"),
                    strings::get("settings.tappable_links_description"), options,
                    modes.indexOf(preferences.value("tappable_links").toString("footnotes")),
                    "tappable_links", [modes](int index) { return QJsonValue(modes[index]); });
    }
    case Row::FootnoteDetection: {
        return list(
                "settingsFootnoteDetection", strings::get("settings.footnote_detection"),
                strings::get("settings.footnote_detection_description"),
                { { "settingsFootnoteDetection_standard", controlLabels::footnoteDetection(false),
                    strings::get("settings.footnote_detection_standard_description") },
                  { "settingsFootnoteDetection_more", controlLabels::footnoteDetection(true),
                    strings::get("settings.footnote_detection_more_description") } },
                preferences.value(appearance::moreFootnotesKey).toBool() ? 1 : 0,
                appearance::moreFootnotesKey, [](int index) { return QJsonValue(index == 1); });
    }
    case Row::AnnotationInteraction: {
        const QStringList modes{ "toggle", "quick" };
        QVector<ChoiceOption> options;
        for (const auto &mode : modes)
            options.append(
                    { "settingsAnnotationInteraction_" + mode,
                      controlLabels::annotationInteraction(mode),
                      strings::get(
                              mode == "quick"
                                      ? "settings.annotation_interaction_quick_description"
                                      : "settings.annotation_interaction_toggle_description") });
        return list(
                "settingsAnnotationInteraction", strings::get("settings.annotation_interaction"),
                strings::get("settings.annotation_interaction_description"), options,
                modes.indexOf(preferences.value("annotation_interaction").toString("toggle")),
                "annotation_interaction", [modes](int index) { return QJsonValue(modes[index]); });
    }
    case Row::MenuView: {
        QVector<ChoiceOption> options;
        QVector<pageNavigation::MenuView> modes;
        int current = -1;
        for (const auto mode : pageNavigation::menuViews) {
            if ((mode == pageNavigation::MenuView::Seek
                 && !features::enabled(featurePreferences, features::Navigate))
                || (mode == pageNavigation::MenuView::Stats
                    && !features::enabled(featurePreferences, features::Stats)))
                continue;
            if (mode == pageNavigation::menuView(preferences))
                current = options.size();
            modes.append(mode);
            const auto label = mode == pageNavigation::MenuView::Minimal
                    ? strings::get("settings.menu_view_minimal_default")
                    : controlLabels::menuView(mode);
            options.append({ "menuView_" + pageNavigation::value(mode), label,
                             menuViewDescription(mode) });
        }
        return list("menuView", strings::get("settings.default_menu_view"),
                    strings::get("settings.default_menu_view_description"), options, current,
                    pageNavigation::menuViewKey,
                    [modes](int index) { return QJsonValue(pageNavigation::value(modes[index])); });
    }
    case Row::TapZones:
    case Row::HardwareButtons:
        break;
    }
    Q_UNREACHABLE();
}
} // namespace kobalt::reader
