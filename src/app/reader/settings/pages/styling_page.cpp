#include "styling_page.h"
#include "app/reader/settings/settings_check.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/settings_rows.h"
#include "settings/features.h"
#include "settings/typography.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
StylingPage::Draft StylingPage::Draft::load(const QJsonObject &state,
                                            const QJsonObject &preferences)
{
    Draft draft;
    draft.smartJustification = features::smartJustification(preferences);
    draft.wordSpacing = state.value("word_spacing").toInt(100);
    draft.tracking = state.value("justification_tracking").toInt(0);
    draft.hangingPunctuation = state.value("hanging_punctuation").toBool(false);
    draft.ruledLines = appearance::ruledLines(state.value("ruled_lines"));
    draft.ruledShade = appearance::ruledLinesShade(state.value("ruled_lines_shade"));
    draft.ruledWidth = appearance::ruledLinesWidth(state.value("ruled_lines_width"));
    draft.ruledOffset = appearance::ruledLinesOffset(state.value("ruled_lines_offset"));
    draft.widowsOrphans = state.value("widows_orphans").toString("publisher");
    draft.verticalSpacing = appearance::verticalSpacingMode(state.value("vertical_justification"));
    draft.verticalSpacingScope =
            appearance::verticalSpacingScope(state.value("vertical_spacing_scope"));
    draft.paragraphSpacing = appearance::paragraphSpacing(preferences.value("paragraph_spacing"));
    draft.paragraphIndent = appearance::paragraphIndent(preferences.value("paragraph_indent"));
    draft.skipOpeningIndent = preferences.value("paragraph_indent_skip_opening").toBool(true);
    draft.normalization = appearance::normalizationSettings(preferences);
    draft.normalization[appearance::normalizationPresetKey] =
            appearance::normalizationPreset(preferences);
    return draft;
}

void StylingPage::Draft::restoreDefaults()
{
    smartJustification = false;
    verticalSpacing = "off";
    verticalSpacingScope = "all";
    paragraphSpacing = -1;
    paragraphIndent = -1;
    skipOpeningIndent = true;
    ruledLines = "off";
    ruledShade = "medium";
    ruledWidth = "column";
    ruledOffset = 0;
    normalization = appearance::normalizationPresetSettings("recommended");
}

StylingPage::Values StylingPage::Draft::captions() const
{
    return { appearance::normalizationPreset(normalization),
             wordSpacing,
             paragraphSpacing,
             paragraphIndent,
             tracking,
             smartJustification,
             hangingPunctuation,
             ruledLines,
             widowsOrphans,
             verticalSpacing };
}

int StylingPage::Draft::choice(Feature feature) const
{
    switch (feature) {
    case Feature::ParagraphSpacing:
    case Feature::WordSpacing:
        return 0;
    case Feature::Justification:
        return smartJustification ? 1 : 0;
    case Feature::Tracking:
        return tracking == 15 ? 2 : tracking == 5 ? 1 : 0;
    case Feature::HangingPunctuation:
        return hangingPunctuation ? 1 : 0;
    case Feature::RuledLines:
        return ruledLines == "dotted" ? 2 : ruledLines == "solid" ? 1 : 0;
    case Feature::Pagination:
        return widowsOrphans == "allow" ? 2 : widowsOrphans == "avoid" ? 1 : 0;
    case Feature::VerticalSpacing:
        return verticalSpacing == "expand" ? 2 : verticalSpacing == "center" ? 1 : 0;
    }
    return 0;
}

void StylingPage::Draft::applyText(QJsonObject &settings) const
{
    settings["smart_justification"] = smartJustification;
    settings["word_spacing"] = wordSpacing;
    settings["paragraph_spacing"] = paragraphSpacing;
    settings["paragraph_indent"] = paragraphIndent;
    for (const auto *key : appearance::normalizationKeys)
        settings[key] = normalization.value(key);
    settings["justification_tracking"] = tracking;
    settings["hanging_punctuation"] = hangingPunctuation;
    settings["ruled_lines"] = ruledLines;
    settings["ruled_lines_shade"] = ruledShade;
    settings["ruled_lines_width"] = ruledWidth;
    settings["ruled_lines_offset"] = ruledOffset;
    settings["widows_orphans"] = widowsOrphans;
}

void StylingPage::Draft::applyToSample(QJsonObject &settings) const
{
    // Only the paragraph sample overrides the book's opening indent policy.
    applyText(settings);
    settings["vertical_justification"] = verticalSpacing;
    settings["vertical_spacing_scope"] = verticalSpacingScope;
}

void StylingPage::Draft::applyToPreferences(QJsonObject &next) const
{
    applyText(next);
    next["paragraph_indent_skip_opening"] = skipOpeningIndent;
    next["vertical_justification"] = verticalSpacing;
    next["vertical_spacing_scope"] = verticalSpacingScope;
    next[appearance::normalizationPresetKey] = appearance::normalizationPreset(normalization);
    next.remove("avoid_wasteful_styling");
}

void StylingPage::Draft::applyToBook(QJsonObject &settings, const QJsonObject &saved) const
{
    applyText(settings);
    settings["paragraph_indent_skip_opening"] = skipOpeningIndent;
    settings["vertical_justification"] = saved.value("vertical_justification");
    settings["vertical_spacing_scope"] = saved.value("vertical_spacing_scope");
}

void StylingPage::setJustificationAvailable(bool available)
{
    if (!available && current.smartJustification) {
        current.smartJustification = false;
        refreshSamples(int(Feature::Justification));
    }
    if (justificationButton) {
        justificationButton->setEnabled(available);
        justificationButton->setVisible(available);
    }
}

void StylingPage::chooseNormalization(QJsonObject value)
{
    current.normalization = std::move(value);
    refreshSamples();
}

void StylingPage::openChoice(SettingsPanel &panel, Feature feature, const QString &alignment)
{
    switch (feature) {
    case Feature::WordSpacing:
        panel.showAdvancedTextChoices(feature, current.wordSpacing, [this](int percent) {
            if (current.wordSpacing == percent)
                return;
            current.wordSpacing = percent;
            refreshSamples();
        });
        break;
    case Feature::ParagraphSpacing:
        panel.showParagraphAdjustments(current.paragraphSpacing, current.paragraphIndent,
                                       current.skipOpeningIndent,
                                       [this](int percent, int indent, bool skipOpening) {
                                           current.paragraphSpacing = percent;
                                           current.paragraphIndent = indent;
                                           current.skipOpeningIndent = skipOpening;
                                           refreshSamples();
                                       });
        break;
    case Feature::Justification:
        panel.showAdvancedTextChoices(feature, current.choice(feature), [this](int index) {
            current.smartJustification = index != 0;
            refreshSamples(int(Feature::Justification));
        });
        break;
    case Feature::Tracking:
        panel.showAdvancedTextChoices(
                feature, current.choice(feature),
                [this](int index) {
                    current.tracking = index == 2 ? 15 : index == 1 ? 5 : 0;
                    refreshSamples(int(Feature::Tracking));
                },
                alignment);
        break;
    case Feature::HangingPunctuation:
        panel.showAdvancedTextChoices(feature, current.choice(feature), [this](int index) {
            current.hangingPunctuation = index != 0;
            refreshSamples(int(Feature::HangingPunctuation));
        });
        break;
    case Feature::RuledLines: {
        const auto shades = appearance::ruledLinesShades();
        const QStringList widths{ "text", "column", "page" };
        const RuledLines choice{ render::RuledLines::Style(current.choice(feature)),
                                 render::RuledLines::Shade(shades.indexOf(current.ruledShade)),
                                 render::RuledLines::Width(widths.indexOf(current.ruledWidth)),
                                 current.ruledOffset };
        panel.showRuledLines(choice, [this, shades, widths](const RuledLines &next) {
            const auto shade = shades[int(next.shade)], width = widths[int(next.width)];
            // The samples show each style in the current shade, width and position.
            const bool sampled = shade == current.ruledShade && width == current.ruledWidth
                    && next.offset == current.ruledOffset;
            current.ruledLines = QStringList{ "off", "solid", "dotted" }.at(int(next.style));
            current.ruledShade = shade;
            current.ruledWidth = width;
            current.ruledOffset = next.offset;
            if (sampled)
                refreshSamples(int(Feature::RuledLines));
            else
                refreshSamples();
        });
        break;
    }
    case Feature::Pagination:
        panel.showAdvancedTextChoices(feature, current.choice(feature), [this](int index) {
            current.widowsOrphans = index == 2 ? "allow" : index == 1 ? "avoid" : "publisher";
            refreshSamples(int(Feature::Pagination));
        });
        break;
    case Feature::VerticalSpacing:
        panel.showPageSpacingChoices(
                current.choice(feature), current.verticalSpacingScope == "protection" ? 1 : 0,
                [this](int mode, int scope) {
                    const QString nextScope = scope ? "protection" : "all";
                    const bool scopeChanged = current.verticalSpacingScope != nextScope;
                    current.verticalSpacing = QStringList{ "off", "center", "expand" }.at(mode);
                    current.verticalSpacingScope = nextScope;
                    refreshSamples(scopeChanged ? -1 : int(Feature::VerticalSpacing));
                });
        break;
    }
}

void StylingPage::build(QWidget *content, std::function<void()> openNormalization)
{
    using settingsRows::section;
    using settingsRows::settingsOption;
    using ui::listAction;
    const auto request = [this](Feature feature) {
        return [this, feature] {
            if (requested)
                requested(feature);
        };
    };
    content->setObjectName("settingsStylingOptions");
    auto *rows = new QVBoxLayout(content);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    // Group line styling, paragraph layout and page spacing separately.
    section(content, rows, "settingsStylingAdvancedTextHeading",
            strings::get("settings.section_words_letters"));
    wordSpacingButton =
            listAction(content, rows, "settingsWordSpacing", strings::get("settings.word_spacing"),
                       request(Feature::WordSpacing), true);
    justificationButton = listAction(content, rows, "settingsJustification",
                                     strings::get("settings.justification"),
                                     request(Feature::Justification), true);
    justificationButton->setDescription(strings::get("settings.justification_summary"));
    trackingButton = listAction(content, rows, "settingsJustificationTracking",
                                strings::get("settings.justification_tracking"),
                                request(Feature::Tracking), true);
    hangingPunctuationButton = listAction(content, rows, "settingsHangingPunctuation",
                                          strings::get("settings.hanging_punctuation"),
                                          request(Feature::HangingPunctuation), true);
    hangingPunctuationButton->setDescription(strings::get("settings.hanging_punctuation_summary"));
    ruledLinesButton =
            listAction(content, rows, "settingsRuledLines", strings::get("settings.ruled_lines"),
                       request(Feature::RuledLines), true);
    ruledLinesButton->setDescription(strings::get("settings.ruled_lines_summary"));
    section(content, rows, "settingsStylingParagraphSpacingHeading",
            strings::get("settings.section_paragraphs"));
    paragraphSpacingButton = listAction(content, rows, "settingsParagraphSpacing",
                                        strings::get("settings.paragraph_spacing"),
                                        request(Feature::ParagraphSpacing), true);
    paragraphSpacingButton->setDescription(strings::get("settings.paragraph_spacing_summary"));
    widowsOrphansButton =
            listAction(content, rows, "settingsWidowsOrphans",
                       strings::get("settings.widows_orphans"), request(Feature::Pagination), true);
    section(content, rows, "settingsStylingVerticalSpacingHeading",
            strings::get("settings.section_page_breaks"));
    verticalSpacingButton = listAction(content, rows, "settingsVerticalSpacing",
                                       strings::get("settings.vertical_spacing_mode"),
                                       request(Feature::VerticalSpacing), true);
    verticalSpacingButton->setDescription(strings::get("settings.vertical_spacing_description"));
    section(content, rows, "settingsStylingNormalizationHeading",
            strings::get("reader.book_beautifier"));
    beautifierButton =
            listAction(content, rows, "settingsBeautifierSettings",
                       strings::get("reader.book_beautifier"), std::move(openNormalization), true);
    beautifierButton->setDescription(strings::get("settings.beautifier_summary"));
    section(content, rows, "settingsStylingAdvancedContentHeading",
            strings::get("settings.section_book_content"));
    hideNonlinearOption =
            settingsOption(content, "settingsHideNonlinearFragments",
                           strings::get("reader.hide_nonlinear_fragments"),
                           strings::get("settings.hide_nonlinear_fragments_description"));
    rows->addWidget(hideNonlinearOption);
    inpageFootnotesOption = settingsOption(content, "settingsInpageFootnotes",
                                           strings::get("settings.inpage_footnotes"),
                                           strings::get("settings.inpage_footnotes_description"));
    rows->addWidget(inpageFootnotesOption);
    for (const auto &[button, icon] :
         { std::pair{ beautifierButton, ui::ControlIcon::MagicWand },
           std::pair{ wordSpacingButton, ui::ControlIcon::SpreadHorizontal },
           std::pair{ paragraphSpacingButton, ui::ControlIcon::Paragraph },
           std::pair{ justificationButton, ui::ControlIcon::AlignJustify },
           std::pair{ trackingButton, ui::ControlIcon::TextT },
           std::pair{ hangingPunctuationButton, ui::ControlIcon::HangingPunctuation },
           std::pair{ ruledLinesButton, ui::ControlIcon::RuledLines },
           std::pair{ widowsOrphansButton, ui::ControlIcon::WidowsOrphans },
           std::pair{ verticalSpacingButton, ui::ControlIcon::SpreadVertical } }) {
        button->setIconVisible(true);
        ui::buttonIcon(button, icon);
    }
    hideNonlinearOption->setLeadingIcon(ui::ControlIcon::Hidden);
    inpageFootnotesOption->setLeadingIcon(ui::ControlIcon::Link);
    wordSpacingButton->setDescription(strings::get("settings.word_spacing_summary"));
    trackingButton->setDescription(strings::get("settings.justification_tracking_summary"));
    widowsOrphansButton->setDescription(strings::get("settings.widows_orphans_summary"));
    rows->addStretch(1);
}

void StylingPage::bindContent(SettingsCheck &hideNonlinear, SettingsCheck &inpageFootnotes)
{
    hideNonlinear.bind(hideNonlinearOption);
    inpageFootnotes.bind(inpageFootnotesOption);
}

QString StylingPage::paragraphSpacingLabel(int percent)
{
    return percent < 0 ? strings::get("reader.publisher_spacing") : strings::percentage(percent);
}

void StylingPage::setCaptions(const Values &values)
{
    beautifierButton->setCaption(
            strings::get(("settings.normalization_" + values.preset).toUtf8().constData())
                    .toUpper());
    justificationButton->setCaption(strings::get(values.smartJustification
                                                         ? "settings.justification_smart"
                                                         : "settings.justification_classic")
                                            .toUpper());
    wordSpacingButton->setCaption(strings::percentage(values.wordSpacing));
    paragraphSpacingButton->setCaption(strings::get("settings.paragraph_adjustments_value")
                                               .arg(paragraphSpacingLabel(values.paragraphSpacing),
                                                    paragraphSpacingLabel(values.paragraphIndent))
                                               .toUpper());
    const QString tracking = values.tracking == 15 ? "more"
            : values.tracking == 5                 ? "subtle"
                                                   : "off";
    trackingButton->setCaption(
            strings::get(("settings.justification_tracking_" + tracking).toUtf8().constData())
                    .toUpper());
    hangingPunctuationButton->setCaption(
            strings::get(values.hangingPunctuation ? "common.on" : "common.off").toUpper());
    ruledLinesButton->setCaption(
            strings::get(("settings.ruled_lines_" + values.ruledLines).toUtf8().constData())
                    .toUpper());
    widowsOrphansButton->setCaption(
            strings::get(("settings.widows_orphans_" + values.widowsOrphans).toUtf8().constData())
                    .toUpper());
    verticalSpacingButton->setCaption(
            strings::get(
                    ("settings.vertical_spacing_" + values.verticalSpacing).toUtf8().constData())
                    .toUpper());
}
} // namespace kobalt::reader
