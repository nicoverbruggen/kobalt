#pragma once
#include "ui/controls/buttons/action_button.h"
#include <QBoxLayout>

namespace kobalt::ui {
struct ModalAction
{
    QString text;
    QString name;
};

ActionButton *makeModalButton(QWidget *parent, const ModalAction &action, bool primary);
// The primary action has a bold label. A choice can move that weight to the
// safer action, as the sync choice does when the synced position is behind.
void setModalActionPrimary(ActionButton *button, bool primary);

bool updateModalDivider(QWidget *widget, bool divider);
} // namespace kobalt::ui
