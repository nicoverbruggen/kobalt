#pragma once
#include "ui/controls/buttons/action_button.h"
#include <QBoxLayout>
#include <functional>

class QLineEdit;
#include "modal_overlay.h"
#include "modal_action.h"
#include "modal_content.h"

namespace kobalt::ui {
class ChoiceModal : public ModalOverlay
{
public:
    ChoiceModal(QWidget *parent, const ModalContent &content, const ModalAction &secondary,
                const ModalAction &primary);
    // Keeps the card above the open keyboard, also when the keyboard changes its size.
    // The parent must be the reader, which gets the news about the keyboard. `input` holds the
    // text field, with the normal card margins around it.
    void keepAboveKeyboard(QBoxLayout *input);
    // Places the keyboard after a rotation gave the dialog a new size.
    std::function<void()> resized;
    QLineEdit *addPageKeypad(const QString &prefix, const QString &placeholder = {});

    QLabel *titleLabel() const { return title; }

    QLabel *descriptionLabel() const { return description; }

    ActionButton *primaryButton() const { return primary; }

    ActionButton *secondaryButton() const { return secondary; }

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void fitInput();
    QBoxLayout *input = nullptr;
    QLabel *title;
    QLabel *description;
    ActionButton *primary;
    ActionButton *secondary;
};
} // namespace kobalt::ui
