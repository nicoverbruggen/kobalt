#pragma once
#include "platform/api/reader_brand.h"
#include "reading/header_footer.h"
#include "ui/style/private_text.h"

class QLabel;
class QWidget;

namespace kobalt::reader {
// Narrow PocketBooks offer Phone alongside the other presets, but start with Kobalt.
inline headerfooter::Selection selectHeaderFooter(const QJsonObject &preferences, bool phoneLayout,
                                                  ReaderBrand brand)
{
    return headerfooter::select(preferences, phoneLayout && brand != ReaderBrand::PocketBook);
}

constexpr auto stripDigits = ui::TextDigits::Tabular;
qreal previewOpacity(bool batterySample, bool greyscale);
bool needsBatteryWarningSample(headerfooter::Field field, const headerfooter::Content &content);
headerfooter::Content batteryWarningSample();
QLabel *barTitle(QWidget *parent, const char *name);
} // namespace kobalt::reader
