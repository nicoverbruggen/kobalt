#include "platform/api/keyboard_state.h"
#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "assets/assets.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QtMath>
#include "check.h"
#include "../../paint_observers.h"

void checkButton(QApplication &app, QWidget &panel, const QPalette &originalPalette)
{
    kobalt::ui::Button action(&panel);
    action.setGeometry(0, 0, 92, 68);
    kobalt::ui::iconAction(&action, kobalt::ui::ControlIcon::Layout, "Page layout");
    action.show();
    app.processEvents();
    const auto idle = action.grab().toImage();
    action.setDown(true);
    const auto pressed = action.grab().toImage();
    require(idle != pressed, "Icon action has no pressed feedback");
    require(qGray(pressed.pixel(8, 8)) < 128, "Pressed icon action does not fill its background");
    action.setDown(false);
    action.hide();
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (const int ppi : { 167, 212, 300 })
            for (const bool dark : { false, true }) {
                setDensity(ppi);
                QWidget host;
                host.resize(px(200), px(140));
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                auto colors = originalPalette;
                const QColor ink = dark ? Qt::white : Qt::black,
                             paper = dark ? Qt::black : Qt::white;
                colors.setColor(QPalette::Window, paper);
                colors.setColor(QPalette::WindowText, ink);
                colors.setColor(QPalette::Mid, QColor("#999999"));
                colors.setColor(QPalette::Midlight, dark ? QColor("#333333") : QColor("#dddddd"));
                host.setPalette(colors);
                styleRoot(&host);
                host.show();
                PaintCountingButton button(&host);
                button.setGeometry(px(10), px(10), px(132), px(80));
                button.setCheckable(true);
                button.setIconSize(QSize(metrics::control::iconSize, metrics::control::iconSize));
                button.setIconConfiguration({ ControlIcon::Close, IconRendition::Action });
                int clicks = 0, toggles = 0;
                QObject::connect(&button, &QPushButton::clicked, &host, [&] { ++clicks; });
                QObject::connect(&button, &QPushButton::toggled, &host, [&] { ++toggles; });
                button.show();
                app.processEvents();
                const auto iconKey = button.icon().cacheKey();
                const auto geometry = button.geometry();
                for (const auto mode :
                     { ButtonPaintMode::Native, ButtonPaintMode::OutlinedAction,
                       ButtonPaintMode::ToolbarSquare, ButtonPaintMode::ToolbarCell }) {
                    button.setPaintMode(mode);
                    app.processEvents();
                    require(button.paintMode() == mode && button.icon().cacheKey() == iconKey
                                    && button.geometry() == geometry,
                            "Button paint mode changes its icon asset or geometry");
                    const int paints = button.paints;
                    button.setPaintMode(mode);
                    button.setIconConfiguration({ ControlIcon::Close, IconRendition::Action });
                    refreshButtonIcon(&button);
                    app.processEvents();
                    require(button.paints == paints && button.icon().cacheKey() == iconKey,
                            "Unchanged button configuration regenerates or repaints its icon");
                    require(clicks == 0 && toggles == 0,
                            "Programmatic button configuration emits user intent");
                }
                for (const bool enabled : { true, false })
                    for (const bool checked : { false, true })
                        for (const bool down : { false, true }) {
                            button.setEnabled(enabled);
                            button.setChecked(checked);
                            button.setDown(down);
                            const bool active = enabled && (checked || down);
                            button.setPaintMode(ButtonPaintMode::ToolbarSquare);
                            const auto square = button.grab().toImage();
                            button.setPaintMode(ButtonPaintMode::ToolbarCell);
                            const auto cell = button.grab().toImage();
                            const QPoint outer(px(2), button.height() / 2);
                            require(QColor::fromRgba(square.pixel(outer)) == paper
                                            && QColor::fromRgba(cell.pixel(outer))
                                                    == (active ? ink : paper),
                                    "Toolbar square and full-cell feedback have incorrect bounds");
                            require(active ? square != cell : square == cell,
                                    "Toolbar placement changes idle or disabled pixels, or loses active full-cell feedback");
                            button.setPaintMode(ButtonPaintMode::OutlinedAction);
                            const auto outlined = button.grab().toImage();
                            const QPoint interior(px(8), px(8));
                            require(QColor::fromRgba(outlined.pixel(interior))
                                            == (active ? ink : paper),
                                    "Outlined action background does not follow enabled, checked and pressed state");
                        }
                button.setEnabled(true);
                button.setChecked(false);
                button.setDown(false);
                button.setPaintMode(ButtonPaintMode::ToolbarCell);
                buttonIcon(&button, ControlIcon::Close);
                require(button.paintMode() == ButtonPaintMode::ToolbarCell
                                && button.iconConfiguration()->rendition
                                        == IconRendition::OriginalAsset,
                        "Original icon configuration changes the button painter");
                const auto originalClose =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                button.setIconConfiguration({ ControlIcon::Close, IconRendition::Action });
                require(button.paintMode() == ButtonPaintMode::ToolbarCell
                                && button.icon().pixmap(metrics::control::iconCanvas,
                                                        metrics::control::iconCanvas)
                                                .toImage()
                                        != originalClose,
                        "Action rendition does not change the asset independently of the painter");
                button.setPaintMode(ButtonPaintMode::Native);
                button.setIconConfiguration(
                        { ControlIcon::Portrait, IconRendition::OriginalAsset, false });
                const auto plainRotation =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                button.setIconConfiguration(
                        { ControlIcon::Portrait, IconRendition::OriginalAsset, true });
                const auto sideRotation =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                require(plainRotation != sideRotation,
                        "Original orientation icon ignores physical side buttons");
                button.setIconConfiguration(
                        { ControlIcon::Portrait, IconRendition::Action, false });
                const auto actionRotation =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                button.setIconConfiguration({ ControlIcon::Portrait, IconRendition::Action, true });
                require(button.icon().pixmap(metrics::control::iconCanvas,
                                             metrics::control::iconCanvas)
                                        .toImage()
                                == actionRotation,
                        "Action cropping changes its accepted standard orientation artwork");
                button.setIconConfiguration({ ControlIcon::Close });
                const auto beforeReplay =
                        button.icon()
                                .pixmap(metrics::control::iconCanvas, metrics::control::iconCanvas)
                                .toImage();
                kobalt::ui::WidgetTheme::setDark(&host, !dark);
                refreshButtonIcon(&button);
                require(button.icon().pixmap(metrics::control::iconCanvas,
                                             metrics::control::iconCanvas)
                                        .toImage()
                                != beforeReplay,
                        "Theme replay retains the previous icon ink");
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                refreshButtonIcon(&button);
                require(button.icon().pixmap(metrics::control::iconCanvas,
                                             metrics::control::iconCanvas)
                                        .toImage()
                                == beforeReplay,
                        "Returning to a theme changes original icon geometry");
            }
        setDensity(savedDensity);
    }
    {
        using namespace kobalt::ui;
        QWidget host;
        WidgetTheme::setDark(&host, true);

        struct Frame : QWidget
        {
            using QWidget::QWidget;
            int changes = 0;

            bool event(QEvent *event) override
            {
                if (event->type() == QEvent::DynamicPropertyChange)
                    ++changes;
                return QWidget::event(event);
            }
        } frame(&host);

        QWidget child(&frame);
        require(!WidgetTheme::locallyDark(&frame) && themeColors(&child).paper == Qt::black,
                "A frame without a local theme did not inherit dark paper");
        const int before = frame.changes;
        WidgetTheme::setDark(&frame, false);
        WidgetTheme::setDark(&frame, false);
        require(frame.changes == before + 1 && themeColors(&child).paper == Qt::white,
                "An explicit light theme must override dark paper and notify once");
        WidgetTheme::set(&frame, WidgetTheme::Mode::Inherit);
        require(frame.changes == before + 2 && themeColors(&child).paper == Qt::black,
                "Clearing a local theme did not restore inherited dark paper");

        styleRoot(&host);
        QWidget sibling(&host);
        require(looked(&child), "Reader styling did not reach a nested control");
        WidgetTheme::useNativeColors(&frame);
        require(!looked(&frame) && !looked(&child) && looked(&sibling) && darkTheme(&child),
                "Native colors must exclude only the keyboard subtree from reader styling");
    }
    {
        using namespace kobalt::ui;
        QWidget host;
        ChildLooks outer;
        outer.labels.size(23).inked(Tone::Note).slanted();
        styleRoot(&host, outer);
        auto *parent = &host;
        for (int i = 0; i < 20; ++i)
            parent = new QWidget(parent);
        QLabel label(parent);
        const auto inherited = resolvedLook(&label);
        require(inherited.pixels == 23 && inherited.ink == Tone::Note && inherited.italic == 1,
                "A deeply nested label lost the root's child look");
        ChildLooks inner;
        inner.labels.size(19).inked(Tone::Ink);
        styleRoot(parent, inner);
        setLook(&label, Look().size(17));
        const auto nested = resolvedLook(&label);
        require(nested.pixels == 17 && nested.ink == Tone::Ink,
                "A nested root or local look lost precedence");
        require(nested.italic == -1, "The outer label style leaked past a nested root");

        for (bool dark : { false, true }) {
            WidgetTheme::setDark(&host, dark);
            QImage box(21, 21, QImage::Format_RGB32);
            QPainter painter(&box);
            SideTones sides;
            sides.right = Tone::Ink;
            paintBox(painter, &label, box.rect(), Tone::Paper, QMargins(3, 3, 3, 3), Tone::Divider,
                     0, false, sides);
            painter.end();
            require(box.pixelColor(1, 10) == dividerColor(&label)
                            && box.pixelColor(19, 10) == themeColors(&label).ink
                            && box.pixelColor(10, 10) == themeColors(&label).paper,
                    "A themed box lost its inherited or explicit side color");
        }
    }
    {
        QWidget host;
        host.setStyleSheet("*[reader_dark=true] QLabel { color: #234567; }");
        kobalt::ui::WidgetTheme::setDark(&host, true);
        QLabel label(&host);
        label.ensurePolished();
        require(label.palette().color(QPalette::WindowText) == QColor("#234567"),
                "The host style sheet no longer matches a dark reader");
    }
    kobalt::ui::WidgetTheme::setDark(&panel, true);
    {
        QWidget darkHost(&panel);
        kobalt::ui::styleRoot(&darkHost);
        kobalt::ui::Button darkAction(&darkHost);
        kobalt::ui::setLook(
                &darkAction,
                kobalt::ui::Look().inked(kobalt::ui::Tone::Ink).filled(kobalt::ui::Tone::Paper));
        kobalt::ui::restyle(&darkAction);
        // A button's fill is what its look paints, not a palette role.
        darkAction.resize(40, 40);
        const auto painted = darkAction.grab().toImage();
        require(darkAction.palette().color(QPalette::WindowText) == QColor(Qt::white)
                        && painted.pixelColor(painted.rect().center()) == QColor(Qt::black),
                "Dark component colors are wrong");
    }
    {
        QWidget nativeWindow;
        kobalt::ui::WidgetTheme::setDark(&nativeWindow, false);
        QWidget reader(&nativeWindow);
        kobalt::ui::WidgetTheme::setDark(&reader, true);
        kobalt::ui::Button nested("Read", &reader);
        nested.resize(180, 80);
        kobalt::ui::styleRoot(&reader);
        kobalt::ui::setLook(
                &nested,
                kobalt::ui::Look().inked(kobalt::ui::Tone::Ink).filled(kobalt::ui::Tone::Paper));
        kobalt::ui::restyle(&nested);
        require(nested.palette().color(QPalette::WindowText) == QColor(Qt::white),
                "Embedded reader uses the native window's light theme");
        require(kobalt::ui::noteColor(&nested) == kobalt::ui::themeColors(true).secondaryInk,
                "Embedded reader caption uses light-theme ink");
        const auto image = nested.grab().toImage();
        require(qGray(image.pixel(4, 4)) == 0,
                "Embedded reader button has white paper in dark mode");
        require(kobalt::ui::WidgetTheme::local(&nativeWindow)
                        == kobalt::ui::WidgetTheme::Mode::Light,
                "Reader changed its host window's theme");
    }
    require(app.palette() == originalPalette, "Component changed the native application's palette");
    PaintCountingButton button("Open panel", &panel);
    button.setGeometry(0, 0, 150, 60);
    button.show();
    app.processEvents();
    int paintsAtClick = -1;
    QObject::connect(&button, &QPushButton::clicked, &panel, [&] {
        paintsAtClick = button.paints;
        button.setText("Done");
    });
    auto sendMouse = [&](QEvent::Type type, QWidget *target) {
        const QPointF local(30, 30), global = target->mapToGlobal(local.toPoint());
        QMouseEvent event(type, local, global, Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    };
    sendMouse(QEvent::MouseButtonPress, &button);
    app.processEvents();
    button.paints = 0;
    sendMouse(QEvent::MouseButtonRelease, &button);
    require(paintsAtClick == 0, "Button repainted released state before its click handler");
    app.processEvents();
    require(button.paints > 0, "Button lost its final repaint");
    for (auto indicator : { kobalt::ui::DescribedOption::Indicator::Toggle,
                            kobalt::ui::DescribedOption::Indicator::Square,
                            kobalt::ui::DescribedOption::Indicator::Radio }) {
        PaintCountingOption option("Refresh", "", &panel);
        auto presentation = option.presentation();
        presentation.indicator = indicator;
        option.setPresentation(presentation);
        option.setGeometry(0, 0, 260, 120);
        option.show();
        app.processEvents();
        int clicks = 0, paintsAtOptionClick = -1;
        QObject::connect(&option, &QCheckBox::clicked, &panel, [&] {
            ++clicks;
            paintsAtOptionClick = option.paints;
        });
        sendMouse(QEvent::MouseButtonPress, &option);
        app.processEvents();
        option.paints = 0;
        sendMouse(QEvent::MouseButtonRelease, &option);
        require(clicks == 1 && option.isChecked() && paintsAtOptionClick == 0,
                "Option paints synchronously before its click handler");
        app.processEvents();
        require(option.paints > 0, "Option loses its selected-state repaint");
        option.hide();
        PaintCountingPanel optionHost;
        optionHost.resize(300, 150);
        optionHost.show();
        auto *closingOption = new PaintCountingOption("Refresh", "", &optionHost);
        closingOption->setGeometry(10, 10, 260, 120);
        closingOption->show();
        QPointer<PaintCountingOption> optionGuard(closingOption);
        QObject::connect(closingOption, &QCheckBox::clicked, &optionHost,
                         [closingOption] { delete closingOption; });
        app.processEvents();
        sendMouse(QEvent::MouseButtonPress, closingOption);
        app.processEvents();
        optionHost.painted = QRegion();
        sendMouse(QEvent::MouseButtonRelease, closingOption);
        app.processEvents();
        require(!optionGuard && optionHost.painted.contains(QRect(10, 10, 260, 120)),
                "Closing option leaves its pressed background behind");
    }
    PaintCountingPanel destination;
    destination.resize(300, 150);
    destination.show();
    kobalt::ui::Button row("Read license", &destination);
    row.setGeometry(10, 10, 260, 80);
    row.show();
    QObject::connect(&row, &QPushButton::clicked, &destination, [&] { row.hide(); });
    app.processEvents();
    sendMouse(QEvent::MouseButtonPress, &row);
    app.processEvents();
    destination.painted = QRegion();
    sendMouse(QEvent::MouseButtonRelease, &row);
    app.processEvents();
    require(destination.painted.contains(row.geometry()),
            "Hidden pressed row leaves its background behind");
    destination.hide();
    auto *closing = new PaintCountingButton("Close", &panel);
    closing->setGeometry(0, 0, 150, 60);
    closing->show();
    QPointer<PaintCountingButton> guard(closing);
    QObject::connect(closing, &QPushButton::clicked, &panel, [closing] { delete closing; });
    sendMouse(QEvent::MouseButtonPress, closing);
    sendMouse(QEvent::MouseButtonRelease, closing);
    require(!guard, "Button click did not delete its target");
    {
        // A row with a description and a typeface preview paints the
        // description beside the preview, so it measures that narrower width.
        using namespace kobalt::ui;
        const QString description =
                "Shown for the whole book. Change it here to use another typeface for body "
                "text, notes and captions, while headings keep the typeface the publisher chose.";
        const int width = 420;
        CaptionButton plain(CaptionButton::Presentation::ListAction, &panel);
        plain.setText("Typeface");
        plain.setDescription(description);
        CaptionButton previewed(CaptionButton::Presentation::ListAction, &panel);
        previewed.setText("Typeface");
        previewed.setDescription(description);
        previewed.setTypefacePreview("IBM Plex Sans");
        const int measured = previewed.heightForWidth(width);
        require(measured == plain.heightForWidth(width - px(88) - px(20)),
                qPrintable(QStringLiteral("A previewed row measured %1 px, but its narrower "
                                          "description needs %2 px")
                                   .arg(measured)
                                   .arg(plain.heightForWidth(width - px(88) - px(20)))));
    }
    for (auto presentation : { kobalt::ui::CaptionButton::Presentation::Caption,
                               kobalt::ui::CaptionButton::Presentation::ListAction }) {
        using namespace kobalt::ui;
        PaintCountingCaptionButton action(presentation, &panel);
        action.setText("Action");
        action.setGeometry(0, 0, 260, 120);
        action.show();
        app.processEvents();
        int clicks = 0, paintsAtAction = -1;
        QObject::connect(&action, &QPushButton::clicked, &panel, [&] {
            ++clicks;
            paintsAtAction = action.paints;
        });
        action.setCaption("Page 4");
        action.setRule(Qt::BottomEdge);
        action.setChevron(false);
        action.setIconVisible(false);
        app.processEvents();
        require(clicks == 0 && action.caption() == "Page 4"
                        && action.presentation() == presentation,
                "Action presentation setters emit user intent or lose their value");
        action.paints = 0;
        action.setCaption("Page 4");
        action.setRule(Qt::BottomEdge);
        action.setChevron(false);
        action.setIconVisible(false);
        app.processEvents();
        require(action.paints == 0, "Unchanged action presentation schedules another paint");
        sendMouse(QEvent::MouseButtonPress, &action);
        app.processEvents();
        action.paints = 0;
        sendMouse(QEvent::MouseButtonRelease, &action);
        require(clicks == 1 && paintsAtAction == 0, "Action bypasses release paint batching");
        app.processEvents();
        require(action.paints > 0, "Action loses its released repaint");
        sendMouse(QEvent::MouseButtonPress, &action);
        QMouseEvent move(QEvent::MouseMove, QPointF(-10, -10), action.mapToGlobal(QPoint(-10, -10)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&action, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(-10, -10),
                            action.mapToGlobal(QPoint(-10, -10)), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(&action, &release);
        require(clicks == 1 && !action.isDown(),
                "Dragging outside an action still clicks or stays pressed");
        sendMouse(QEvent::MouseButtonPress, &action);
        action.setEnabled(false);
        sendMouse(QEvent::MouseButtonRelease, &action);
        require(clicks == 1 && !action.isDown(), "Disabled action still clicks or stays pressed");
        action.hide();
        PaintCountingPanel actionHost;
        actionHost.resize(300, 150);
        actionHost.show();
        auto *hidden = new CaptionButton(presentation, &actionHost);
        hidden->setGeometry(10, 10, 260, 120);
        hidden->show();
        QObject::connect(hidden, &QPushButton::clicked, &actionHost, [hidden] { hidden->hide(); });
        app.processEvents();
        sendMouse(QEvent::MouseButtonPress, hidden);
        app.processEvents();
        actionHost.painted = QRegion();
        sendMouse(QEvent::MouseButtonRelease, hidden);
        app.processEvents();
        require(actionHost.painted.contains(hidden->geometry()),
                "Hidden action leaves its pressed background behind");
        auto *removed = new CaptionButton(presentation, &actionHost);
        removed->setGeometry(10, 10, 260, 120);
        removed->show();
        QPointer<CaptionButton> retained(removed);
        QObject::connect(removed, &QPushButton::clicked, &actionHost,
                         [removed] { delete removed; });
        sendMouse(QEvent::MouseButtonPress, removed);
        sendMouse(QEvent::MouseButtonRelease, removed);
        require(!retained, "Action cannot be deleted during its click callback");
    }
}
