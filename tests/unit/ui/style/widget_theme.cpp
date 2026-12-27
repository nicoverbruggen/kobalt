#include "support/reading_density.h"
#include "ui/controls/buttons/dropdown_button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "storage/reader_storage.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QPointer>
#include <QtMath>
#include "check.h"
#include "../paint_observers.h"

static void checkReaderThemePass(QApplication &app)
{
    using namespace kobalt::ui;
    const auto savedSheet = app.styleSheet();
    app.setStyleSheet("QLabel { color: #aa0000; }");
    QWidget root;
    styleRoot(&root);
    QWidget native(&root), nested(&root);
    WidgetTheme::useNativeColors(&native);
    styleRoot(&nested);
    QLabel child(&root), nativeLabel(&native), nestedLabel(&nested);
    for (auto *label : { &child, &nativeLabel, &nestedLabel }) {
        setLook(label, Look().minimumHeight(31).inked(Tone::Ink));
        label->ensurePolished();
    }
    for (bool dark : { true, false }) {
        // A look restores the minimum height. Disturb it to see which labels
        // take their looks during the reset and which wait for their palettes.
        for (auto *label : { &child, &nativeLabel, &nestedLabel })
            label->setMinimumHeight(0);
        WidgetTheme::setDark(&root, dark);
        const auto colors = readerPalette(root.palette(), dark);
        applyReaderRootPalette(&root, colors);
        require(child.minimumHeight() == 0, "Reader child took its look twice");
        require(nativeLabel.minimumHeight() == 31 && nestedLabel.minimumHeight() == 31,
                "Reader reset skipped a native or independently styled subtree");
        applyReaderPalette(&child, colors);
        require(child.minimumHeight() == 31
                        && child.palette().color(QPalette::WindowText) == themeColors(dark).ink,
                "Reader child lost its look after the theme change");
        child.setMinimumHeight(0);
        QEvent change(QEvent::StyleChange);
        QApplication::sendEvent(&child, &change);
        require(child.minimumHeight() == 31, "Reader ignored a later style change");
    }
    app.setStyleSheet(savedSheet);
}

void checkWidgetTheme(QApplication &app)
{
    checkReaderThemePass(app);
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 212, 300 })
            for (bool dark : { false, true }) {
                setDensity(ppi);
                QWidget first, second;
                styleRoot(&first);
                styleRoot(&second);
                const auto setTheme = [](QWidget &host, bool dark) {
                    kobalt::ui::WidgetTheme::setDark(&host, dark);
                    auto colors = host.palette();
                    colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
                    colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
                    host.setPalette(colors);
                };
                setTheme(first, dark);
                setTheme(second, !dark);
                {
                    QWidget controls;
                    setTheme(controls, dark);
                    applyReaderPalette(&controls, readerPalette(controls.palette(), dark));
                    controls.resize(px(700), px(180));
                    controls.show();
                    {
                        DropdownButton profile(&controls);
                        profile.resize(px(600), px(90));
                        profile.setText("Kobalt");
                        profile.setForward(true);
                        setTreeLook(&profile, looks::font(metrics::text::secondary));
                        applyReaderPalette(&profile, controls.palette());
                        profile.show();
                        app.processEvents();
                        const auto image = profile.grab().toImage();
                        const auto area = image.rect().adjusted(px(8), px(8), -px(100), -px(8));
                        QRect ink;
                        for (int y = area.top(); y <= area.bottom(); ++y)
                            for (int x = area.left(); x <= area.right(); ++x)
                                if (dark ? qGray(image.pixel(x, y)) > 192
                                         : qGray(image.pixel(x, y)) < 64)
                                    ink |= QRect(x, y, 1, 1);
                        require(!ink.isEmpty()
                                        && qAbs(ink.left() - int(metrics::choices::fontButtonLeft))
                                                <= px(4),
                                "Forward profile label is not left-aligned");
                        require(qAbs(ink.center().y() - image.rect().center().y()) <= 1,
                                "Forward profile label is not vertically centered");
                    }
                    QVBoxLayout rows(&controls);
                    SegmentedRow segments(&controls, &rows, "contrastSegments", "Header");
                    auto *small = segments.add("contrastSmall", "Small");
                    auto *large = segments.add("contrastLarge", "Large");
                    app.processEvents();
                    for (const bool enabled : { true, false })
                        for (const bool checked : { false, true })
                            for (const bool pressed : { false, true }) {
                                small->setEnabled(enabled);
                                (checked ? small : large)->setChecked(true);
                                small->setDown(pressed);
                                applyReaderPalette(small, readerPalette(controls.palette(), dark));
                                const auto image = small->grab().toImage();
                                const auto color = !enabled
                                        ? themeColors(dark).disabledLabel
                                        : controls.palette().color(checked || pressed
                                                                           ? QPalette::Window
                                                                           : QPalette::WindowText);
                                const auto area =
                                        image.rect().adjusted(px(8), px(8), -px(8), -px(8));
                                int pixels = 0;
                                for (int y = area.top(); y <= area.bottom(); ++y)
                                    for (int x = area.left(); x <= area.right(); ++x)
                                        pixels += image.pixelColor(x, y) == color;
                                require(pixels > 10,
                                        "Segment label disappeared after palette propagation");
                            }
                }
                PaintCountingListRow row(&first);
                row.setCheckable(true);
                row.resize(px(480), metrics::list::twoLines);
                row.setTitle("A long title with words to elide across the row");
                row.setDetail("A detail");
                row.setAccessory(ListRow::Caption{ "123456789", px(60) });
                first.resize(row.size());
                first.show();
                row.show();
                app.processEvents();
                row.clearFocus();
                row.setAttribute(Qt::WA_UnderMouse, false);
                const auto normalRow = row.grab().toImage();
                row.setAttribute(Qt::WA_UnderMouse, true);
                require(row.grab().toImage() == normalRow, "List rows change appearance on hover");
                row.setDown(true);
                require(row.grab().toImage() != normalRow, "List rows lack press feedback");
                row.setDown(false);
                require(row.grab().toImage() == normalRow,
                        "List rows stay highlighted after release");
                int clicks = 0;
                QObject::connect(&row, &QPushButton::clicked, &first, [&] { ++clicks; });
                StyleCountingObserver observer;
                for (auto *label : { row.titleLabel(), row.detailLabel(), row.captionLabel(),
                                     row.leadingLabel(), row.trailingLabel() })
                    label->installEventFilter(&observer);
                const auto labelInk = [&](QLabel *label, QColor color) {
                    require(label->palette().color(QPalette::WindowText) == color,
                            "List label styles lag behind presentation state");
                };
                labelInk(row.titleLabel(), first.palette().color(QPalette::WindowText));
                row.blockSignals(true);
                row.setChecked(true);
                labelInk(row.titleLabel(), first.palette().color(QPalette::Window));
                row.setChecked(false);
                row.blockSignals(false);
                labelInk(row.titleLabel(), first.palette().color(QPalette::WindowText));
                row.blockSignals(true);
                const QPoint point = row.rect().center();
                QMouseEvent press(QEvent::MouseButtonPress, QPointF(point), row.mapToGlobal(point),
                                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, QPointF(point),
                                    row.mapToGlobal(point), Qt::LeftButton, Qt::NoButton,
                                    Qt::NoModifier);
                QApplication::sendEvent(&row, &press);
                QApplication::sendEvent(&row, &release);
                require(row.isChecked(), "Signal-blocked row input lost its native checked state");
                labelInk(row.titleLabel(), first.palette().color(QPalette::Window));
                row.setChecked(false);
                row.blockSignals(false);
                row.setChecked(true);
                labelInk(row.titleLabel(), first.palette().color(QPalette::Window));
                // Applying the window theme to existing children must keep
                // the selected row's contrasting text, including in Qt5.
                for (auto *label : { row.titleLabel(), row.detailLabel(), row.captionLabel(),
                                     row.leadingLabel(), row.trailingLabel() })
                    applyReaderPalette(label, first.palette());
                require(row.titleLabel()->palette().color(QPalette::WindowText)
                                == first.palette().color(QPalette::Window),
                        "Applying the theme erased the selected row label color");
                row.setEnabled(false);
                labelInk(row.titleLabel(), themeColors(&row).disabledLabel);
                row.setEnabled(true);
                row.setChecked(false);
                labelInk(row.detailLabel(), noteColor(&row));
                row.setTitlePixels(px(34));
                require(row.titleLabel()->font().pixelSize() == px(34),
                        "Owned title pixels do not reach the row label");
                app.processEvents();
                observer.changes = 0;
                row.paints = 0;
                const auto geometry = row.titleLabel()->geometry();
                row.setAccessory(ListRow::Caption{ "123456789", px(60) });
                row.setTitlePixels(px(34));
                row.setTitle(row.text());
                row.setDetail("A detail");
                row.setCaption("");
                row.setLeading("");
                app.processEvents();
                require(row.paints == 0 && observer.changes == 0
                                && row.titleLabel()->geometry() == geometry,
                        "Unchanged row accessory or title pixels repeats presentation work");
                const int previousWidth = row.titleLabel()->width();
                auto trailingFont = row.trailingLabel()->font();
                trailingFont.setLetterSpacing(QFont::AbsoluteSpacing, px(10));
                row.trailingLabel()->setFont(trailingFont);
                require(row.titleLabel()->width() < previousWidth,
                        "Child font change leaves stale trailing reservation");
                row.setAccessory(ListRow::Chevron{});
                require(row.accessoryValue().kind() == ListRow::Accessory::Kind::Chevron
                                && !row.accessoryValue().caption()
                                && row.trailingLabel()->isHidden()
                                && row.trailingLabel()->text().isEmpty(),
                        "Chevron retains a stale trailing caption");
                row.setAccessory(ListRow::Caption{ "", -1 });
                require(row.accessoryValue().caption()->reservedWidth == 0,
                        "Caption reservation does not clamp negative widths");
                row.setAccessory(ListRow::None{});
                require(row.accessoryValue().kind() == ListRow::Accessory::Kind::None
                                && !row.accessoryValue().caption()
                                && row.titleLabel()->width() > previousWidth,
                        "Empty accessory keeps trailing space reserved");
                // Rows draw with their parent's colors, even if their own palette is explicit.
                row.setPalette(first.palette());
                auto changed = first.palette();
                changed.setColor(QPalette::WindowText, QColor("#123456"));
                first.setPalette(changed);
                labelInk(row.titleLabel(), QColor("#123456"));
                row.setParent(&second);
                labelInk(row.titleLabel(), second.palette().color(QPalette::WindowText));
                labelInk(row.detailLabel(), noteColor(&row));
                changed.setColor(QPalette::WindowText, QColor("#654321"));
                first.setPalette(changed);
                labelInk(row.titleLabel(), second.palette().color(QPalette::WindowText));
                second.resize(row.size());
                second.show();
                row.show();
                app.processEvents();
                observer.changes = 0;
                const auto look = ownLook(row.titleLabel());
                row.grab();
                row.grab();
                require(observer.changes == 0 && ownLook(row.titleLabel()) == look,
                        "List painting mutates label styles");
                require(clicks == 0, "Row presentation updates emit user intent");
                auto *removed = new ListRow(&first);
                removed->setCheckable(true);
                removed->resize(px(240), px(100));
                removed->show();
                QPointer<ListRow> alive(removed);
                QObject::connect(removed, &QPushButton::clicked, &first,
                                 [removed] { delete removed; });
                const QPoint target = removed->rect().center();
                QMouseEvent down(QEvent::MouseButtonPress, QPointF(target),
                                 removed->mapToGlobal(target), Qt::LeftButton, Qt::LeftButton,
                                 Qt::NoModifier);
                QMouseEvent up(QEvent::MouseButtonRelease, QPointF(target),
                               removed->mapToGlobal(target), Qt::LeftButton, Qt::NoButton,
                               Qt::NoModifier);
                QApplication::sendEvent(removed, &down);
                QApplication::sendEvent(removed, &up);
                require(!alive, "List row cannot be deleted during its click callback");
            }
        setDensity(savedDensity);
    }
}
