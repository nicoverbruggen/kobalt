#pragma once
#include "ui/controls/buttons/action_button.h"
#include <QBoxLayout>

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
    QLineEdit *addPageKeypad(const QString &prefix, const QString &placeholder = {});

    QLabel *titleLabel() const { return title; }

    QLabel *descriptionLabel() const { return description; }

    ActionButton *primaryButton() const { return primary; }

    ActionButton *secondaryButton() const { return secondary; }

private:
    QLabel *title;
    QLabel *description;
    ActionButton *primary;
    ActionButton *secondary;
};
} // namespace kobalt::ui
