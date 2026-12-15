#include "header_footer_style.h"
#include "support/percentage_text.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
using headerfooter::Content;
using headerfooter::Field;

constexpr qreal batteryWarningSampleOpacity = 0.55;

qreal previewOpacity(bool batterySample, bool greyscale)
{
    if (batterySample)
        return batteryWarningSampleOpacity;
    return greyscale ? headerfooter::greyscaleOpacity : 1.0;
}

bool needsBatteryWarningSample(Field field, const Content &content)
{
    return field == Field::BatteryWarning && content.empty();
}

Content batteryWarningSample()
{
    constexpr int sampleBattery = 15;
    Content content;
    content.text = strings::percentage(sampleBattery);
    content.batteryIcon = true;
    content.battery = sampleBattery;
    return content;
}

QLabel *barTitle(QWidget *parent, const char *name)
{
    auto *title = new ui::InterfaceLabel(parent);
    title->setObjectName(name);
    title->setTextFormat(Qt::PlainText);
    ui::setTreeLook(title, ui::looks::brand(metrics::chrome::titleText).transparent());
    return title;
}
} // namespace kobalt::reader
