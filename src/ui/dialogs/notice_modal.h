#pragma once
#include "ui/controls/buttons/action_button.h"
#include <QBoxLayout>

#include "modal_overlay.h"
#include "modal_action.h"
#include "modal_content.h"

namespace kobalt::ui {
class NoticeModal : public ModalOverlay
{
public:
    NoticeModal(QWidget *parent, const ModalContent &content, const ModalAction &action);

    QLabel *titleLabel() const { return title; }

    QLabel *descriptionLabel() const { return description; }

    ActionButton *primaryButton() const { return primary; }

private:
    QLabel *title;
    QLabel *description;
    ActionButton *primary;
};
} // namespace kobalt::ui
