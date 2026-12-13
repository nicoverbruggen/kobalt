#include "ui/dialogs/choice_modal.h"
#include "ui/controls/panel.h"
#include "swipe_limits_dialog.h"
#include "platform/api/display_refresh.h"
#include "support/percentage_text.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/sliders/range_slider.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
namespace control = ui::metrics::control;

SwipeLimitsDialog::SwipeLimitsDialog(QWidget *parent, bool hasWarmth)
    : ui::ChoiceModal(parent,
                      { strings::get(hasWarmth ? "swipe_limits.description"
                                               : "swipe_limits.description_brightness"),
                        strings::get("swipe_limits.title"),
                        {},
                        "swipeLimitsTitle" },
                      { strings::get("common.cancel"), "swipeLimitsCancel" },
                      { strings::get("common.apply"), "swipeLimitsApply" })
{
    setObjectName("swipeLimitsDialog");
    ui::setTreeLook(descriptionLabel(), ui::looks::font(chrome::descriptionText));
    descriptionLabel()->setObjectName("swipeLimitsDescription");
    auto *content = card();
    int row = 1;
    const auto addPanel = [&](Channel &channel, const char *name, const char *title) {
        auto *panel = new ui::Panel(content);
        // The rule below the title, as in the text size dialog.
        panel->setDividers(Qt::TopEdge);
        panel->setObjectName(QString::fromLatin1(name) + "Panel");
        auto *rows = new QVBoxLayout(panel);
        rows->setContentsMargins(chrome::inset, ui::px(24), chrome::inset, ui::px(28));
        rows->setSpacing(0);
        addChannel(channel, panel, rows, name, strings::get(title));
        content->rows()->insertWidget(row++, panel);
    };
    addPanel(brightness, "swipeLimitsBrightness", "light_panel.brightness");
    if (hasWarmth)
        addPanel(warmth, "swipeLimitsWarmth", "light_panel.warmth");

    connect(secondaryButton(), &QPushButton::clicked, this, [this] { finish(false); });
    connect(primaryButton(), &QPushButton::clicked, this, [this] { finish(true); });
    dismissed = [this] { finish(false); };
    for (auto *widget : findChildren<QWidget *>())
        platform::textRefresh(widget);
    platform::textRefresh(this);
}

void SwipeLimitsDialog::addChannel(Channel &channel, QWidget *parent, QVBoxLayout *rows,
                                   const char *name, const QString &title)
{
    channel.name = QString::fromLatin1(name);
    auto *heading = new ui::InterfaceLabel(title, parent);
    heading->setObjectName(channel.name + "Title");
    ui::setTreeLook(heading, ui::looks::font(chrome::labelText));
    rows->addWidget(heading);
    rows->addSpacing(ui::px(12));
    channel.slider = new ui::RangeSlider(parent, swipeLimits::minimum, swipeLimits::maximum,
                                         swipeLimits::gap);
    channel.slider->setObjectName(channel.name);
    channel.slider->setAccessibleName(title);
    channel.slider->changed = [this](int, int) { showValues(); };
    rows->addWidget(channel.slider);
    rows->addSpacing(ui::px(8));
    // Below the rail: the lowest value under its left end, the highest under
    // its right end. Each value is a button that opens the keypad.
    auto *values = new QHBoxLayout;
    values->setContentsMargins(0, 0, 0, 0);
    values->setSpacing(ui::px(16));
    const auto caption = [parent](const QString &text, const QString &objectName) {
        auto *label = new ui::InterfaceLabel(text, parent);
        label->setObjectName(objectName);
        label->setSecondaryInk(true);
        ui::setTreeLook(label, ui::looks::font(chrome::descriptionText).captionInk());
        return label;
    };
    const auto valueButton = [this, parent, &channel](End end, const QString &objectName) {
        auto *button = ui::makeButton(parent, nullptr, qPrintable(objectName), {},
                                      [this, &channel, end] { openKeypad(channel, end); });
        button->setFocusPolicy(Qt::NoFocus);
        // The page keypad's key, smaller: an outlined, rounded box says that
        // the value can be tapped.
        auto look = ui::looks::font(chrome::labelText)
                            .edged(ui::px(2), ui::Tone::Disabled)
                            .rounded(ui::px(12))
                            .fixedHeight(control::stepSize)
                            .minimumWidth(ui::px(132))
                            .filled(ui::Tone::Paper)
                            .inked(ui::Tone::Ink)
                            .padded(0, ui::px(20));
        look.pressed.fill = ui::Tone::Pressed;
        ui::setLook(button, look);
        return button;
    };
    values->addWidget(caption(strings::get("swipe_limits.lowest"), channel.name + "LowCaption"), 0,
                      Qt::AlignVCenter);
    channel.low = valueButton(End::Low, channel.name + "Low");
    values->addWidget(channel.low);
    values->addStretch(1);
    channel.high = valueButton(End::High, channel.name + "High");
    values->addWidget(caption(strings::get("swipe_limits.highest"), channel.name + "HighCaption"),
                      0, Qt::AlignVCenter);
    values->addWidget(channel.high);
    rows->addLayout(values);
}

void SwipeLimitsDialog::open(const Limits &limits)
{
    initial = limits;
    brightness.slider->setValues(limits.brightness.lowest, limits.brightness.highest);
    if (warmth.slider)
        warmth.slider->setValues(limits.warmth.lowest, limits.warmth.highest);
    showValues();
    setGeometry(parentWidget()->rect());
    fitCard();
    QWidget::show();
    raise();
    setFocus();
}

SwipeLimitsDialog::Limits SwipeLimitsDialog::value() const
{
    Limits limits = initial;
    limits.brightness = { brightness.slider->low(), brightness.slider->high() };
    if (warmth.slider)
        limits.warmth = { warmth.slider->low(), warmth.slider->high() };
    return limits;
}

void SwipeLimitsDialog::showValues()
{
    for (const auto *channel : { &brightness, &warmth }) {
        if (!channel->slider)
            continue;
        channel->low->setText(strings::localizedPercent(channel->slider->low()));
        channel->high->setText(strings::localizedPercent(channel->slider->high()));
        channel->low->setAccessibleName(strings::get("swipe_limits.lowest") + ' '
                                        + channel->low->text());
        channel->high->setAccessibleName(strings::get("swipe_limits.highest") + ' '
                                         + channel->high->text());
    }
    primaryButton()->setEnabled(value() != initial);
}

void SwipeLimitsDialog::openKeypad(Channel &channel, End end)
{
    closeKeypad();
    auto *slider = channel.slider;
    const bool low = end == End::Low;
    // The value can go up to the other handle, less the gap.
    const int first = low ? slider->minimum() : slider->low() + slider->gap();
    const int last = low ? slider->high() - slider->gap() : slider->maximum();
    const bool isWarmth = &channel == &warmth;
    const char *titleKey = isWarmth
            ? (low ? "swipe_limits.lowest_warmth" : "swipe_limits.highest_warmth")
            : (low ? "swipe_limits.lowest_brightness" : "swipe_limits.highest_brightness");
    auto *dialog = new ui::ChoiceModal(
            parentWidget(),
            { strings::get("swipe_limits.enter_value")
                      .arg(strings::localizedPercent(first), strings::localizedPercent(last)),
              strings::get(titleKey),
              {},
              "swipeLimitsKeypadTitle" },
            { strings::get("common.cancel"), "swipeLimitsKeypadCancel" },
            { strings::get("swipe_limits.set"), "swipeLimitsKeypadSet" });
    dialog->setObjectName("swipeLimitsKeypad");
    keypad = dialog;
    auto *number = dialog->addPageKeypad("swipeLimitsKeypad",
                                         QString::number(low ? slider->low() : slider->high()));
    const auto parsed = [number, first, last] {
        bool ok = false;
        const int value = number->text().toInt(&ok);
        return ok && value >= first && value <= last ? value : -1;
    };
    connect(number, &QLineEdit::textChanged, dialog,
            [dialog, parsed] { dialog->primaryButton()->setEnabled(parsed() >= 0); });
    const auto set = [this, slider, low, parsed] {
        const int value = parsed();
        if (value < 0)
            return;
        if (low)
            slider->setValues(value, slider->high());
        else
            slider->setValues(slider->low(), value);
        closeKeypad();
    };
    connect(number, &QLineEdit::returnPressed, dialog, set);
    connect(dialog->primaryButton(), &QPushButton::clicked, dialog, set);
    connect(dialog->secondaryButton(), &QPushButton::clicked, dialog, [this] { closeKeypad(); });
    dialog->dismissed = [this] { closeKeypad(); };
    if (prepareKeypad)
        prepareKeypad(dialog);
    dialog->setGeometry(parentWidget()->rect());
    dialog->fitCard();
    dialog->show();
    dialog->raise();
    number->setFocus();
}

void SwipeLimitsDialog::closeKeypad()
{
    if (!keypad)
        return;
    keypad->hide();
    keypad->deleteLater();
    keypad = nullptr;
    if (isVisible())
        setFocus();
}

void SwipeLimitsDialog::finish(bool apply)
{
    if (isHidden())
        return;
    closeKeypad();
    const auto limits = value();
    hide();
    // The callback may delete this dialog.
    if (apply && limits != initial) {
        if (auto callback = applied)
            callback(limits);
    } else if (auto callback = cancelled) {
        callback();
    }
}
} // namespace kobalt::reader
