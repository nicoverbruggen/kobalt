#pragma once
#include "platform/api/keyboard_controller.h"
#include <QPointer>
#include <QJsonObject>

namespace kobalt::ui {
class ChoiceModal;
}

namespace kobalt::reader {
void showSleepGreeting(QWidget *surface, QObject *context, const KeyboardFactory &keyboard,
                       QPointer<ui::ChoiceModal> &greetingEditor,
                       std::unique_ptr<KeyboardController> &greetingKeyboard,
                       const QJsonObject &preferences,
                       std::function<void(const QJsonObject &)> apply);
}
