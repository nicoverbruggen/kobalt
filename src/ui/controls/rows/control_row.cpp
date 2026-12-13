#include "control_row.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/qt_font.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include <QResizeEvent>
#include <QGridLayout>
#include <utility>
#include "row_layout.h"

namespace kobalt::ui {
namespace {
// QWidgetItem measures a widget through its layout when one is installed.
// Keep that path consistent with ControlRow's width-dependent height.
class ControlGrid final : public QGridLayout
{
public:
    explicit ControlGrid(ControlRow *row) : QGridLayout(row), row(row) { }

    bool hasHeightForWidth() const override { return true; }

    int heightForWidth(int width) const override { return row->heightForWidth(width); }

    void setGeometry(const QRect &bounds) override
    {
        row->fitWidth(bounds.width());
        QGridLayout::setGeometry(bounds);
    }

private:
    ControlRow *row;
};
} // namespace

ControlRow::ControlRow(QWidget *parent) : QWidget(parent)
{
    auto *grid = new ControlGrid(this);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(metrics::control::itemGap);
    captionArea = new QWidget(this);
    controlArea = new QWidget(this);
    controlLayout = horizontalRow();
    controlArea->setLayout(controlLayout);
    auto policy = sizePolicy();
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    arrange(width());
}

void ControlRow::setMarkerBand(int height)
{
    markerBand = height;
    arrange(width());
}

void ControlRow::setCaptionOverhang(bool enabled)
{
    if (overhang == enabled)
        return;
    overhang = enabled;
    arrange(width());
}

int ControlRow::captionWidth() const
{
    return metrics::control::captionWidth + (overhang ? int(metrics::control::itemGap) : 0);
}

int ControlRow::heightForWidth(int width) const
{
    const bool compact = stackedAt(width);
    const int captionWidth = compact ? width : this->captionWidth();
    const auto measure = [](QLayout *layout, int width) {
        return !layout                        ? 0
                : layout->hasHeightForWidth() ? layout->totalHeightForWidth(qMax(1, width))
                                              : layout->sizeHint().height();
    };
    const auto *captionLayout = captionArea->layout();
    const int captionHeight = measure(captionArea->layout(), captionWidth)
            - (captionLayout ? captionLayout->contentsMargins().top() : 0)
            + (compact ? 0 : markerBand);
    const int controlsHeight = measure(
            controlLayout,
            compact ? width : width - metrics::control::captionWidth - metrics::control::itemGap);
    return compact ? captionHeight + metrics::control::itemGap + controlsHeight
                   : qMax(captionHeight, controlsHeight);
}

QSize ControlRow::sizeHint() const
{
    const int width = metrics::control::captionWidth + px(480) + metrics::control::itemGap;
    return { width, heightForWidth(width) };
}

QSize ControlRow::minimumSizeHint() const
{
    return { 0, heightForWidth(width()) };
}

bool ControlRow::stackedAt(int width)
{
    return width < metrics::control::captionWidth + px(480) + metrics::control::itemGap;
}

void ControlRow::fitWidth(int width)
{
    if (stackedAt(width) != stacked)
        arrange(width);
}

void ControlRow::resizeEvent(QResizeEvent *)
{
    arrange(width());
}

void ControlRow::arrange(int width)
{
    const bool wasStacked = std::exchange(stacked, stackedAt(width));
    setProperty("caption_stacked", stacked);
    if (stacked != wasStacked && stackedChanged)
        stackedChanged(stacked);
    captionArea->setMinimumWidth(stacked ? 0 : captionWidth());
    captionArea->setMaximumWidth(stacked ? QWIDGETSIZE_MAX : captionWidth());
    if (auto *rows = captionArea->layout()) {
        auto margins = rows->contentsMargins();
        margins.setTop(stacked ? 0 : markerBand);
        rows->setContentsMargins(margins);
    }
    auto *grid = static_cast<QGridLayout *>(layout());
    grid->removeWidget(captionArea);
    grid->removeWidget(controlArea);
    grid->addWidget(captionArea, 0, 0, 1, stacked ? 2 : 1);
    grid->addWidget(controlArea, stacked ? 1 : 0, stacked ? 0 : 1, 1, stacked ? 2 : 1);
    // A caption with an overhang contains the gap before the controls.
    grid->setHorizontalSpacing(!stacked && overhang ? 0 : int(metrics::control::itemGap));
    grid->setColumnStretch(0, stacked ? 1 : 0);
    grid->setColumnStretch(1, stacked ? 0 : 1);
    updateGeometry();
}

ControlRow *controlRowOf(QWidget *control)
{
    for (auto *widget = control; widget; widget = widget->parentWidget())
        if (auto *row = dynamic_cast<ControlRow *>(widget))
            return row;
    Q_ASSERT(false);
    return nullptr;
}
} // namespace kobalt::ui
