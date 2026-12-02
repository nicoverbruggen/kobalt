#pragma once
#include <functional>
class QObject;
class QWidget;

namespace kobalt::nickel_qt5 {
// Find Nickel's existing More > Settings lists and observe new ones through
// Qt. This also covers lists whose constructor ran before Kobalt was ready.
void watchSettings(QObject *owner, std::function<void(QWidget *)> install);
} // namespace kobalt::nickel_qt5
