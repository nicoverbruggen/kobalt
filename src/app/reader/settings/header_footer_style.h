#pragma once
#include "reading/header_footer.h"
#include "ui/style/private_text.h"

class QLabel;
class QWidget;

namespace kobalt::reader {
constexpr auto stripDigits = ui::TextDigits::Tabular;
qreal previewOpacity(bool batterySample, bool greyscale);
bool needsBatteryWarningSample(headerfooter::Field field, const headerfooter::Content &content);
headerfooter::Content batteryWarningSample();
QLabel *barTitle(QWidget *parent, const char *name);
} // namespace kobalt::reader
