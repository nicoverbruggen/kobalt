#pragma once
#include <QStringList>

namespace kobalt::desktop {
class Window;
void openScreen(Window &window, QStringList route, const QString &book);
} // namespace kobalt::desktop
