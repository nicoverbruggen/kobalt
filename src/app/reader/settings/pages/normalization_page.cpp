#include "normalization_page.h"
#include "app/reader/settings/settings_rows.h"
#include "settings/typography.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/panel.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QButtonGroup>
#include <QPushButton>
#include <QVariant>
#include <QVBoxLayout>
#include <vector>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
using settingsRows::section;
using settingsRows::segmentButton;
using settingsRows::settingsOption;

void NormalizationPage::build(QWidget *page, QWidget *viewport,
                              const std::function<void(QWidget *)> &widgetCreated)
{
    page->setObjectName("settingsNormalizationOptions");
    auto *rows = new QVBoxLayout(page);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);

    // Only the rules move when the pager changes pages.
    presetBox = new ui::Panel(viewport);
    presetBox->setDividers(Qt::BottomEdge);
    auto *presetRows = new QVBoxLayout(presetBox);
    presetRows->setContentsMargins(0, 0, 0, ui::metrics::control::border);
    presetRows->setSpacing(0);
    section(presetBox, presetRows, "settingsNormalizationPresetHeading",
            strings::get("settings.normalization_preset"));
    auto *presetRow = new QWidget(presetBox);
    auto *presetLayout = new QVBoxLayout(presetRow);
    presetLayout->setContentsMargins(chrome::inset, chrome::inset, chrome::inset, chrome::inset);
    presetLayout->setSpacing(ui::px(12));
    auto *segments = new QHBoxLayout;
    segments->setContentsMargins(0, 0, 0, 0);
    segments->setSpacing(0);
    presetLayout->addLayout(segments);
    presets = new QButtonGroup(presetBox);
    const QStringList presetNames{ "recommended", "full", "custom" };
    const QStringList presetObjects{ "settingsNormalizationRecommended",
                                     "settingsNormalizationFull", "settingsNormalizationCustom" };
    for (int i = 0; i < presetNames.size(); ++i) {
        auto *button = segmentButton(
                presetRow, segments, presets, presetObjects[i],
                strings::get(("settings.normalization_" + presetNames[i]).toUtf8().constData()));
        presets->setId(button, i);
        QObject::connect(button, &QPushButton::clicked, page, [this, presetNames, i] {
            auto next = draft;
            if (i < 2)
                next = appearance::normalizationPresetSettings(presetNames[i]);
            else
                next[appearance::normalizationPresetKey] = QStringLiteral("custom");
            choose(next);
        });
    }
    presets->buttons().last()->setProperty("segment_last", true);
    auto *note = new ui::InterfaceLabel(strings::get("settings.beautifier_description"), presetRow);
    note->setObjectName("settingsNormalizationNote");
    note->setWordWrap(true);
    ui::setTreeLook(note, ui::looks::font(chrome::descriptionText).inked(ui::Tone::Note));
    presetLayout->addWidget(note);
    presetRows->addWidget(presetRow);
    presetBox->hide();
    if (widgetCreated)
        widgetCreated(presetBox);

    using Branch = ui::DescribedOption::IconBranch;

    struct Rule
    {
        const char *key, *name, *label;
        ui::ControlIcon icon;
        Branch branch = Branch::None;
    };

    struct Group
    {
        const char *name, *caption;
        std::vector<Rule> rules;
    };

    // The wrapper rule only adds to Kobalt page margins, so it hangs from that
    // rule the way Activity hangs from Stats in the hidden features.
    const std::vector<Group> groups{
        { "settingsNormalizationPageHeading",
          "settings.normalization_section_page",
          { { "normalize_body_font_size", "settingsNormalizationBodyFontSize",
              "settings.normalization_body_font_size", ui::ControlIcon::TextT },
            { "normalize_page_margins", "settingsNormalizationMargins",
              "settings.normalization_margins", ui::ControlIcon::Layout, Branch::Parent },
            { "normalize_wrapper_margins", "settingsNormalizationWrapperMargins",
              "settings.normalization_wrapper_margins", ui::ControlIcon::Ruler, Branch::Child },
            { "reduce_chapter_spacing", "settingsNormalizationChapters",
              "settings.normalization_chapters", ui::ControlIcon::SpreadVertical },
            { "normalize_blank_pages", "settingsNormalizationBlankPages",
              "settings.normalization_blank_pages", ui::ControlIcon::Hidden } } },
        { "settingsNormalizationTextHeading",
          "settings.normalization_section_text",
          { { "beautifier_initials", "settingsBeautifierInitials", "settings.beautifier_initials",
              ui::ControlIcon::Typography },
            { "beautifier_spacing", "settingsBeautifierSpacing", "settings.beautifier_spacing",
              ui::ControlIcon::Paragraph },
            { "beautifier_indent", "settingsBeautifierIndent", "settings.beautifier_indent",
              ui::ControlIcon::AlignLeft } } },
        { "settingsNormalizationInkHeading",
          "settings.normalization_section_ink",
          { { "normalize_text_colors", "settingsNormalizationTextColors",
              "settings.normalization_text_colors", ui::ControlIcon::Palette },
            { "normalize_light_weights", "settingsNormalizationLightWeights",
              "settings.normalization_light_weights", ui::ControlIcon::Bold } } }
    };
    for (const auto &group : groups) {
        section(page, rows, group.name, strings::get(group.caption));
        for (const auto &rule : group.rules) {
            const QString label = rule.label;
            auto *option = settingsOption(page, rule.name, strings::get(rule.label),
                                          strings::get((label + "_description").toUtf8()));
            auto presentation = option->presentation();
            presentation.wrapLabel = true;
            option->setPresentation(presentation);
            option->setLeadingIcon(rule.icon, rule.branch);
            const QString key = rule.key;
            QObject::connect(option, &QCheckBox::clicked, page, [this, key](bool checked) {
                auto next = draft;
                next[key] = checked;
                next[appearance::normalizationPresetKey] = QStringLiteral("custom");
                choose(next);
            });
            options.insert(key, option);
            rows->addWidget(option);
        }
    }
    rows->addStretch(1);
    setDraft(draft);
}

void NormalizationPage::setPresetVisible(bool visible)
{
    if (presetBox)
        presetBox->setVisible(visible);
}

int NormalizationPage::fitPreset(int left, int width)
{
    const int height = presetBox->layout()->totalHeightForWidth(width);
    presetBox->setGeometry(left, 0, width, height);
    return height;
}

void NormalizationPage::choose(const QJsonObject &next)
{
    setDraft(next);
    if (chosen)
        chosen(draft);
}

void NormalizationPage::setDraft(const QJsonObject &current)
{
    draft = appearance::normalizationSettings(current);
    draft[appearance::normalizationPresetKey] = appearance::normalizationPreset(current);
    if (!presets)
        return;
    const QStringList presetNames{ "recommended", "full", "custom" };
    const int preset =
            presetNames.indexOf(draft.value(appearance::normalizationPresetKey).toString());
    if (auto *button = presets->button(preset))
        button->setChecked(true);
    for (auto it = options.cbegin(); it != options.cend(); ++it)
        it.value()->setChecked(draft.value(it.key()).toBool());
    // The stronger margin rule only adds to Use Kobalt page margins.
    options.value("normalize_wrapper_margins")
            ->setEnabled(draft.value("normalize_page_margins").toBool());
}

} // namespace kobalt::reader
