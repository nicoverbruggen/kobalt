#include "text_preset_style.h"
#include "ui/style/metrics.h"

namespace kobalt::reader::presetStyle {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;

int cardHeight()
{
    return ui::px(150);
}

int actionsHeight()
{
    return ui::px(84);
}
} // namespace kobalt::reader::presetStyle
