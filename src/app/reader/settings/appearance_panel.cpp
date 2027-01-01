#include "ui/controls/panel.h"
#include "appearance_panel.h"
#include "appearance_controller.h"
#include "dialogs/appearance_sheet.h"
#include "text_preset_section.h"
#include <QtMath>
#include "app/reader/settings/controls/strip_size_control.h"
#include "appearance_types.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/buttons/dropdown_button.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include "support/strings.h"
#include "support/percentage_text.h"
#include "model/appearance.h"
#include "settings/text_presets.h"
#include "support/reading_density.h"
#include "ui/style/look.h"

#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QRegion>
#include <QScrollBar>

namespace kobalt::reader {
namespace metrics = ui::metrics;
using ui::buttonIcon;
using ui::ControlIcon;
using ui::FontButton;

namespace {
int segmentRowHeight()
{
    // QSS heights exclude padding, as for the font button.
    return metrics::control::segmentHeight + 2 * int(metrics::control::segmentVerticalPadding)
            + 2 * int(metrics::control::border);
}

class ChoiceLabels : public QObject
{
public:
    ChoiceLabels(QWidget *frame, const QVector<QPushButton *> &buttons)
        : QObject(frame), frame(frame), buttons(buttons)
    {
        frame->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
            int required = 0;
            for (auto *button : buttons) {
                const auto label = button->property("full_label").isValid()
                        ? button->property("full_label").toString()
                        : button->accessibleName();
                const int iconWidth =
                        button->icon().isNull() ? 0 : button->iconSize().width() + ui::px(20);
                required = qMax(required,
                                ui::interfaceTextWidth(label, button->font()) + iconWidth
                                        + ui::px(36));
            }
            const bool compact = frame->width() / buttons.size() < required;
            for (auto *button : buttons) {
                const auto label = button->property("full_label").isValid()
                        ? button->property("full_label").toString()
                        : button->accessibleName();
                button->setText(compact ? button->property("compact_label").toString() : label);
            }
        }
        return false;
    }

private:
    QWidget *frame;
    QVector<QPushButton *> buttons;
};

// The preview uses the reader's width. The other rows keep the panel's side margins.
class PagePreviewItem final : public QWidgetItem
{
public:
    using QWidgetItem::QWidgetItem;

    void setGeometry(const QRect &row) override
    {
        QWidgetItem::setGeometry(
                QRect(0, row.y(), widget()->parentWidget()->width(), row.height()));
    }
};

} // namespace

AppearancePanel::AppearancePanel(const AppearanceLayout &layout,
                                 const AppearancePanelInputs &inputs)
{
    auto *typography = layout.typography, *pageLayout = layout.pageLayout;
    auto *typeRows = layout.typeRows, *pageRows = layout.pageRows;
    fontButton = new FontButton(typography);
    fontButton->setObjectName("appearanceFont");
    // The font picker is a screen of its own, like Header and footer.
    fontButton->setForward(true);
    ui::setTreeLook(fontButton,
                    ui::Look().fixedHeight(metrics::choices::fontButtonHeight
                                           - 2 * metrics::control::padding));
    typeRows->addWidget(fontButton);
    typeRows->addSpacing(metrics::control::fontPickerGap);
    // Text size counts quarter points and margins count 300 ppi pixels, so both
    // look the same on every screen; the engine gets device pixels.
    sizeSlider = kobalt::ui::sliderRow(typography, typeRows, "textSize", "textSizeValue",
                                       strings::get("reader.text_size"), "appearanceSmaller",
                                       "appearanceLarger", kobalt::minimumQuarterPoints,
                                       kobalt::maximumQuarterPoints, 1, {});
    // Whole points from 6 to 48. Finer sizes are for the buttons.
    sizeSlider->setMarkers({ 24, 28, 32, 36, 40, 44, 48, 56, 64, 72, 80, 96, 112, 128, 160, 192 },
                           ui::SettingSlider::MarkerMode::Stops);
    opticalSizeSlider = ui::sliderRow(typography, typeRows, "opticalSize", "opticalSizeValue",
                                      strings::get("reader.optical_size"), "opticalSizeLess",
                                      "opticalSizeMore", 6, 72, 1, {});
    ui::controlRowOf(opticalSizeSlider)->hide();
    weightSlider = kobalt::ui::sliderRow(typography, typeRows, "fontWeight", "fontWeightValue",
                                         strings::get("reader.font_thickness"), "appearanceLighter",
                                         "appearanceHeavier", 0, 12, 1, {}, "+");
    weightSlider->setMarkers({ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },
                             ui::SettingSlider::MarkerMode::Stops);
    variableWeightSlider =
            ui::sliderRow(typography, typeRows, "variableFontWeight", "variableFontWeightValue",
                          strings::get("reader.font_weight"), "variableLighter", "variableHeavier",
                          300, 650, 10, {});
    ui::controlRowOf(variableWeightSlider)->hide();
    spacingSlider = kobalt::ui::sliderRow(typography, typeRows, "lineSpacing", "lineSpacingValue",
                                          strings::get("reader.line_spacing"), "appearanceTighter",
                                          "appearanceLooser", minimumLineSpacing,
                                          maximumLineSpacing, 1, {}, {}, "%");
    setFineTypography(false);
    marginSlider = kobalt::ui::sliderRow(pageLayout, pageRows, "appearanceMargins", "marginsValue",
                                         strings::get("reader.margins"), "appearanceNarrower",
                                         "appearanceWider", 0, 0, marginStep, {});
    marginSlider->setDragStep(marginDragStep);
    verticalMarginSlider =
            kobalt::ui::sliderRow(pageLayout, pageRows, "verticalMargins", "verticalMarginsValue",
                                  strings::get("reader.vertical_margins"), "verticalMarginsLess",
                                  "verticalMarginsMore", 0, 0, marginStep, {});
    verticalMarginSlider->setDragStep(marginDragStep);
    typeRows->addSpacing(metrics::control::sectionGap);
    kobalt::ui::SegmentedRow alignment(typography, typeRows, "appearanceAlignment",
                                       strings::get("reader.alignment"));
    auto alignmentButton = [&](const char *name, const char *value, const QString &label,
                               ControlIcon icon) {
        auto *button = alignment.add(name);
        button->setCheckable(true);
        button->setProperty("alignment", value);
        button->setAccessibleName(label);
        button->setToolTip(label);
        if (QString::fromLatin1(value) == "publisher")
            button->setText(strings::get("common.auto"));
        else {
            buttonIcon(button, icon);
            button->setIconSize(
                    QSize(metrics::control::chapterIconSize, metrics::control::chapterIconSize));
        }
        alignmentButtons.append(button);
    };
    alignmentButton("alignLeft", "left", strings::get("reader.align_left"), ControlIcon::AlignLeft);
    alignmentButton("alignJustify", "justify", strings::get("reader.justify"),
                    ControlIcon::AlignJustify);
    alignmentButton("alignPublisher", "publisher", strings::get("reader.auto_alignment"),
                    ControlIcon::Layout);
    kobalt::ui::SegmentedRow hyphenation(typography, typeRows, "appearanceHyphenation",
                                         strings::get("reader.hyphenation"));
    for (const auto *mode : { "off", "on", "auto" }) {
        const QString value = QString::fromLatin1(mode);
        const auto label = value == "off" ? strings::get("common.off")
                : value == "on"           ? strings::get("common.on")
                                          : strings::get("common.auto");
        auto *button = hyphenation.add("appearanceHyphenation_" + value, label);
        button->setProperty("hyphenation", value);
        button->setCheckable(true);
        hyphenButtons.append(button);
    }
    const int rowHeight = segmentRowHeight();
    if (!inputs.systemRotation) {
        kobalt::ui::SegmentedRow rotation(pageLayout, pageRows, "rotation",
                                          strings::get("reader.rotation"));
        const QStringList rotationNames = { strings::get("reader.portrait"),
                                            strings::get("reader.landscape"),
                                            strings::get("reader.portrait_upside_down"),
                                            strings::get("reader.landscape_upside_down") };
        auto inlineIconLabel = [](QPushButton *button) {
            button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            button->setProperty("full_label", button->text());
            button->setProperty("compact_label", QString());
            button->setProperty("rotation_mode", true);
            auto look = ui::looks::segment(button->property("segment_first").toBool());
            look.checkedDisabled.fill = ui::Tone::Pressed;
            ui::setLook(button, look);
            static_cast<ui::Button *>(button)->setIconLabelGap(ui::px(20));
        };
        const QSize labelIconSize(metrics::control::chapterIconSize,
                                  metrics::control::chapterIconSize);
        const int lockWidth = rowHeight + ui::px(16);
        if (inputs.automaticRotationAvailable) {
            auto *lock = new ui::Button({}, pageLayout);
            lockRotationOption = lock;
            lock->setObjectName("lockRotation");
            lock->setCheckable(true);
            lock->setFocusPolicy(Qt::NoFocus);
            lock->setProperty("segment_first", true);
            ui::setLook(lock, ui::looks::segment(true));
            const auto label = strings::get("reader.lock_current_rotation");
            lock->setAccessibleName(label);
            lock->setToolTip(label);
            buttonIcon(lock, ControlIcon::LockOpen);
            lock->setIconSize(labelIconSize + QSize(ui::px(6), ui::px(6)));
            lock->setIconLabelGap(ui::px(20));
            lock->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            lock->setFixedWidth(lockWidth);
            rotation.prepend(lock);
        }
        const bool sideButtons = inputs.sideButtons;
        for (int index = 0; index < (inputs.automaticRotationAvailable ? 2 : rotationNames.size());
             ++index) {
            const int target = !inputs.automaticRotationAvailable && inputs.reverseLandscapeButtons
                            && (index == 1 || index == 3)
                    ? 4 - index
                    : index;
            const int value = 1 << target;
            auto *button = rotation.add(QString("orientation%1").arg(value));
            button->setProperty("orientation", value);
            const auto label = inputs.automaticRotationAvailable
                    ? strings::get(index == 0 ? "reader.lock_portrait" : "reader.lock_landscape")
                    : rotationNames[index];
            button->setAccessibleName(label);
            button->setToolTip(label);
            if (inputs.automaticRotationAvailable) {
                button->setText(rotationNames[index]);
                inlineIconLabel(button);
            }
            rotationButtons.append(button);
            static_cast<ui::Button *>(button)->setIconConfiguration(
                    { static_cast<ControlIcon>(int(ControlIcon::Portrait) + index),
                      ui::IconRendition::OriginalAsset, sideButtons });
            button->setIconSize(
                    inputs.automaticRotationAvailable
                            ? labelIconSize
                            : QSize(metrics::control::iconSize, metrics::control::iconSize));
        }
        autoRotateOption = rotation.add("autoRotate", strings::get("reader.both"));
        if (inputs.automaticRotationAvailable) {
            buttonIcon(autoRotateOption, ControlIcon::RotationBoth);
            autoRotateOption->setIconSize(labelIconSize);
            inlineIconLabel(autoRotateOption);
            auto buttons = rotationButtons;
            buttons.append(autoRotateOption);
            new ChoiceLabels(autoRotateOption->parentWidget(), buttons);
        }
        autoRotateOption->setAccessibleName(strings::get("reader.automatic_rotation"));
        autoRotateOption->setVisible(inputs.automaticRotationAvailable);
    }
    // Header and footer moved to their own pages. Layout keeps one labeled
    // row whose button names the preset in force and opens the presets.
    auto *chromeRow = ui::labeledRow(pageLayout, pageRows, strings::get("header_footer.title"));
    headerFooterRow = new ui::DropdownButton(pageLayout);
    headerFooterRow->setObjectName("headerFooter");
    headerFooterRow->setFocusPolicy(Qt::NoFocus);
    headerFooterRow->setForward(true, ControlIcon::EditHighlight);
    // As tall as the segmented rows above it, with their label size.
    ui::setTreeLook(headerFooterRow,
                    ui::looks::font(metrics::text::secondary)
                            .fixedHeight(rowHeight - 2 * metrics::control::padding));
    chromeRow->addWidget(headerFooterRow, 1);

    // The rest lives in the Header and footer sheet, which supplies these
    // rows: the presets, the slots, the progress bar, then independent text sizes.
    if (layout.headerFooter)
        installHeaderFooter(layout.headerFooter, layout.headerFooterRows, inputs.phone);
}

void AppearancePanel::installHeaderFooter(QWidget *custom, QVBoxLayout *customRows, bool phone)
{
    auto *cards = new QHBoxLayout;
    cards->setContentsMargins(0, 0, 0, 0);
    cards->setSpacing(0);
    for (const auto preset : headerfooter::presets) {
        auto *card = new PresetCard(preset, custom);
        card->setDivider(preset != headerfooter::Preset::Custom);
        card->setVisible(preset != headerfooter::Preset::Phone || phone);
        cards->addWidget(card, 1);
        presetCards.append(card);
    }
    customRows->addLayout(cards);
    // The presets are a choice of their own; keep them apart from the slots.
    customRows->addSpacing(metrics::spacing::section);
    slotMap = new SlotMap(custom, true);
    customRows->addItem(new PagePreviewItem(slotMap));
    customRows->setStretch(customRows->count() - 1, 1);
    slotHint = new ui::InterfaceLabel(strings::get("header_footer.custom_hint"), custom);
    slotHint->setObjectName("headerFooterHint");
    slotHint->setWordWrap(true);
    slotHint->setSecondaryInk(true);
    ui::setTreeLook(slotHint,
                    ui::looks::font(metrics::control::captionValueText).slanted().captionInk());
    customRows->addWidget(slotHint);
    customRows->addSpacing(metrics::spacing::section);
    // Off, or the edge the bar runs along.
    ui::SegmentedRow barRow(custom, customRows, "headerFooterProgressBar",
                            strings::get("header_footer.progress_bar"),
                            strings::get("header_footer.progress_bar_detail"));
    using headerfooter::BarEdge;

    struct BarChoice
    {
        BarEdge edge;
        const char *id, *label;
    };

    for (const auto &choice :
         { BarChoice{ BarEdge::None, "off", "common.off" },
           BarChoice{ BarEdge::Bottom, "bottom", "header_footer.progress_bar_bottom" },
           BarChoice{ BarEdge::Top, "top", "header_footer.progress_bar_top" } }) {
        auto *button = barRow.add(QString("headerFooterProgressBar_") + choice.id,
                                  strings::get(choice.label));
        button->setProperty("bar_edge", int(choice.edge));
        progressBarButtons.append(button);
    }
    // Ticks for chapter starts, a toggle beside the edges, as the rotation
    // lock sits beside the orientations.
    auto *ticks = new ui::Button({}, custom);
    progressTicksButton = ticks;
    ticks->setObjectName("headerFooterProgressTicks");
    ticks->setCheckable(true);
    ticks->setFocusPolicy(Qt::NoFocus);
    ticks->setProperty("segment_first", true);
    ui::setLook(ticks, ui::looks::segment(true));
    const auto ticksLabel = strings::get("header_footer.progress_ticks");
    ticks->setAccessibleName(ticksLabel);
    ticks->setToolTip(ticksLabel);
    buttonIcon(ticks, ControlIcon::Ruler);
    ticks->setIconSize(QSize(metrics::control::chapterIconSize + ui::px(6),
                             metrics::control::chapterIconSize + ui::px(6)));
    ticks->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    ticks->setFixedWidth(segmentRowHeight() + ui::px(16));
    barRow.append(ticks);
    customRows->addSpacing(metrics::spacing::section);
    auto *divider = new ui::Panel(custom);
    divider->setObjectName("headerFooterSizeDivider");
    divider->setFixedHeight(metrics::control::border);
    divider->setDividers(Qt::TopEdge);
    customRows->addWidget(divider);
    using Mode = ui::SettingSlider::MarkerMode;
    const QVector<int> sizes{ headerfooter::offSize, headerfooter::smallSize,
                              headerfooter::mediumSize, headerfooter::largeSize,
                              headerfooter::maximumSize };
    headerSizeControl = new StripSizeControl(
            custom, "headerTextSize", strings::get("reader.header"), sizes, Mode::Checkpoints);
    footerSizeControl = new StripSizeControl(
            custom, "footerTextSize", strings::get("reader.footer"), sizes, Mode::Checkpoints);
    paddingControl =
            new StripSizeControl(custom, "stripPadding", strings::get("reader.strip_padding"),
                                 { 0, 12, 24, 36, headerfooter::maximumExtraHeight }, Mode::Stops);
    customRows->addWidget(headerSizeControl);
    customRows->addWidget(footerSizeControl);
    customRows->addWidget(paddingControl);
}

void AppearancePanel::installPresets(AppearanceSheet &sheet)
{
    presets = new TextPresetSection(&sheet);
    sheet.setTopSection(presets);
}

void AppearancePanel::showPhonePreset(bool phone)
{
    for (auto *card : presetCards)
        if (card->preset() == headerfooter::Preset::Phone)
            card->setVisible(phone);
}

TextPresetSection &AppearancePanel::presetSection() const
{
    return *presets;
}

QString AppearancePanel::fontFamily() const
{
    return fontButton->resolvedFace();
}

void AppearancePanel::onFontRequested(QObject *context, const std::function<void()> &requested)
{
    QObject::connect(fontButton, &QPushButton::clicked, context, requested);
}

void AppearancePanel::setFineTypography(bool enabled)
{
    sizeSlider->stepped = [enabled](int value, int direction) {
        return kobalt::steppedQuarterPoints(value, direction, enabled);
    };
    spacingSlider->stepped = [enabled](int value, int direction) {
        const int next = value + direction;
        if (enabled || next >= normalMinimumLineSpacing)
            return next;
        // A saved spacing below the normal range can only go back to it.
        return direction > 0 ? normalMinimumLineSpacing : value;
    };
    QVector<int> marks{ 100, 110, 120, 130, 140, 150, 175, 200, 250, 300 };
    if (enabled)
        marks = QVector<int>{ minimumLineSpacing, 90 } + marks;
    spacingSlider->setMarkers(marks, ui::SettingSlider::MarkerMode::Stops);
}

void AppearancePanel::bindTypography(QObject *context, AppearanceController &appearanceEdit)
{
    sizeSlider->committed = [&appearanceEdit](int value) {
        const int pixels = kobalt::quarterPointPixels(value);
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || pixels != settings->fontSize())
            appearanceEdit.mutate(
                    [pixels](ReaderSession &preview) { preview.style(pixels, preview.spacing()); });
    };
    QObject::connect(sizeSlider, &QSlider::valueChanged, context,
                     [sizeSlider = sizeSlider](int value) {
                         sizeSlider->valueLabel()->setText(textpresets::sizeLabel(value));
                     });
    opticalSizeSlider->committed = [&appearanceEdit](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->opticalSize())
            appearanceEdit.mutate(
                    [value](ReaderSession &preview) { preview.setOpticalSize(value); });
    };
    QObject::connect(
            opticalSizeSlider, &QSlider::valueChanged, context,
            [opticalSizeSlider = opticalSizeSlider](int value) {
                opticalSizeSlider->valueLabel()->setText(
                        strings::get("reader.text_size_value").arg(QString::number(value)));
            });
    weightSlider->committed = [&appearanceEdit](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->thickness())
            appearanceEdit.mutate([value](ReaderSession &preview) { preview.setThickness(value); });
    };
    variableWeightSlider->committed = [&appearanceEdit](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->weight())
            appearanceEdit.mutate([value](ReaderSession &preview) { preview.setWeight(value); });
    };
    QObject::connect(variableWeightSlider, &QSlider::valueChanged, context,
                     [variableWeightSlider = variableWeightSlider](int value) {
                         variableWeightSlider->valueLabel()->setText(QString::number(value));
                     });
    spacingSlider->committed = [&appearanceEdit](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->spacing())
            appearanceEdit.mutate(
                    [value](ReaderSession &preview) { preview.style(preview.fontSize(), value); });
    };
    marginSlider->committed = [&appearanceEdit](int value) {
        const int pixels = kobalt::readingPixels(value);
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || pixels != settings->margin())
            appearanceEdit.mutate([pixels](ReaderSession &preview) {
                preview.style(preview.fontSize(), preview.spacing(), preview.fontFace(), pixels);
            });
    };
    verticalMarginSlider->committed = [&appearanceEdit](int value) {
        const int pixels = kobalt::readingPixels(value);
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || pixels != settings->topMargin()
            || pixels != settings->bottomMargin())
            appearanceEdit.mutate(
                    [pixels](ReaderSession &preview) { preview.setVerticalMargins(pixels); });
    };
    for (auto *button : alignmentButtons) {
        const QString value = button->property("alignment").toString();
        QObject::connect(button, &QPushButton::clicked, context, [&appearanceEdit, button, value] {
            const auto *settings = appearanceEdit.current();
            if (appearanceEdit.queued() || value != settings->alignment()) {
                // Left and Auto are separated by Justify. Give Qt 5 one dirty row
                // for both ends of the selection change.
                button->parentWidget()->update();
                appearanceEdit.mutate([value](ReaderSession &preview) {
                    preview.style(preview.fontSize(), preview.spacing(), preview.fontFace(),
                                  preview.margin(), value);
                });
            }
        });
    }
    for (auto *button : hyphenButtons) {
        const QString value = button->property("hyphenation").toString();
        QObject::connect(button, &QPushButton::clicked, context, [&appearanceEdit, value] {
            const auto *settings = appearanceEdit.current();
            if (appearanceEdit.queued() || value != settings->hyphenation())
                appearanceEdit.mutate(
                        [value](ReaderSession &preview) { preview.setHyphenation(value); });
        });
    }
}

void AppearancePanel::syncTypography(
        ReaderSession &settings,
        const std::function<void(const ui::SampleAppearance &)> &updateSample,
        const std::function<void()> &fit)
{
    if (!sizeSlider->interacting()) {
        const int size = kobalt::pixelQuarterPoints(settings.fontSize());
        sizeSlider->setValue(size);
        sizeSlider->valueLabel()->setText(textpresets::sizeLabel(size));
    }
    const auto optical = settings.opticalSizeAxis();
    ui::controlRowOf(opticalSizeSlider)->setVisible(optical.available());
    if (optical.available() && !opticalSizeSlider->interacting()) {
        opticalSizeSlider->setRange(qCeil(optical.minimum), qFloor(optical.maximum));
        QVector<int> stops{ opticalSizeSlider->minimum() };
        for (const int size : { 6, 8, 10, 12, 14, 18, 24, 36, 48, 72, 96, 144 }) {
            if (size > opticalSizeSlider->minimum() && size < opticalSizeSlider->maximum()) {
                stops.append(size);
            }
        }
        stops.append(opticalSizeSlider->maximum());
        opticalSizeSlider->setMarkers(stops, ui::SettingSlider::MarkerMode::Stops);
        opticalSizeSlider->setValue(qRound(settings.opticalSize()));
        const auto caption = strings::get("reader.text_size_value")
                                     .arg(QString::number(opticalSizeSlider->value()));
        opticalSizeSlider->valueLabel()->setText(caption);
    }
    const auto bionic = settings.state().value("bold_reading").toString("off");
    const bool normalWeight = bionic == "off";
    const auto weightAxis = settings.weightAxis();
    // The selected-font button follows the displayed page's appearance.
    const ui::SampleAppearance sampleAppearance{
        normalWeight ? settings.state().value("weight_steps").toInt(settings.thickness()) : 0,
        bionic
    };
    updateSample(sampleAppearance);
    fontButton->setAppearance(sampleAppearance);
    for (auto *slider : { weightSlider, variableWeightSlider }) {
        slider->setEnabled(normalWeight);
        for (auto *step : slider->stepButtons())
            step->setEnabled(normalWeight);
    }
    ui::controlRowOf(variableWeightSlider)->setVisible(weightAxis.available());
    fit();
    if (!weightSlider->interacting()) {
        weightSlider->setValue(normalWeight ? settings.thickness() : 0);
        weightSlider->valueLabel()->setText(
                normalWeight ? strings::get("reader.weight_value").arg(settings.thickness())
                             : strings::get("reader.bionic_weight_locked"));
    }
    if (weightAxis.available() && !variableWeightSlider->interacting()) {
        variableWeightSlider->setRange(weightAxis.minimum, weightAxis.maximum);
        QVector<int> stops{ weightAxis.minimum };
        for (const int weight : { 100, 200, 300, 400, 450, 500, 600, 700, 800, 900 }) {
            if (weight > weightAxis.minimum && weight < weightAxis.maximum) {
                stops.append(weight);
            }
        }
        stops.append(weightAxis.maximum);
        variableWeightSlider->setMarkers(stops, ui::SettingSlider::MarkerMode::Stops);
        variableWeightSlider->setPageStep(50);
        variableWeightSlider->setValue(normalWeight ? settings.weight() : weightAxis.defaultValue);
        variableWeightSlider->valueLabel()->setText(
                normalWeight ? QString::number(settings.weight())
                             : strings::get("reader.bionic_weight_locked"));
    }
    if (!spacingSlider->interacting()) {
        spacingSlider->setValue(settings.spacing());
        spacingSlider->valueLabel()->setText(strings::percentage(settings.spacing()));
    }
    const auto syncMargin = [&](ui::SettingSlider *slider, int pixels) {
        if (slider->interacting())
            return;
        const int limit = settings.marginLimit();
        if (slider->maximum() != limit) {
            slider->setMaximum(limit);
            // Aim for ten intervals. Leave out a tick too close to the endpoint.
            const int interval = qMax(1, qRound(limit / (10.0 * marginDragStep))) * marginDragStep;
            QVector<int> marks{ 0 };
            for (int value = interval; value <= limit - interval / 2; value += interval)
                marks.append(value);
            marks.append(limit);
            slider->setMarkers(marks);
        }
        slider->setValue(kobalt::sliderMarginDesign(pixels));
        slider->valueLabel()->setText(QString::number(slider->value()));
    };
    syncMargin(marginSlider, settings.margin());
    syncMargin(verticalMarginSlider, settings.topMargin());
    fontButton->setFace(settings.fontFace());
    for (auto *button : hyphenButtons)
        button->setChecked(button->property("hyphenation").toString() == settings.hyphenation());
    for (auto *button : alignmentButtons)
        button->setChecked(button->property("alignment").toString() == settings.alignment());
}

void AppearancePanel::bindMargins(QObject *context,
                                  const std::function<void(AppearancePreview::Axis)> &adjusting,
                                  const std::function<void()> &changed)
{
    const auto previewMargins = [&](kobalt::ui::SettingSlider *slider,
                                    kobalt::reader::AppearancePreview::Axis axis) {
        // The guides appear with the next page. A drag or a press draws once, when it is ready.
        slider->adjusting = [adjusting, axis] { adjusting(axis); };
        QObject::connect(slider, &QSlider::valueChanged, context, changed);
    };
    previewMargins(marginSlider, kobalt::reader::AppearancePreview::Axis::Horizontal);
    previewMargins(verticalMarginSlider, kobalt::reader::AppearancePreview::Axis::Vertical);
}

int AppearancePanel::horizontalMargin() const
{
    return kobalt::readingPixels(marginSlider->value());
}

int AppearancePanel::verticalMargin() const
{
    return kobalt::readingPixels(verticalMarginSlider->value());
}

bool AppearancePanel::adjustingMargins() const
{
    return marginSlider->interacting() || verticalMarginSlider->interacting();
}

void AppearancePanel::bindRotation(QObject *context, const std::function<void(int)> &rotate,
                                   const std::function<void()> &automatic,
                                   const std::function<void()> &toggleLock)
{
    for (auto *button : rotationButtons) {
        const int value = button->property("orientation").toInt();
        QObject::connect(button, &QPushButton::clicked, context,
                         [rotate, value] { rotate(value); });
    }
    if (autoRotateOption)
        QObject::connect(autoRotateOption, &QPushButton::clicked, context, automatic);
    if (lockRotationOption)
        QObject::connect(lockRotationOption, &QPushButton::clicked, context, toggleLock);
}

bool AppearancePanel::isRotationControl(QPushButton *button) const
{
    return button
            && (rotationButtons.contains(button) || button == autoRotateOption
                || button == lockRotationOption);
}

void AppearancePanel::syncRotation(bool locked, bool automatic, int manual)
{
    for (auto *button : rotationButtons) {
        button->setEnabled(!locked);
        button->setChecked(!automatic && button->property("orientation").toInt() == manual);
    }
    if (autoRotateOption) {
        autoRotateOption->setEnabled(!locked);
        autoRotateOption->setChecked(automatic);
    }
    if (lockRotationOption) {
        ui::buttonIcon(lockRotationOption,
                       locked ? ui::ControlIcon::Lock : ui::ControlIcon::LockOpen);
        lockRotationOption->setChecked(locked);
    }
}

void AppearancePanel::onHeaderFooterRequested(QObject *context,
                                              const std::function<void()> &requested)
{
    QObject::connect(headerFooterRow, &QPushButton::clicked, context, requested);
}

void AppearancePanel::onPresetChosen(QObject *context,
                                     const std::function<void(headerfooter::Preset)> &chosen)
{
    for (auto *card : presetCards) {
        const auto preset = card->preset();
        QObject::connect(card, &QPushButton::clicked, context,
                         [chosen, preset] { chosen(preset); });
    }
}

void AppearancePanel::onSlotChosen(const std::function<void(int)> &chosen)
{
    slotMap->chosen = chosen;
}

void AppearancePanel::bindSizes(const std::function<void(int)> &padding,
                                const std::function<void(bool, int)> &size)
{
    paddingControl->slider->committed = padding;
    headerSizeControl->slider->committed = [size](int value) { size(false, value); };
    footerSizeControl->slider->committed = [size](int value) { size(true, value); };
}

void AppearancePanel::bindProgress(
        QObject *context,
        const std::function<void(const std::function<void(headerfooter::Layout &)> &)> &editCustom)
{
    for (auto *button : progressBarButtons) {
        using kobalt::headerfooter::BarEdge;
        const auto edge = BarEdge(button->property("bar_edge").toInt());
        QObject::connect(button, &QPushButton::clicked, context, [editCustom, edge] {
            editCustom([edge](kobalt::headerfooter::Layout &custom) {
                custom.progressBar = edge != BarEdge::None;
                // Off keeps the edge, so turning the bar on again restores it.
                if (edge != BarEdge::None)
                    custom.progressBarTop = edge == BarEdge::Top;
            });
        });
    }
    if (progressTicksButton)
        QObject::connect(progressTicksButton, &QPushButton::clicked, context,
                         [editCustom](bool checked) {
                             editCustom([checked](kobalt::headerfooter::Layout &custom) {
                                 custom.progressTicks = checked;
                             });
                         });
}

void AppearancePanel::syncHeaderFooter(const headerfooter::Layout &current,
                                       const headerfooter::Layout &custom,
                                       headerfooter::Preset chromePreset, bool modified)
{
    using namespace kobalt::headerfooter;
    for (auto *card : presetCards) {
        auto configuration =
                card->preset() == Preset::Custom ? custom : presetLayout(card->preset());
        configuration.headerSize = configuration.footerSize = smallSize;
        configuration.headerEnabled = configuration.footerEnabled = true;
        card->setLayout(configuration);
        card->setModified(card->preset() == Preset::Custom && modified);
        card->setChecked(card->preset() == chromePreset);
    }
    headerSizeControl->setSize(current.headerSize, current.headerEnabled);
    footerSizeControl->setSize(current.footerSize, current.footerEnabled);
    paddingControl->setSize(current.stripPadding, true);
    for (auto *button : progressBarButtons)
        button->setChecked(button->property("bar_edge").toInt()
                           == int(kobalt::headerfooter::progressEdge(current)));
    if (progressTicksButton) {
        progressTicksButton->setChecked(current.progressTicks);
        // Ticks need a bar to sit on.
        progressTicksButton->setEnabled(current.progressBar);
    }
    // A modified Custom layout carries a star, as on its card.
    const bool starred = chromePreset == Preset::Custom && modified;
    headerFooterRow->setText(
            starred ? strings::get("header_footer.preset.modified").arg(presetLabel(chromePreset))
                    : presetLabel(chromePreset));
    headerFooterRow->setAccessibleName(
            strings::get("header_footer.slot_value")
                    .arg(strings::get("header_footer.title"),
                         starred ? strings::get("header_footer.preset.modified_name")
                                           .arg(presetLabel(chromePreset))
                                 : presetLabel(chromePreset)));
}

void AppearancePanel::syncSlots(const headerfooter::Layout &current,
                                const headerfooter::Values &values, qreal fraction,
                                const QVector<double> &ticks)
{
    using namespace kobalt::headerfooter;
    kobalt::reader::SlotContents contents;
    for (int slot = 0; slot < slotCount; ++slot)
        contents[slot] = content(current.slotFields[slot], values, current.uppercase[slot]);
    const char *hint = "header_footer.custom_hint";
    if (!current.headerEnabled && !current.footerEnabled)
        hint = "header_footer.both_off_hint";
    else if (!current.headerEnabled)
        hint = "header_footer.header_off_hint";
    else if (!current.footerEnabled)
        hint = "header_footer.footer_off_hint";
    slotHint->setText(strings::get(hint));
    slotMap->setSlots(current, contents);
    slotMap->setProgress(fraction, ticks);
}

bool AppearancePanel::slotsVisible() const
{
    return slotMap && slotMap->isVisible();
}

void AppearancePanel::setProgress(qreal fraction, const QVector<double> &ticks)
{
    slotMap->setProgress(fraction, ticks);
}

void AppearancePanel::setBodyLayout(const ReadingPage::ReflowLayout &layout)
{
    slotMap->setBodyLayout(layout);
}

void AppearancePanel::updateBattery(const headerfooter::Values &values)
{
    slotMap->updateBattery(values);
}
} // namespace kobalt::reader
