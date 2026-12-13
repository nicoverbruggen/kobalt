#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "assets/font_catalog.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "app/reader/navigation/chapter_contents.h"
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QtMath>
#include "check.h"

void checkStepButton(QApplication &app)
{
    // Exercise the final styled layout, not only the constructor's size hints.
    {
        using namespace kobalt::ui;
        const auto originalStyle = app.styleSheet();
        const int originalDensity = density();
        app.setStyleSheet("QSlider { min-height: 80px; max-height: 80px; }");
        for (const int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            QWidget host;
            // Wide enough for a side caption at every density; narrower rows
            // stack their caption above the controls and grow taller.
            host.resize(900, metrics::control::stepSize);
            auto *rows = new QVBoxLayout(&host);
            rows->setContentsMargins(0, 0, 0, 0);
            auto *slider = sliderRow(&host, rows, "density-slider", "density-value", "Size", "less",
                                     "more", 0, 100, 1, {});
            host.show();
            app.processEvents();
            require(slider->height() == int(metrics::control::sliderHeight),
                    "Setting slider inherits Nickel's unscaled height");
            require(slider->parentWidget()->rect().contains(slider->geometry()),
                    "Setting slider leaves its row");
            require(slider->visibleRegion() == QRegion(slider->rect()),
                    "Setting slider handle is clipped by its row");
            host.hide();
        }
        app.setStyleSheet(originalStyle);
        setDensity(originalDensity);
    }
    // A stylesheet repolish previously flattened label-only stepper buttons.
    for (const bool dark : { false, true })
        for (const auto size : { QSize(1072, 1448), QSize(1448, 1072) }) {
            using namespace kobalt::ui;
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            host.resize(size);
            styleRoot(&host);
            auto *rows = new QVBoxLayout(&host);
            rows->setContentsMargins(metrics::panel::contentMargins);
            rows->setSpacing(metrics::control::rowGap);
            auto *level = sliderRow(&host, rows, "level", "value", "Brightness", "less", "more", 0,
                                    100, 1, {});
            auto *actions = horizontalRow();
            rows->addLayout(actions);
            auto *keep = new Button("Keep settings", &host);
            auto *restore = new Button("Restore defaults", &host);
            setLook(keep, looks::outlined());
            setLook(restore, looks::primary());
            actions->addWidget(keep);
            actions->addWidget(restore);
            rows->addStretch(1);
            host.show();
            app.processEvents();
            for (int pass = 0; pass < 2; ++pass) {
                styleRoot(&host);
                restyleTree(&host);
                level->hide();
                app.processEvents();
                level->show();
                app.processEvents();
                for (auto *button :
                     { static_cast<StepButton *>(host.findChild<QPushButton *>("less")),
                       static_cast<StepButton *>(host.findChild<QPushButton *>("more")) }) {
                    require(button->size() == QSize(72, 72), "Styled step button is not square");
                    int clicks = 0;
                    const auto connection =
                            QObject::connect(button, &QPushButton::clicked, [&] { ++clicks; });
                    for (const auto point :
                         { QPoint(2, 2), QPoint(69, 2), QPoint(2, 69), QPoint(69, 69) }) {
                        QMouseEvent press(QEvent::MouseButtonPress, point,
                                          button->mapToGlobal(point), Qt::LeftButton,
                                          Qt::LeftButton, Qt::NoModifier);
                        QMouseEvent release(QEvent::MouseButtonRelease, point,
                                            button->mapToGlobal(point), Qt::LeftButton,
                                            Qt::NoButton, Qt::NoModifier);
                        QApplication::sendEvent(button, &press);
                        QApplication::sendEvent(button, &release);
                    }
                    QObject::disconnect(connection);
                    require(clicks == 4, "Stepper corners do not accept taps");
                    require(host.rect().contains(
                                    QRect(button->mapTo(&host, QPoint()), button->size())),
                            "Step button leaves its panel");
                }
                require(keep->height() == restore->height() && keep->y() == restore->y(),
                        "Paired actions have different heights or alignment");
            }
            host.hide();
        }
    // "Currently:" and its value stay whole, apart and on one line when the
    // text is too wide for the caption column, as "11.5 pt" is at 150% text.
    for (const qreal scale : { 1.0, 1.5 }) {
        using namespace kobalt::ui;
        const qreal originalScale = textScale();
        setLargeText(scale);
        QWidget host;
        host.resize(1072, 1448);
        styleRoot(&host);
        auto *rows = new QVBoxLayout(&host);
        rows->setContentsMargins(metrics::panel::contentMargins);
        sliderRow(&host, rows, "size", "size-value", "Text size", "less", "more", 12, 96, 1, {});
        rows->addStretch(1);
        auto *prefix = host.findChild<QLabel *>("sizeCurrentPrefix");
        auto *value = host.findChild<QLabel *>("size-value");
        require(prefix && value, "The slider row has no Currently line");
        value->setText("11.5 pt");
        host.show();
        app.processEvents();
        require(!host.findChild<QWidget *>("size")
                         ->parentWidget()
                         ->property("caption_stacked")
                         .toBool(),
                "The slider row stacked its caption on a six-inch screen");
        require(prefix->width() >= prefix->sizeHint().width(),
                "The Currently prefix is narrower than its text, which clips the colon");
        require(value->width() >= value->sizeHint().width(),
                "The current value is narrower than its text");
        require(value->x() >= prefix->geometry().right() + 1 + px(6),
                "The current value has no gap after the Currently prefix");
        require(prefix->y() == value->y(), "Currently and its value are not on one line");
        require(prefix->parentWidget()->rect().contains(value->geometry()),
                "The current value leaves the caption");
        host.hide();
        setLargeText(originalScale);
    }
    {
        using namespace kobalt::ui;
        QWidget backHost;
        styleRoot(&backHost);
        BackButton back("Back", &backHost);
        back.setFont(kobalt::ui::interfaceFont());
        back.resize(192, 68);
        // Native styles may supply ButtonText independently of reader text.
        // The custom arrow and caption must both use the reader's ink role.
        QPalette colors = back.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        colors.setColor(QPalette::ButtonText, Qt::white);
        back.setPalette(colors);
        setLook(&back, Look().filled(Tone::Paper).unedged().padded(0));
        back.show();
        app.processEvents();
        const auto image = back.grab().toImage();
        int captionInk = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = metrics::navigation::labelLeft; x < image.width(); ++x)
                captionInk += qGray(image.pixel(x, y)) < 128;
        require(captionInk > 50,
                "Back caption follows the native button palette instead of reader ink");
    }
    {
        using namespace kobalt::ui;
        const auto font = interfaceFont(metrics::chrome::descriptionText);
        const QString text = "Decide what this hardware button should do when you're reading.";
        const int width = interfaceTextWidth(text, font) * 3 / 4;
        const auto balanced = balancedInterfaceText(text, font, width);
        const auto lines = balanced.split('\n');
        require(lines.size() == 2, "Balancing added unnecessary lines");
        require(balanced.simplified() == text.simplified(), "Balancing changed the words");
        require(qAbs(interfaceTextWidth(lines[0], font) - interfaceTextWidth(lines[1], font))
                        < width / 3,
                "Balanced instructions leave a short orphan line");
        for (const auto &line : lines)
            require(interfaceTextWidth(line, font) <= width,
                    "Balanced text exceeds its available width");
        require(balancedInterfaceText(text, font, interfaceTextWidth(text, font)) == text,
                "A single-line heading was changed");
        require(balancedInterfaceText("First paragraph.\n\nSecond paragraph.", font, width)
                        == "First paragraph.\n\nSecond paragraph.",
                "Balancing removed an explicit paragraph break");
        const QString japanese =
                QString::fromUtf8("読書中にこのボタンで何をするか選んでください。");
        auto wrapped = balancedInterfaceText(japanese, font, width / 2);
        require(wrapped.remove('\n') == japanese, "Balancing changed text without word spaces");
    }
}
