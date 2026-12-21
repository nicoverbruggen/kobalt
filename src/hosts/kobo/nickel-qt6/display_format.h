#pragma once
class QBackingStore;
class QWidget;

namespace kobalt {
void installDisplayFormatHook();
void setDisplayFormatWindow(QWidget *widget);
void verifyDisplayFormat(QBackingStore *store);
} // namespace kobalt

namespace kobalt::nickel_qt6 {
bool installSystemGrayscale();
bool systemGrayscaleEnabled();
void setSystemGrayscale(bool enabled);
} // namespace kobalt::nickel_qt6
