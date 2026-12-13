#include "header_footer_style.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "settings_panel.h"
#include "app/reader/views/reading_page.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"

#include <QPainter>
#include <QResizeEvent>
#include <QtMath>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace headerFooterMetrics = metrics::headerFooter;
using headerfooter::Content;
using headerfooter::Field;
using headerfooter::Layout;
using headerfooter::Preset;
using ui::px;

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
