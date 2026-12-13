#include "ui/dialogs/choice_modal.h"
#include "ui/controls/panel.h"
#include "text_size_dialog.h"
#include "platform/api/display_refresh.h"
#include "support/percentage_text.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
namespace control = ui::metrics::control;
namespace settings = ui::metrics::settings;

// Two Settings rows drawn at a chosen text size: a value row with a chevron
// and a checkbox row with a description that wraps. The rows use the fonts
// and metrics of CaptionButton's list action and of the Settings checkbox
// option. Those widgets read the global text scale, so the preview paints
// their layout here with its own scale. The checkbox and the chevron keep
// their size, as they do when the interface text grows.
class TextSizePreview final : public QWidget
{
public:
    explicit TextSizePreview(QWidget *parent) : QWidget(parent)
    {
        setObjectName("uiTextSizePreview");
        // Rows that need more room are cut off at the bottom, so the card keeps
        // its size while the slider moves.
        setFixedHeight(ui::px(360));
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void setPercent(int value)
    {
        if (percent == value)
            return;
        percent = value;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));
        const int first = paintValueRow(painter);
        painter.translate(0, first);
        paintCheckRow(painter);
    }

private:
    int percent = TextSizeDialog::minimumPercent;

    QFont scaledFont(int design) const
    {
        return ui::interfaceFont(qRound(ui::px(design) * percent / 100.0));
    }

    // CaptionButton's ListAction presentation, without an icon.
    int paintValueRow(QPainter &painter) const
    {
        const auto label = scaledFont(chrome::labelText.design());
        const auto detail = scaledFont(chrome::descriptionText.design());
        const auto text = strings::get("settings.text_size_sample_title");
        const auto description = strings::get("settings.text_size_sample_description");
        const int left = chrome::inset;
        const int textWidth = qMax(1, width() - left - chrome::actionRight);
        const int labelHeight = ui::interfaceLineHeight(label);
        const int detailHeight = ui::wrappedInterfaceTextHeight(description, detail, textWidth);
        const int height =
                qMax<int>(chrome::listActionHeight, labelHeight + ui::px(40) + detailHeight);
        const int gap = ui::px(12);
        const int top = (height - (labelHeight + gap + detailHeight)) / 2
                - ui::opticalCenterShift(label, label);
        painter.setFont(label);
        painter.setPen(ui::labelInk(this));
        ui::drawInterfaceText(painter, QRect(left, top, textWidth, labelHeight),
                              ui::elideInterfaceText(text, label, textWidth),
                              Qt::AlignVCenter | Qt::AlignLeft);
        const int size = ui::px(28);
        ui::controlIcon(ui::ControlIcon::Next, ui::labelInk(this))
                .paint(&painter,
                       QRect(width() - chrome::chevronRight - size / 2, (height - size) / 2, size,
                             size));
        painter.setFont(detail);
        painter.setPen(ui::noteColor(this));
        ui::drawWrappedInterfaceText(painter,
                                     QRect(left, top + labelHeight + gap, textWidth, detailHeight),
                                     description);
        ui::paintEdges(painter, QRect(0, 0, width(), height), Qt::BottomEdge,
                       ui::dividerColor(this));
        return height;
    }

    // The Settings checkbox option: a square on the right, the label and a
    // description on the left. Larger text makes the label line taller by
    // what it adds to the line height, as DescribedOption does.
    void paintCheckRow(QPainter &painter) const
    {
        const auto label = scaledFont(chrome::labelText.design());
        const auto detail = scaledFont(chrome::descriptionText.design());
        const auto text = strings::get("settings.text_size_sample_second_title");
        const auto description = strings::get("settings.text_size_sample_second_description");
        const int box = chrome::checkSize;
        const int textWidth = qMax(1, width() - 2 * chrome::inset - box - int(settings::toggleGap));
        const int standard =
                ui::interfaceLineHeight(ui::interfaceFont(ui::px(chrome::labelText.design())));
        const int labelHeight =
                settings::checkboxSize + qMax(0, ui::interfaceLineHeight(label) - standard);
        const int descriptionTop = settings::descriptionTop + labelHeight - settings::checkboxSize;
        const int detailHeight = ui::wrappedInterfaceTextHeight(description, detail, textWidth);
        const int height = qMax<int>(chrome::optionHeight,
                                     descriptionTop + detailHeight + settings::descriptionBottom
                                             + 2 * settings::descriptionPadding);
        const int textBottom = descriptionTop + detailHeight;
        const int offset =
                (height - (textBottom - settings::checkboxTop)) / 2 - settings::checkboxTop;
        const int left = chrome::inset;
        painter.setFont(label);
        painter.setPen(ui::labelInk(this));
        ui::drawInterfaceText(
                painter, QRect(left, settings::checkboxTop + offset, textWidth, labelHeight),
                ui::elideInterfaceText(text, label, textWidth), Qt::AlignLeft | Qt::AlignVCenter);
        painter.setFont(detail);
        painter.setPen(ui::themeColors(this).secondaryInk);
        ui::drawWrappedInterfaceText(painter,
                                     QRect(left, descriptionTop + offset, textWidth, detailHeight),
                                     description);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(palette().color(QPalette::WindowText), ui::px(2)));
        painter.setBrush(palette().color(QPalette::Window));
        painter.drawRect(QRectF(width() - chrome::inset - box, (height - box) / 2, box, box)
                                 .adjusted(1, 1, -1, -1));
        painter.restore();
    }
};

namespace {
// The labels of the slider's two ends, centred below the ends of its rail.
class SliderEnds final : public QWidget
{
public:
    SliderEnds(QWidget *parent, const QWidget *slider) : QWidget(parent), slider(slider)
    {
        setObjectName("uiTextSizeEnds");
        setFixedHeight(ui::interfaceLineHeight(ui::interfaceFont(control::captionValueText)));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto font = ui::interfaceFont(control::captionValueText);
        painter.setFont(font);
        painter.setPen(ui::themeColors(this).secondaryInk);
        const int rail = slider->x() - x();
        const auto end = [&](int percent, int center) {
            const auto text = strings::localizedPercent(percent);
            const int width = ui::interfaceTextWidth(text, font);
            const int left = qBound(0, center - width / 2, qMax(0, this->width() - width));
            ui::drawInterfaceText(painter, QRect(left, 0, width, height()), text, Qt::AlignCenter);
        };
        end(TextSizeDialog::minimumPercent, rail + control::sliderInset);
        end(TextSizeDialog::maximumPercent, rail + slider->width() - control::sliderInset);
    }

private:
    const QWidget *slider;
};
} // namespace

TextSizeDialog::TextSizeDialog(QWidget *parent)
    : ui::ChoiceModal(parent,
                      { {}, strings::get("settings.text_size_title"), {}, "uiTextSizeTitle" },
                      { strings::get("common.cancel"), "uiTextSizeCancel" },
                      { strings::get("common.apply"), "uiTextSizeApply" })
{
    setObjectName("uiTextSizeDialog");
    auto *content = card();
    auto *controls = new ui::Panel(content);
    // The rule below the title, as a list below a choice sheet's title has.
    controls->setDividers(Qt::TopEdge);
    controls->setObjectName("uiTextSizeControls");
    auto *rows = new QVBoxLayout(controls);
    rows->setContentsMargins(chrome::inset, ui::px(28), chrome::inset, ui::px(32));
    rows->setSpacing(0);
    readout = new ui::InterfaceLabel(controls);
    readout->setObjectName("uiTextSizeValue");
    readout->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(readout, ui::looks::font(chrome::labelText));
    readout->setFixedHeight(ui::interfaceLineHeight(ui::interfaceFont(chrome::labelText)));
    rows->addWidget(readout);
    rows->addSpacing(ui::px(20));
    // The Text and Layout panels' slider, without the caption beside it.
    const auto title = strings::get("settings.text_size_title");
    auto *line = ui::horizontalRow();
    auto *smaller = new ui::StepButton(ui::ControlIcon::Minus, controls);
    smaller->setObjectName("uiTextSizeSmaller");
    smaller->setAccessibleName(strings::get("controls.decrease").arg(title.toLower()));
    slider = new ui::SettingSlider(controls, minimumPercent, maximumPercent, stepPercent);
    slider->setObjectName("uiTextSizeSlider");
    slider->setAccessibleName(title);
    QVector<int> stops;
    for (int percent = minimumPercent; percent <= maximumPercent; percent += stepPercent)
        stops.append(percent);
    slider->setMarkers(stops, ui::SettingSlider::MarkerMode::Stops);
    auto *larger = new ui::StepButton(ui::ControlIcon::Plus, controls);
    larger->setObjectName("uiTextSizeLarger");
    larger->setAccessibleName(strings::get("controls.increase").arg(title.toLower()));
    line->addWidget(smaller, 0, Qt::AlignVCenter);
    line->addWidget(slider, 1);
    line->addWidget(larger, 0, Qt::AlignVCenter);
    rows->addLayout(line);
    rows->addSpacing(ui::px(4));
    rows->addWidget(new SliderEnds(controls, slider));
    // The note and the gap above it are shown and hidden together.
    noteRow = new QWidget(controls);
    auto *noteRows = new QVBoxLayout(noteRow);
    noteRows->setContentsMargins(0, ui::px(20), 0, 0);
    auto *largePrint = new ui::InterfaceLabel(noteRow);
    largePrint->setObjectName("uiTextSizeNote");
    largePrint->setWordWrap(true);
    largePrint->setBalancedWrapping(true);
    largePrint->setAlignment(Qt::AlignCenter);
    largePrint->setSecondaryInk(true);
    ui::setTreeLook(largePrint, ui::looks::font(chrome::descriptionText));
    noteRows->addWidget(largePrint);
    noteRow->hide();
    rows->addWidget(noteRow);
    note = largePrint;
    less = smaller;
    more = larger;
    auto *heading = new ui::ListHeader(content);
    heading->setObjectName("uiTextSizePreviewHeading");
    heading->setShaded(true);
    heading->setCaptions(strings::get("reader.appearance_preview").toUpper());
    heading->setFixedHeight(heading->sizeHint().height());
    preview = new TextSizePreview(content);
    // The heading row is first and the actions are last.
    content->rows()->insertWidget(1, controls);
    content->rows()->insertWidget(2, heading);
    content->rows()->insertWidget(3, preview);

    connect(smaller, &QPushButton::clicked, slider, [this] { slider->nudge(-1); });
    connect(larger, &QPushButton::clicked, slider, [this] { slider->nudge(1); });
    connect(slider, &QSlider::valueChanged, this, [this](int percent) { showValue(percent); });
    connect(secondaryButton(), &QPushButton::clicked, this, [this] { finish(false); });
    connect(primaryButton(), &QPushButton::clicked, this, [this] { finish(true); });
    dismissed = [this] { finish(false); };
    for (auto *widget : findChildren<QWidget *>())
        platform::textRefresh(widget);
    platform::textRefresh(this);
    showValue(minimumPercent);
}

void TextSizeDialog::open(int currentPercent, int defaultPercent, DefaultNote defaultNote)
{
    initial = qBound(int(minimumPercent),
                     minimumPercent
                             + qRound(double(currentPercent - minimumPercent) / stepPercent)
                                     * stepPercent,
                     int(maximumPercent));
    if (defaultNote != DefaultNote::None)
        note->setText(strings::get(defaultNote == DefaultNote::LargePrint
                                           ? "settings.text_size_large_print"
                                           : "settings.text_size_system")
                              .arg(strings::localizedPercent(defaultPercent)));
    noteRow->setVisible(defaultNote != DefaultNote::None);
    slider->setValue(initial);
    showValue(initial);
    setGeometry(parentWidget()->rect());
    fitCard();
    QWidget::show();
    raise();
    setFocus();
}

int TextSizeDialog::value() const
{
    return slider->value();
}

void TextSizeDialog::showValue(int percent)
{
    // Only the value, the slider, the preview and the buttons that change
    // repaint. The card keeps its size, so the rest of the modal stays.
    readout->setText(strings::localizedPercent(percent));
    preview->setPercent(percent);
    less->setEnabled(percent > minimumPercent);
    more->setEnabled(percent < maximumPercent);
    primaryButton()->setEnabled(percent != initial);
}

void TextSizeDialog::finish(bool apply)
{
    if (isHidden())
        return;
    const int percent = value();
    hide();
    // The callback may delete this dialog.
    if (apply && percent != initial) {
        if (auto callback = applied)
            callback(percent);
    } else if (auto callback = cancelled) {
        callback();
    }
}
} // namespace kobalt::reader
