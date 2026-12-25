#include "choice_modal.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "platform/api/keyboard_state.h"
#include "platform/api/reader_root.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QGridLayout>
#include "ui/controls/buttons/button.h"
#include "ui/controls/paging.h"
#include "ui/controls/text_field.h"

namespace kobalt::ui {
ChoiceModal::ChoiceModal(QWidget *parent, const ModalContent &content,
                         const ModalAction &secondaryAction, const ModalAction &primaryAction)
    : ModalOverlay(parent)
{
    setDimmed(true);
    const auto heading = modalContent(card(), content);
    title = heading.title;
    description = heading.description;
    secondary = makeModalButton(card(), secondaryAction, false);
    primary = makeModalButton(card(), primaryAction, true);
    card()->adaptiveActions({ secondary, primary });
    setStandardModal(true);
}

void ChoiceModal::resizeEvent(QResizeEvent *event)
{
    ModalOverlay::resizeEvent(event);
    if (resized)
        resized();
    fitInput();
}

bool ChoiceModal::eventFilter(QObject *object, QEvent *event)
{
    if (platform::RefreshHintChange::is(event, platform::RefreshHint::KeyboardBounds))
        fitInput();
    return ModalOverlay::eventFilter(object, event);
}

void ChoiceModal::keepAboveKeyboard(QBoxLayout *layout)
{
    input = layout;
    fitInput();
}

void ChoiceModal::fitInput()
{
    if (!input)
        return;
    const auto bounds = platform::keyboardBounds(platform::readerRoot(this));
    const int bottom = bounds.isEmpty() ? height() : mapFrom(window(), bounds.topLeft()).y();
    const auto &margins = metrics::notice::cardMargins;
    setCardArea(bounds.isEmpty() ? QRect() : QRect(0, 0, width(), qMax(1, bottom)));
    // Undo what an earlier, shorter area needed.
    input->setContentsMargins(margins.left(), margins.top(), margins.right(),
                              metrics::notice::cardGap);
    if (descriptionLabel())
        descriptionLabel()->show();
    fitCard();
    if (bounds.isEmpty())
        return;
    if (card()->height() > bottom && width() > height())
        card()->fitToWidth(width() - 2 * int(metrics::notice::sideClearance));
    // Keep the input and actions above the keyboard on short landscapes.
    // The placeholder still shows the default when the hint does not fit.
    if (card()->height() > bottom) {
        if (descriptionLabel())
            descriptionLabel()->hide();
        input->setContentsMargins(margins.left(), 0, margins.right(), 0);
        card()->fitToWidth(card()->width());
    }
    centerCard();
    // Changed margins invalidate nested layout constraints on the next turn.
    qt::later(0, this, [this] {
        card()->fitToWidth(card()->width());
        centerCard();
    });
}

QLineEdit *ChoiceModal::addPageKeypad(const QString &prefix, const QString &placeholder)
{
    namespace chrome = metrics::chrome;
    auto *content = card();
    auto *entry = new QWidget(content);
    auto *layout = new QVBoxLayout(entry);
    // A short screen has no height to spare, and the keypad stays on the
    // page of its input.
    const int bottom = parentWidget()->height() >= ui::px(900)
            ? int(metrics::notice::cardMargins.bottom())
            : ui::px(20);
    layout->setContentsMargins(chrome::inset, 0, chrome::inset, bottom);
    ui::setTreeLook(descriptionLabel(), ui::looks::font(chrome::labelText));
    layout->setSpacing(metrics::notice::cardGap);
    auto *number = new ui::TextField(entry);
    number->setObjectName(prefix + "Number");
    number->setAccessibleName(titleLabel()->text());
    number->setAttribute(Qt::WA_InputMethodEnabled, false);
    number->setAlignment(Qt::AlignCenter);
    number->setMinimumHeight(chrome::actionHeight);
    ui::setLook(number, ui::looks::font(chrome::labelText).edged(1, ui::Tone::Disabled));
    number->setPlaceholderText(placeholder);
    primaryButton()->setEnabled(false);
    layout->addWidget(number);
    auto *keys = new QGridLayout;
    keys->setSpacing(ui::px(12));
    layout->addLayout(keys);
    const int columns = parentWidget()->width() > parentWidget()->height() ? 6 : 3;
    for (int position = 0; position < 12; ++position) {
        // Landscape keeps digits together and puts Clear after Backspace.
        const int i =
                columns == 6 && position >= 9 ? (position == 11 ? 9 : position + 1) : position;
        const QString value = i < 9 ? QString::number(i + 1) : i == 10 ? "0" : QString();
        auto *button =
                ui::makeButton(entry, nullptr, qPrintable(prefix + "Key" + QString::number(i)),
                               value, [number, value, i] {
                                   if (i == 9)
                                       number->clear();
                                   else if (i == 11)
                                       number->backspace();
                                   else
                                       number->insert(value);
                               });
        button->setFocusPolicy(Qt::NoFocus);
        auto key = ui::looks::font(i == 9 ? int(chrome::descriptionText) : int(chrome::queryText))
                           .edged(ui::px(2), ui::Tone::Disabled)
                           .rounded(ui::px(12))
                           .fixedHeight(columns == 6 ? ui::px(80) : int(chrome::actionHeight))
                           .filled(ui::Tone::Paper)
                           .inked(ui::Tone::Ink)
                           .padded(0);
        key.pressed.fill = ui::Tone::Pressed;
        ui::setLook(button, key);
        if (i == 9) {
            button->setText(strings::get("search_panel.clear_number"));
            button->setAccessibleName(strings::get("search_panel.clear_page"));
        } else if (i == 11) {
            ui::buttonIcon(button, ui::ControlIcon::KeyboardBackspace);
            button->setIconSize(QSize(ui::px(48), ui::px(48)));
            button->setAccessibleName(strings::get("search_panel.erase_digit"));
        }
        keys->addWidget(button, position / columns, position % columns);
    }
    content->rows()->insertWidget(1, entry);
    return number;
}
} // namespace kobalt::ui
