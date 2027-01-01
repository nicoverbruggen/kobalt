#include "sleep_greeting.h"
#include "model/sleep_settings.h"
#include "platform/api/display_refresh.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/controls/text_field.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/modal_content.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QHBoxLayout>
#include <QPushButton>

namespace kobalt::reader {
namespace metrics = ui::metrics;

void showSleepGreeting(QWidget *surface, QObject *context, const KeyboardFactory &keyboard,
                       QPointer<ui::ChoiceModal> &greetingEditor,
                       std::unique_ptr<KeyboardController> &greetingKeyboard,
                       const QJsonObject &preferences,
                       std::function<void(const QJsonObject &)> apply)
{
    if (greetingEditor || !keyboard)
        return;
    auto *dialog = new ui::ChoiceModal(
            surface,
            { strings::get("sleep.greeting_hint"), strings::get("sleep.greeting_title"), {} },
            { strings::get("common.cancel"), "sleepGreetingCancel" },
            { strings::get("common.ok"), "sleepGreetingSave" });
    greetingEditor = dialog;
    dialog->setObjectName("sleepGreeting");
    dialog->setDimmed(true);
    dialog->setGeometry(surface->rect());
    auto *card = dialog->card();
    auto *editor = new ui::TextField(card);
    editor->setObjectName("sleepGreetingInput");
    dialog->setFocusProxy(editor);
    dialog->primaryButton()->setFocusPolicy(Qt::TabFocus);
    editor->setMaxLength(sleep::greetingLength);
    editor->setText(preferences.value(sleep::greetingKey).toString());
    editor->setPlaceholderText(strings::get("sleep.goodnight"));
    editor->setAccessibleName(strings::get("sleep.greeting_title"));
    editor->setInputMethodHints(Qt::ImhNoPredictiveText);
    ui::setLook(editor,
                ui::looks::font(metrics::chrome::labelText)
                        .edged(metrics::control::border, ui::Tone::Disabled)
                        .padded(0)
                        .filled(ui::Tone::Paper)
                        .inked(ui::Tone::Ink));
    editor->setTextMargins(metrics::notice::cardMargins.left(), 0,
                           metrics::notice::cardMargins.right(), 0);
    editor->setMinimumHeight(metrics::chrome::actionHeight);
    auto *inputRow = new QWidget(card);
    auto *inputLayout = new QHBoxLayout(inputRow);
    inputLayout->setContentsMargins(metrics::notice::cardMargins.left(),
                                    metrics::notice::cardMargins.top(),
                                    metrics::notice::cardMargins.right(), metrics::notice::cardGap);
    inputLayout->addWidget(editor);
    card->rows()->insertWidget(1, inputRow);
    const auto close = [&greetingEditor, &greetingKeyboard] {
        if (!greetingEditor)
            return;
        if (greetingKeyboard) {
            greetingKeyboard->hide();
            greetingKeyboard->submitted = {};
        }
        greetingEditor->hide();
        greetingKeyboard.reset();
        greetingEditor->deleteLater();
        greetingEditor.clear();
    };
    const auto submit = [&preferences, &greetingEditor, context, apply, editor, close] {
        auto next = preferences;
        editor->finishComposition();
        const auto text = editor->text().simplified();
        // An empty greeting brings back "Goodnight".
        if (text.isEmpty())
            next.remove(sleep::greetingKey);
        else
            next[sleep::greetingKey] = text;
        // Native submission runs inside the controller; close after it returns.
        greetingEditor->hide();
        qt::later(0, context, close);
        apply(next);
    };
    QObject::connect(dialog->secondaryButton(), &QPushButton::clicked, context, close);
    QObject::connect(dialog->primaryButton(), &QPushButton::clicked, context, submit);
    QObject::connect(editor, &QLineEdit::returnPressed, context, submit);
    dialog->dismissed = close;
    greetingKeyboard = keyboard(dialog, editor);
    greetingKeyboard->setSubmitText(strings::get("common.ok"));
    greetingKeyboard->submitted = submit;
    dialog->show();
    dialog->raise();
    editor->setFocus();
    greetingKeyboard->show();
    dialog->keepAboveKeyboard(inputLayout);
    dialog->resized = [&greetingKeyboard] {
        if (greetingKeyboard)
            greetingKeyboard->place();
    };
    for (auto *widget : dialog->findChildren<QWidget *>())
        platform::textRefresh(widget);
}
} // namespace kobalt::reader
