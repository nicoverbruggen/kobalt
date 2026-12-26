#include "ruled_lines_sheet.h"
#include "app/reader/settings/controls/shade_swatch.h"
#include "settings/typography.h"
#include "support/strings.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/dialogs/modal_content.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QGridLayout>
#include <QPainter>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;
using render::RuledLines;

namespace {
constexpr ui::Px rowGap{ 24 };
}

class RuledLinesSheet::Preview final : public QWidget
{
public:
    explicit Preview(QWidget *parent) : QWidget(parent)
    {
        setObjectName("settingsStylingPreview");
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    // The sample has a picture for each style, so choosing one needs no new sample.
    void setStyle(RuledLines::Style style)
    {
        choice = int(style);
        update();
    }

    void setSample(const StyleSample &next)
    {
        // Keep the last lines until the next sample is ready, so a choice
        // does not blank the preview first.
        if (next.valid())
            sample = next;
        setProperty("sample_ready", next.valid());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        auto lines = sample.crops.value(choice);
        painter.fillRect(rect(),
                         lines.isNull() ? palette().color(QPalette::Window)
                                        : QColor::fromRgb(lines.pixel(0, 0)));
        const int border = metrics::control::border, room = height() - 2 * border;
        if (lines.height() > room) {
            // The first option has no rules, so its rows show where a line ends.
            const auto plain = sample.crops.first();
            lines = lines.copy(0, 0, lines.width(),
                               wholeLineHeight(plain.copy(0, 0, plain.width(), room), true));
        }
        painter.drawImage((width() - lines.width()) / 2, border + (room - lines.height()) / 2,
                          lines);
        ui::paintEdges(painter, rect(), ui::Edges(Qt::TopEdge) | Qt::BottomEdge,
                       palette().color(QPalette::WindowText), border);
    }

private:
    StyleSample sample;
    int choice = 0;
};

int RuledLinesSheet::previewWidth(const QWidget *parent)
{
    return qMax(1, sheetWidth(parent) - 2 * int(metrics::control::border));
}

RuledLinesSheet::RuledLinesSheet(QWidget *parent, const Choice &choice,
                                 std::function<void(const Choice &)> chosen, bool showPreview)
    : StyleSampleSheet(parent), choice(choice), chosen(std::move(chosen))
{
    openCard("settingsRuledLines", strings::get("settings.ruled_lines"));
    auto *rows = card()->rows();
    preview = new Preview(card());
    rows->addWidget(preview);
    preview->setVisible(showPreview);
    auto *body = new QWidget(card());
    grid = new QGridLayout(body);
    grid->setContentsMargins(chrome::inset, ui::px(24), chrome::inset, ui::px(24));
    grid->setHorizontalSpacing(2 * chrome::inset);
    grid->setVerticalSpacing(rowGap);
    rows->addWidget(body);
    for (auto **half : { &lines, &position }) {
        *half = new QWidget(body);
        auto *halfRows = new QVBoxLayout(*half);
        halfRows->setContentsMargins(0, 0, 0, 0);
        halfRows->setSpacing(rowGap);
    }
    auto *first = static_cast<QVBoxLayout *>(lines->layout());
    auto *second = static_cast<QVBoxLayout *>(position->layout());
    addSegments(first, "settingsRuledLines", "settings.ruled_lines_style", "settings.ruled_lines",
                { "off", "solid", "dotted" }, int(choice.style),
                [](Choice &next, int index) { next.style = RuledLines::Style(index); });
    dependent.append(addSegments(
            first, "settingsRuledLinesWidth", "settings.ruled_lines_width",
            "settings.ruled_lines_width", { "text", "column", "page" }, int(choice.width),
            [](Choice &next, int index) { next.width = RuledLines::Width(index); }));
    addShade(second);
    addOffset(second);
    showChoice();
    fit();
}

QWidget *RuledLinesSheet::addSegments(QVBoxLayout *rows, const QString &name, const char *caption,
                                      const QString &key, const QStringList &values, int current,
                                      void (*choose)(Choice &, int))
{
    ui::SegmentedRow row(rows->parentWidget(), rows, (name + "Choices").toUtf8().constData(),
                         strings::get(caption));
    QWidget *added = nullptr;
    for (int index = 0; index < values.size(); ++index) {
        const QString label = key + '_' + values[index];
        auto *button =
                row.add(name + '_' + values[index], strings::get(label.toUtf8().constData()));
        button->setChecked(index == current);
        connect(button, &QPushButton::clicked, this, [this, choose, index] {
            auto next = choice;
            choose(next, index);
            this->choose(next);
        });
        added = ui::controlRowOf(button);
    }
    return added;
}

void RuledLinesSheet::addShade(QVBoxLayout *rows)
{
    auto *row = ui::labeledRow(rows->parentWidget(), rows,
                               strings::get("settings.ruled_lines_shade"), {}, {});
    auto *strip = new QWidget(rows->parentWidget());
    row->addWidget(strip, 1);
    auto *swatches = new QHBoxLayout(strip);
    swatches->setContentsMargins(0, 0, 0, 0);
    swatches->setSpacing(0);
    const auto values = appearance::ruledLinesShades();
    for (int index = 0; index < values.size(); ++index) {
        const QString key = "settings.ruled_lines_shade_" + values[index];
        auto *swatch = new ShadeSwatch(RuledLines::Shade(index),
                                       strings::get(key.toUtf8().constData()), strip);
        swatch->setObjectName("settingsRuledLinesShade_" + values[index]);
        swatch->setChecked(index == int(choice.shade));
        swatches->addWidget(swatch, 1);
        connect(swatch, &QAbstractButton::clicked, this, [this, index] {
            auto next = choice;
            next.shade = RuledLines::Shade(index);
            choose(next);
        });
    }
    dependent.append(ui::controlRowOf(strip));
}

void RuledLinesSheet::addOffset(QVBoxLayout *rows)
{
    auto *section = rows->parentWidget();
    QStringList labels;
    QVector<int> stops;
    for (int points = 0; points <= appearance::maximumRuledLinesOffset; ++points) {
        const QString key = "settings.ruled_lines_offset_" + QString::number(points);
        labels.append(strings::get(key.toUtf8().constData()));
        stops.append(points);
    }
    auto *slider = ui::sliderRow(
            section, rows, "settingsRuledLinesOffset", "settingsRuledLinesOffsetValue",
            strings::get("settings.ruled_lines_offset"), "settingsRuledLinesOffsetLess",
            "settingsRuledLinesOffsetMore", 0, appearance::maximumRuledLinesOffset, 1,
            [this](int points) {
                auto next = choice;
                next.offset = points;
                choose(next);
            },
            {}, {}, labels);
    slider->setMarkers(stops);
    slider->setValue(choice.offset);
    // The marks above the slider already name the value.
    section->findChild<QLabel *>("settingsRuledLinesOffsetCurrentPrefix")->hide();
    slider->valueLabel()->hide();
    // Center the name in the row instead of on the slider below the marks.
    ui::controlRowOf(slider)->setMarkerBand(0);
    dependent.append(ui::controlRowOf(slider));
}

void RuledLinesSheet::choose(const Choice &next)
{
    choice = next;
    showChoice();
    chosen(choice);
}

void RuledLinesSheet::showChoice()
{
    if (preview)
        preview->setStyle(choice.style);
    for (auto *row : dependent)
        row->setEnabled(choice.style != RuledLines::Style::Off);
}

void RuledLinesSheet::arrange(bool columns)
{
    grid->removeWidget(position);
    grid->removeWidget(lines);
    grid->addWidget(lines, 0, 0, Qt::AlignTop);
    grid->addWidget(position, columns ? 0 : 1, columns ? 1 : 0, Qt::AlignTop);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, columns ? 1 : 0);
}

void RuledLinesSheet::fit()
{
    auto *card = this->card();
    const int available = parentWidget()->height() - 2 * metrics::notice::sideClearance;
    int previewHeight = ui::px(248);
    const auto overflow = [&] {
        preview->setFixedHeight(previewHeight);
        card->fitToWidth(sheetWidth(parentWidget()));
        return card->height() - available;
    };
    arrange(false);
    int extra = overflow();
    if (extra > 0 && parentWidget()->width() > parentWidget()->height()) {
        arrange(true);
        extra = overflow();
    }
    // On a short screen, show fewer lines.
    if (extra > 0) {
        previewHeight = qMax(int(ui::px(96)), previewHeight - extra);
        overflow();
    }
    centerCard();
}

void RuledLinesSheet::setSample(const StyleSample &sample)
{
    if (preview)
        preview->setSample(sample);
}

void RuledLinesSheet::retire()
{
    if (preview)
        preview->setObjectName({});
    preview.clear();
    dismissed = {};
}
} // namespace kobalt::reader
