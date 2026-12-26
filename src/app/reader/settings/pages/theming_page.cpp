#include "theming_page.h"
#include "app/reader/settings/settings_check.h"
#include "app/reader/settings/settings_rows.h"
#include "assets/font_catalog.h"
#include "settings/preferences.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QPainter>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

namespace {
QString iconStyleName(const QString &id)
{
    return strings::get(("settings.icon_" + id).toUtf8().constData());
}

class ThemeSample final : public QWidget
{
public:
    using Kind = ThemingPage::ThemeChoice;

    ThemeSample(QWidget *parent, const InterfaceStyle &initial, Kind kind)
        : QWidget(parent), kind(kind)
    {
        setAttribute(Qt::WA_NoSystemBackground);
        setAppearance(initial);
    }

    void setAppearance(const InterfaceStyle &next)
    {
        setFixedSize(2 * chrome::tabIcon + chrome::tabGap, chrome::tabIcon);
        if (style.mainFace == next.mainFace && style.icons == next.icons
            && style.iconColor == next.iconColor && style.palette == next.palette)
            return;
        style = next;
        update();
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto &colors = ui::themeColors(ui::darkTheme(this), style.palette);
        if (kind == Kind::IconColor) {
            // Sample the palette from warm to cool.
            const ui::ControlIcon tabs[] = { ui::ControlIcon::Layout, ui::ControlIcon::Compass,
                                             ui::ControlIcon::Graph };
            const int count = style.iconColor == ui::IconColor::Variety ? 3 : 1;
            const int gap = height() / 8;
            const int diameter = qMin(height() * 3 / 5, (width() - 2 * gap) / 3);
            int x = width() - count * diameter - (count - 1) * gap;
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            for (int i = 0; i < count; ++i) {
                painter.setBrush(ui::tabIconSwatch(tabs[i], ui::labelInk(this), style.iconColor));
                painter.drawEllipse(x, (height() - diameter) / 2, diameter, diameter);
                x += diameter + gap;
            }
            return;
        }
        if (kind == Kind::Palette) {
            const auto accent = style.palette == "grayscale"
                    ? colors.ink
                    : ui::tabIconSwatch(ui::ControlIcon::Calendar, colors.ink, style.iconColor);
            int x = 0;
            for (const auto &ink : { colors.pressedPaper, colors.divider, accent }) {
                painter.fillRect(x, height() / 5, width() / 3, height() * 3 / 5, ink);
                x += width() / 3;
            }
            return;
        }
        int x = 0;
        const int side = height();
        const auto ink = ui::labelInk(this);
        for (auto icon : { ui::ControlIcon::Compass, ui::ControlIcon::Bookmark }) {
            ui::paintStyledIcon(painter, style.icons, icon, QRect(x, 0, side, side), ink,
                                style.iconColor);
            x += side + chrome::tabGap;
        }
    }

private:
    InterfaceStyle style;
    Kind kind;
};

QString paletteName(const QString &id)
{
    return strings::get(("settings.palette_" + id).toUtf8().constData());
}

QString textWeightLabel(int steps)
{
    return steps ? strings::get("settings.header_footer_weight_heavier").arg(steps)
                 : strings::get("settings.header_footer_weight_lighter");
}

QString textWeightSample(bool headerFooter)
{
    return headerFooter ? strings::get("settings.header_footer_weight_sample")
                        : strings::get("settings.ui_font_weight_sample");
}
} // namespace

void ThemingPage::build(QWidget *page, bool colorDisplay, bool colorSchemes)
{
    using settingsRows::section;
    using settingsRows::settingsOption;
    using ui::listAction;
    content = page;
    auto *themeRows = new QVBoxLayout(content);
    themeRows->setContentsMargins(0, 0, 0, 0);
    themeRows->setSpacing(0);
    const auto action = [this, themeRows](Row row, const char *name, const char *label) {
        return listAction(
                content, themeRows, name, strings::get(label),
                [this, row] {
                    if (requested)
                        requested(row);
                },
                row == Row::DictionaryFont, chrome::themingRowHeight);
    };
    section(content, themeRows, "settingsThemingDetailsHeading",
            strings::get("settings.theme_details"));
    iconThemeButton = action(Row::Icons, "settingsIconTheme", "settings.icon_theme");
    iconColorButton = action(Row::IconColor, "settingsIconColor", "settings.icon_colors");
    iconColorButton->setEnabled(colorDisplay);
    if (colorSchemes)
        paletteButton = action(Row::Palette, "settingsColorTheme", "settings.palette");
    section(content, themeRows, "settingsThemingPrimaryTypographyHeading",
            strings::get("settings.primary_typography"));
    uiFontButton = action(Row::UiFont, "settingsUiFont", "settings.ui_font");
    uiMonoFontButton = action(Row::MonoFont, "settingsUiMonoFont", "settings.ui_mono_font");
    uiWeightButton = action(Row::UiWeight, "settingsUiWeight", "settings.ui_font_weight");
    section(content, themeRows, "settingsThemingSecondaryTypographyHeading",
            strings::get("settings.secondary_typography"));
    headerFooterFontButton = action(Row::HeaderFooterFont, "settingsHeaderFooterFont",
                                    "settings.header_footer_font");
    headerFooterWeightButton = action(Row::HeaderFooterWeight, "settingsHeaderFooterWeight",
                                      "settings.ui_font_weight");
    section(content, themeRows, "settingsThemingDictionaryHeading",
            strings::get("settings.section_dictionary_and_footnotes"));
    dictionaryFontButton =
            action(Row::DictionaryFont, "settingsDictionaryFont", "settings.dictionary_font");
    dictionaryFontSizeButton = action(Row::DictionarySize, "settingsDictionaryFontSize",
                                      "settings.dictionary_font_size");
    dictionaryAlignmentButton = action(Row::DictionaryAlignment, "settingsDictionaryAlignment",
                                       "settings.dictionary_alignment");
    section(content, themeRows, "settingsThemingNitpicksHeading",
            strings::get("settings.section_nitpicks"));
    textSizeButton = action(Row::TextSize, "settingsThemingTextSize", "settings.text_size_title");
    softerDividersOption = settingsOption(content, "settingsSofterDividers",
                                          strings::get("settings.softer_dividers"),
                                          strings::get("settings.softer_dividers_description"));
    auto nitpickStyle = softerDividersOption->presentation();
    nitpickStyle.minimumRowHeight = chrome::themingRowHeight;
    softerDividersOption->setPresentation(nitpickStyle);
    softerDividersOption->setLeadingIcon(ui::ControlIcon::Rows);
    themeRows->addWidget(softerDividersOption);
    hideTabLabelsOption = settingsOption(content, "settingsHideTabLabels",
                                         strings::get("settings.hide_tab_labels"),
                                         strings::get("settings.hide_tab_labels_description"));
    auto presentation = hideTabLabelsOption->presentation();
    presentation.minimumRowHeight = chrome::themingRowHeight;
    hideTabLabelsOption->setPresentation(presentation);
    hideTabLabelsOption->setLeadingIcon(ui::ControlIcon::TextTSlash);
    themeRows->addWidget(hideTabLabelsOption);
    themeRows->addStretch(1);
}

void ThemingPage::bindOptions(SettingsCheck &hideTabLabels, SettingsCheck &softerDividers,
                              bool phone)
{
    hideTabLabels.bind(hideTabLabelsOption);
    hideTabLabelsOption->setVisible(!phone);
    softerDividers.bind(softerDividersOption);
}

void ThemingPage::setTextSizeCaption(const QString &caption)
{
    if (textSizeButton)
        textSizeButton->setCaption(caption);
}

QWidget *ThemingPage::textSizeAnchor() const
{
    return textSizeButton;
}

int ThemingPage::groupBottom(const QWidget *row, int bottom) const
{
    // Keep the header and footer font with its weight when both fit.
    return row && row == headerFooterFontButton
            ? headerFooterWeightButton->geometry().bottom() + content->y() + 1
            : bottom;
}

void ThemingPage::setTheme(const InterfaceStyle &style, Display display)
{
    if (!iconThemeButton)
        return;
    auto preview = style;
    preview.iconColor = displayIconColor(preview.iconColor, display.colorDisplay, display.brand,
                                         display.colorSchemes ? preview.palette : QString());
    const auto setSample = [&preview](ui::CaptionButton *button, ThemeChoice kind) {
        if (auto *sample = static_cast<ThemeSample *>(button->sample()))
            sample->setAppearance(preview);
        else
            button->setSample(new ThemeSample(button, preview, kind));
    };
    if (paletteButton) {
        paletteButton->setCaption(paletteName(style.palette).toUpper());
        setSample(paletteButton, ThemeChoice::Palette);
    }
    iconThemeButton->setCaption(iconStyleName(ui::iconStyleId(style.icons)).toUpper());
    setSample(iconThemeButton, ThemeChoice::Icons);
    iconColorButton->setCaption(
            iconStyleName(
                    ui::iconColorId(display.colorDisplay ? style.iconColor : preview.iconColor))
                    .toUpper());
    setSample(iconColorButton, ThemeChoice::IconColor);
    content->update();
}

void ThemingPage::populateThemes(ui::RadioList *choices, const QString &name,
                                 const QStringList &ids, ThemeChoice kind,
                                 const InterfaceStyle &style, Display display)
{
    const bool icons = kind == ThemeChoice::Icons, palette = kind == ThemeChoice::Palette;
    const bool colors = kind == ThemeChoice::IconColor;
    const bool buildRows = choices->options().isEmpty();
    for (int index = 0; index < ids.size(); ++index) {
        const auto &id = ids[index];
        auto *option = buildRows
                ? choices->add(name + "_" + id, palette ? paletteName(id) : iconStyleName(id))
                : choices->options()[index];
        auto preview = style;
        if (icons)
            preview.icons = ui::iconStyleFromId(id);
        if (colors)
            preview.iconColor = ui::iconColorFromId(id);
        if (palette) {
            preview.palette = id;
            preview.iconColor = ui::IconColor::Default;
        }
        preview.iconColor = displayIconColor(preview.iconColor, display.colorDisplay, display.brand,
                                             display.colorSchemes ? preview.palette : QString());
        if (buildRows) {
            auto *sample = new ThemeSample(option, preview, kind);
            option->setPreview(sample, sample->size());
        } else {
            static_cast<ThemeSample *>(option->previewWidget())->setAppearance(preview);
        }
    }
}

QString ThemingPage::dictionaryAlignmentLabel(const QString &alignment)
{
    return strings::get(("settings.dictionary_alignment_" + alignment).toUtf8().constData());
}

QString ThemingPage::dictionaryFontSizeLabel(int percent, bool compact)
{
    switch (percent) {
    case 80:
        return strings::get(compact ? "settings.dictionary_font_small_short"
                                    : "settings.dictionary_font_small");
    case 120:
        return strings::get(compact ? "settings.dictionary_font_large_short"
                                    : "settings.dictionary_font_large");
    case 140:
        return strings::get(compact ? "settings.dictionary_font_extra_large_short"
                                    : "settings.dictionary_font_extra_large");
    default:
        return strings::get(compact ? "settings.dictionary_font_standard_short"
                                    : "settings.dictionary_font_standard");
    }
}

void ThemingPage::setTextWeights(int uiWeight, int headerFooterWeight)
{
    const auto setWeight = [](ui::CaptionButton *button, int steps, bool headerFooter) {
        const auto text = textWeightSample(headerFooter);
        const auto font = headerFooter ? ui::headerFooterFont(chrome::labelText)
                                       : ui::interfaceFont(chrome::labelText);
        button->setCaption(textWeightLabel(steps).toUpper());
        auto *sample = static_cast<ui::SampleLabel *>(button->sample());
        if (!sample) {
            sample = new ui::SampleLabel(button);
            sample->optical = true;
            sample->setTextFormat(Qt::PlainText);
            sample->setAlignment(Qt::AlignCenter);
            sample->setText(text);
            sample->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
            button->setSample(sample);
        }
        sample->setFont(font);
        ui::setTreeLook(
                sample,
                ui::looks::font(font.pixelSize())
                        .typeface(headerFooter ? ui::Face::HeaderFooter : ui::Face::Interface)
                        .transparent());
        sample->setFixedWidth(ui::interfaceTextWidth(text, font) + ui::px(4));
        sample->setAppearance({ ui::interfaceBaseWeight() + steps });
    };
    setWeight(uiWeightButton, uiWeight, false);
    setWeight(headerFooterWeightButton, headerFooterWeight, true);
}

void ThemingPage::populateWeights(ui::RadioList *choices, const QString &name,
                                  const QVector<int> &weights, bool headerFooter,
                                  const QFont &sampleFont, int base)
{
    if (choices->options().isEmpty()) {
        const auto text = textWeightSample(headerFooter);
        choices->setMinimumRowHeight(metrics::list::oneLine);
        for (int steps : weights) {
            auto *option = choices->add(name + QString::number(steps), textWeightLabel(steps));
            ui::DescribedOption::ValueStyle sample;
            sample.sampleFont = sampleFont;
            sample.sampleWeight = base + steps;
            option->setValue(text, sample);
        }
    }
}

ThemingPage::Fonts ThemingPage::Fonts::load(const QJsonObject &preferences,
                                            const QStringList &available)
{
    Fonts fonts;
    const auto face = [&](const char *key) {
        const auto family = preferences.value(key).toString();
        return available.contains(family) ? family : QString();
    };
    fonts.monoFace = face("ui_mono_font_face");
    fonts.stripFace = face("header_footer_font_face");
    fonts.dictionaryFace = face("dictionary_font_face");
    fonts.dictionarySize = preferences.value("dictionary_font_size").toInt(fonts.dictionarySize);
    fonts.dictionaryAlignment =
            preferences.value("dictionary_alignment").toString(fonts.dictionaryAlignment);
    fonts.uiWeight = preferences.value("ui_added_weight").toInt(fonts.uiWeight);
    fonts.stripWeight = preferences.value("header_footer_added_weight").toInt(fonts.stripWeight);
    return fonts;
}

void ThemingPage::Fonts::applyToPreferences(QJsonObject &next) const
{
    next["ui_mono_font_face"] = monoFace;
    next["header_footer_font_face"] = stripFace;
    next["dictionary_font_face"] = dictionaryFace;
    next["dictionary_font_size"] = dictionarySize;
    next["dictionary_alignment"] = dictionaryAlignment;
    next["ui_added_weight"] = uiWeight;
    next["header_footer_added_weight"] = stripWeight;
}

Qt::Alignment ThemingPage::Fonts::alignment() const
{
    return appearance::dictionaryTextAlignment(dictionaryAlignment);
}

void ThemingPage::showFonts(const Fonts &fonts, const QString &mainFace,
                            const QString &dictionaryDefault, int dictionaryWeight,
                            const std::function<void(ui::CaptionButton *, const QString &)> &sample)
{
    const auto dictionaryFace =
            fonts.dictionaryFace.isEmpty() ? dictionaryDefault : fonts.dictionaryFace;
    dictionaryFontButton->setCaption((fonts.dictionaryFace.isEmpty()
                                              ? strings::get("settings.font_default_value")
                                                        .arg(fontDisplayName(dictionaryDefault))
                                              : fontDisplayName(fonts.dictionaryFace))
                                             .toUpper());
    sample(dictionaryFontButton, dictionaryFace);
    dictionaryFontButton->setTypefacePreviewWeight(dictionaryWeight);
    dictionaryFontButton->setDescription(
            strings::get(fonts.dictionaryFace.isEmpty() ? "settings.dictionary_weight_default"
                                                        : "settings.dictionary_weight_custom"));
    dictionaryFontSizeButton->setCaption(dictionaryFontSizeLabel(fonts.dictionarySize).toUpper());
    dictionaryAlignmentButton->setCaption(
            dictionaryAlignmentLabel(fonts.dictionaryAlignment).toUpper());
    setTextWeights(fonts.uiWeight, fonts.stripWeight);
    uiFontButton->setCaption(
            (mainFace.isEmpty() ? strings::get("settings.font_default_value").arg("IBM Plex Sans")
                                : fontDisplayName(mainFace))
                    .toUpper());
    uiMonoFontButton->setCaption(
            (fonts.monoFace.isEmpty()
                     ? strings::get("settings.font_default_value").arg("IBM Plex Mono")
                     : fontDisplayName(fonts.monoFace))
                    .toUpper());
    headerFooterFontButton->setCaption(
            (fonts.stripFace.isEmpty()
                     ? strings::get("settings.font_default_value")
                               .arg(fontDisplayName(ui::defaultHeaderFooterFontFamily()))
                     : fontDisplayName(fonts.stripFace))
                    .toUpper());
    sample(uiFontButton, mainFace.isEmpty() ? QStringLiteral("IBM Plex Sans") : mainFace);
    sample(uiMonoFontButton,
           fonts.monoFace.isEmpty() ? QStringLiteral("IBM Plex Mono") : fonts.monoFace);
    sample(headerFooterFontButton,
           fonts.stripFace.isEmpty() ? ui::defaultHeaderFooterFontFamily() : fonts.stripFace);
}
} // namespace kobalt::reader
