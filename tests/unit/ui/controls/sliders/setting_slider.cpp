#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/progress_bar.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QtMath>
#include "check.h"

// A number that would stand close after Publisher is left out, so the two do not read as one label.
static void checkFirstMarkerLabel()
{
    using namespace kobalt::ui;
    const QString first = "Publisher", number = "0";
    const auto font = interfaceFont(metrics::control::captionValueText);
    const int firstWidth = interfaceTextWidth(first, font),
              numberWidth = interfaceTextWidth(number, font);
    const auto draw = [&](int gap, const QString &second) {
        SettingSlider slider(nullptr, 0, 5);
        slider.setMarkers({ 0, 1, 5 }, SettingSlider::MarkerMode::Stops);
        slider.setMarkerLabels({ first, second });
        // Places the second marker, halfway along the track, at this gap after the first label.
        const int middle = firstWidth + gap + numberWidth / 2;
        slider.resize(2 * middle, slider.sizeHint().height());
        QImage image(slider.size(), QImage::Format_RGB32);
        slider.render(&image);
        return image;
    };
    const int close = px(12), clear = px(24);
    require(draw(close, number) == draw(close, {}), "A slider number touches the word before it");
    require(draw(clear, number) != draw(clear, {}), "A slider left out a number with enough space");
}

void checkSettingSlider(QApplication &app, QWidget &panel, const QPalette &originalPalette)
{
    checkFirstMarkerLabel();
    kobalt::ui::SettingSlider slider(&panel, 0, 100);
    slider.resize(300, 72);
    slider.show();
    slider.setValue(20);
    slider.setMarkers({ -1, 0, 50, 50, 100, 101 });
    for (const bool dark : { false, true }) {
        QPalette sliderPalette = originalPalette;
        sliderPalette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        sliderPalette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        slider.setPalette(sliderPalette);
        app.processEvents();
        const auto sliderImage = slider.grab().toImage();
        for (const int x : { int(kobalt::ui::metrics::control::sliderInset), 150,
                             slider.width() - kobalt::ui::metrics::control::sliderInset })
            require(qGray(sliderImage.pixel(
                            x,
                            kobalt::ui::metrics::control::sliderMarkerTop
                                    + kobalt::ui::metrics::control::sliderMarkerHeight / 2))
                            == (dark ? 255 : 0),
                    "Slider did not draw a bounded marker above its track");
        require(qGray(sliderImage.pixel(100,
                                        kobalt::ui::metrics::control::sliderMarkerTop
                                                + kobalt::ui::metrics::control::sliderMarkerHeight
                                                        / 2))
                        == (dark ? 0 : 255),
                "Slider drew an out-of-range marker");
    }
    int commits = 0, lastValue = -1;
    slider.committed = [&](int value) {
        ++commits;
        lastValue = value;
    };
    const auto center = slider.rect().center();
    QWheelEvent wheel(center, slider.mapToGlobal(center), {}, { 0, 120 }, Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&slider, &wheel);
    require(slider.value() == 20 && commits == 0, "Scrolling changed a release-only slider");
    auto slide = [&](QEvent::Type type, int x) {
        const QPointF local(x, 36), global = slider.mapToGlobal(local.toPoint());
        QMouseEvent event(
                type, local, global, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&slider, &event);
    };
    slide(QEvent::MouseButtonPress, 25);
    slide(QEvent::MouseMove, 200);
    require(commits == 0 && slider.value() == 70, "Slider applied its draft before release");
    slide(QEvent::MouseButtonRelease, 275);
    require(commits == 1 && lastValue == 100, "Slider did not apply its released target once");
    slide(QEvent::MouseButtonPress, 25);
    slider.hide();
    slider.show();
    slide(QEvent::MouseButtonRelease, 25);
    require(commits == 1 && slider.value() == 100, "Hidden slider applied an abandoned gesture");
    slide(QEvent::MouseButtonPress, 25);
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(&slider, &cancel);
    slide(QEvent::MouseButtonRelease, 25);
    require(commits == 1 && slider.value() == 100, "Cancelled slider applied an abandoned gesture");
    slider.setRange(0, 0);
    slide(QEvent::MouseButtonPress, 25);
    slide(QEvent::MouseButtonRelease, 275);
    require(commits == 1 && slider.value() == 0, "Single-page slider emitted a jump");
    slider.setRange(23, 48);
    slider.setMarkers({ 23, 24, 26, 28, 48 }, kobalt::ui::SettingSlider::MarkerMode::Checkpoints);
    slider.resize(450, 72);
    for (const auto point : { QPoint(25, 23), QPoint(125, 24), QPoint(225, 26), QPoint(325, 28),
                              QPoint(375, 38), QPoint(425, 48) }) {
        slide(QEvent::MouseButtonPress, point.x());
        slide(QEvent::MouseButtonRelease, point.x());
        require(slider.value() == point.y(),
                "Checkpoint drag did not interpolate sizes beyond Large");
    }
    slider.nudge(-1);
    require(slider.value() == 47, "Checkpoint minus skipped a fine size");
    slider.setValue(24);
    slider.nudge(-1);
    require(slider.value() == 23, "Minus from Small did not reach Off");
    slider.nudge(1);
    require(slider.value() == 24, "Plus from Off did not enable Small");
    const QVector<int> spacingStops{ 100, 110, 120, 130, 140, 150, 175, 200, 250, 300 };
    const int inset = kobalt::ui::metrics::control::sliderInset;
    // The last margin interval can be shorter than a full drag step.
    slider.setRange(0, 267);
    slider.setSingleStep(3);
    slider.setDragStep(12);
    slider.setMarkers({ 0, 24, 48, 72, 96, 120, 144, 168, 192, 216, 240, 267 });
    slider.resize(267 + 2 * inset, 72);
    for (const auto point : { QPoint(0, 0), QPoint(38, 36), QPoint(251, 252), QPoint(265, 264),
                              QPoint(266, 267), QPoint(267, 267) }) {
        slide(QEvent::MouseButtonPress, inset + point.x());
        slide(QEvent::MouseButtonRelease, inset + point.x());
        require(slider.value() == point.y(), "Linear slider skipped a drag stop or endpoint");
    }
    slider.nudge(-1);
    require(slider.value() == 264, "The button step must be independent of drag stops");
    slider.setDragStep(0);
    slider.setRange(100, 300);
    slider.setSingleStep(1);
    // Repeated stops must not take up extra space on the track.
    auto stops = spacingStops;
    stops.prepend(spacingStops.last());
    stops.append(spacingStops.first());
    slider.setMarkers(stops, kobalt::ui::SettingSlider::MarkerMode::Stops);
    slider.resize(360 + 2 * inset, 72);
    for (int index = 0; index < spacingStops.size(); ++index) {
        const int x = inset + 40 * index;
        slide(QEvent::MouseButtonPress, x + (index == spacingStops.size() - 1 ? -12 : 12));
        require(slider.value() == spacingStops[index],
                "Pointer did not snap to equally spaced line-height stops");
        slide(QEvent::MouseButtonRelease, x);
        slider.nudge(1);
        require(slider.value() == qMin(300, spacingStops[index] + 1),
                "Plus skipped a granular line-height value");
        slider.nudge(-1);
        require(slider.value() == (index == spacingStops.size() - 1 ? 299 : spacingStops[index]),
                "Minus snapped instead of changing line height by one percent");
    }
    slider.setRange(14, 96);
    slider.setSingleStep(2);
    const QVector<int> sizeStops{ 14, 16, 18, 20, 22, 24, 28, 32, 36, 40, 48, 56, 64, 80, 96 };
    slider.setMarkers(sizeStops, kobalt::ui::SettingSlider::MarkerMode::Stops);
    slider.resize(560 + 2 * inset, 72);
    for (int index = 0; index < sizeStops.size(); ++index) {
        const int x = inset + 40 * index;
        slide(QEvent::MouseButtonPress, x);
        slide(QEvent::MouseButtonRelease, x);
        require(slider.value() == sizeStops[index], "Font size did not snap to its nonlinear stop");
    }
    slider.nudge(-1);
    require(slider.value() == 94, "Minus did not change 48 pt to 47 pt");
    slider.nudge(-1);
    require(slider.value() == 92, "Minus snapped instead of changing to 46 pt");
    slider.setRange(100, 300);
    slider.setSingleStep(1);
    slider.setMarkers(spacingStops, kobalt::ui::SettingSlider::MarkerMode::Stops);
    slider.resize(360 + 2 * inset, 72);
    for (const bool dark : { false, true }) {
        QPalette colors = originalPalette;
        colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        slider.setPalette(colors);
        slider.setValue(151);
        const auto image = slider.grab().toImage();
        const int markerY = kobalt::ui::metrics::control::sliderMarkerTop
                + kobalt::ui::metrics::control::sliderMarkerHeight / 2;
        for (int index = 0; index < spacingStops.size(); ++index) {
            require(qGray(image.pixel(inset + 40 * index, markerY)) == (dark ? 255 : 0),
                    "Nonlinear slider marks were not equally spaced");
        }
        require(qGray(image.pixel(inset + 20, markerY)) == (dark ? 0 : 255),
                "Nonlinear slider drew a marker between its stops");
    }
    // A slider can choose its own steps. The range still limits them.
    slider.setValue(151);
    slider.stepped = [](int value, int direction) { return value + 100 * direction; };
    slider.nudge(1);
    require(slider.value() == 251, "A press ignored the slider's own step");
    slider.nudge(1);
    require(slider.value() == 300, "A custom step left the slider's range");
    slider.stepped = {};
    slider.setValue(151);
    const int beforeSnap = commits;
    slide(QEvent::MouseButtonPress, inset + 240);
    QApplication::sendEvent(&slider, &cancel);
    slide(QEvent::MouseButtonRelease, inset + 240);
    require(slider.value() == 151 && commits == beforeSnap,
            "Cancelling a snapped gesture lost the granular value");
}
