#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/progress_bar.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "app/reader/panels/choice_screen.h"
#include <QApplication>
#include <QVariant>
#include <QMouseEvent>
#include <QtMath>
#include "check.h"
#include "../../paint_observers.h"

void checkDescribedOption(QApplication &app)
{
    QWidget optionsHost;
    kobalt::ui::styleRoot(&optionsHost);
    kobalt::ui::DescribedOption option(
            "Enable page animations",
            "Sweep between text pages. Images and colour keep their usual refresh.", &optionsHost);
    optionsHost.show();
    option.show();
    app.processEvents();
    {
        kobalt::ui::RadioList list(&optionsHost);
        list.resize(700, 300);
        list.showRows(0, 0);
        auto *row = list.add("pagedRadio", "A choice");
        list.show();

        struct FirstShow : QObject
        {
            QSize size;

            bool eventFilter(QObject *object, QEvent *event) override
            {
                if (event->type() == QEvent::Show)
                    size = static_cast<QWidget *>(object)->size();
                return false;
            }
        } firstShow;

        row->installEventFilter(&firstShow);
        list.showRows(0, 1);
        require(firstShow.size == row->size() && row->width() == list.width(),
                "A radio row must have its list geometry on first show");
        list.setTwoColumns(true);
        list.resize(701, 300);
        auto *right = list.add("rightRadio", "Second");
        auto *last = list.add("lastRadio", "Third");
        list.add("excludedRadio", "Fourth");
        list.setLeftOut(3, true);
        list.showRows(0, -1);
        require(row->width() == 350 && right->x() == 350 && right->width() == 351
                        && last->width() == 701 && last->y() == row->height()
                        && list.options().last()->isHidden(),
                "An unpaired radio row must span both columns when the last choice is excluded");
    }
    for (int width : { 240, 900, 1250 }) {
        option.resize(width, option.heightForWidth(width));
        const auto reference = option.grab().toImage();
        int firstInk = -1, lastInk = -1;
        for (int y = 0; y < reference.height(); ++y)
            for (int x = 60; x < reference.width(); ++x)
                if (qGray(reference.pixel(x, y)) < 128) {
                    if (firstInk < 0)
                        firstInk = y;
                    lastInk = y;
                }
        require(firstInk >= kobalt::ui::px(12) && lastInk >= 0
                        && lastInk < reference.height() - kobalt::ui::px(12),
                "Setting description is too close to a row edge");
    }
    {
        kobalt::ui::DescribedOption sample("Pages", "", &optionsHost);
        auto look = sample.presentation();
        look.valueBelowLabel = true;
        look.leadingIndicator = true;
        sample.setPresentation(look);
        sample.resize(720, sample.heightForWidth(720));
        sample.show();
        const auto firstValueInk = [&](bool halfSpaces) {
            kobalt::ui::DescribedOption::ValueStyle style;
            style.halfSpaces = halfSpaces;
            sample.setValue("123 456", style);
            sample.resize(720, sample.heightForWidth(720));
            app.processEvents();
            const auto image = sample.grab().toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = image.width() / 2; x < image.width() - 4; ++x)
                    if (qGray(image.pixel(x, y)) < 128)
                        return y;
            return -1;
        };
        const int normal = firstValueInk(false), spaced = firstValueInk(true);
        require(normal > 0 && qAbs(normal - spaced) <= 1,
                "Half-spaced page values must stay below their label");
    }
    {
        // Standard text keeps the description at its design offset below the
        // title; only large text makes the title line taller.
        namespace metrics = kobalt::ui::metrics;
        const auto look = option.presentation();
        QFont description = option.font();
        description.setPixelSize(look.descriptionPixels);
        description.setWeight(QFont::Normal);
        description.setItalic(false);
        const int width = 900,
                  textWidth = width - 2 * look.horizontalInset - metrics::settings::labelLeft
                - look.indicatorSize.width() - metrics::settings::toggleGap;
        require(option.heightForWidth(width)
                        == qMax(look.minimumRowHeight,
                                metrics::settings::descriptionTop
                                        + metrics::settings::descriptionBottom
                                        + 2 * metrics::settings::descriptionPadding
                                        + kobalt::ui::wrappedInterfaceTextHeight(
                                                option.accessibleDescription(), description,
                                                textWidth)),
                "Standard text moved the setting description");
    }
    {
        // A radio label's capitals center on its circle at every text size.
        // A word without descenders shows where the capitals sit.
        namespace metrics = kobalt::ui::metrics;
        const auto capitalsBelowCircle = [&optionsHost, &app](qreal scale) {
            kobalt::ui::setLargeText(scale);
            kobalt::ui::RadioList list(&optionsHost);
            list.add("radioCentering", "HIDE");
            list.resize(700, list.heightForWidth(700));
            list.show();
            app.processEvents();
            const auto image = list.grab().toImage();
            const auto inkRows = [&image](int left, int right) {
                int first = -1, last = -1;
                for (int y = 0; y < image.height() - 2; ++y)
                    for (int x = left; x < right; ++x)
                        if (qGray(image.pixel(x, y)) < 128) {
                            if (first < 0)
                                first = y;
                            last = y;
                            break;
                        }
                return (first + last) / 2.0;
            };
            const int circleRight = metrics::chrome::inset + metrics::chrome::checkSize;
            return inkRows(circleRight + metrics::settings::toggleGap, image.width())
                    - inkRows(metrics::chrome::inset, circleRight);
        };
        const qreal standard = capitalsBelowCircle(1), large = capitalsBelowCircle(1.5);
        kobalt::ui::setLargeText(1);
        require(qAbs(standard) <= 1, "A radio label is not centered on its circle");
        require(qAbs(large) <= 1, "Large text moved a radio label away from its circle");
        // A value on the label's line keeps its place while the label is
        // raised, so values line up whatever their labels' descenders.
        const auto valueBelowCircle = [&optionsHost, &app](const QString &label) {
            kobalt::ui::RadioList list(&optionsHost);
            list.add("radioValue", label)->setValue("VALUE", {});
            list.resize(700, list.heightForWidth(700));
            list.show();
            app.processEvents();
            const auto row = list.grab().toImage();
            const auto inkMiddle = [&row](int left, int right) {
                int first = -1, last = -1;
                for (int y = 0; y < row.height() - 2; ++y)
                    for (int x = left; x < right; ++x)
                        if (qGray(row.pixel(x, y)) < 128) {
                            if (first < 0)
                                first = y;
                            last = y;
                            break;
                        }
                return (first + last) / 2.0;
            };
            const int circleRight = metrics::chrome::inset + metrics::chrome::checkSize;
            return inkMiddle(row.width() / 2, row.width())
                    - inkMiddle(metrics::chrome::inset, circleRight);
        };
        require(qAbs(valueBelowCircle("Title") - valueBelowCircle("Jumpy")) < 1,
                "A radio row's value moved with its raised label");
    }
    kobalt::ui::DescribedOption compactOption("Automatic warmth", {}, &optionsHost);
    compactOption.resize(700, compactOption.heightForWidth(700));
    compactOption.show();
    app.processEvents();
    require(compactOption.heightForWidth(700) == kobalt::ui::metrics::control::stepSize,
            "Caption-only checkbox retained description spacing");
    const QPointF checkboxPoint(compactOption.width() - 8, compactOption.height() / 2);
    QMouseEvent checkboxDown(QEvent::MouseButtonPress, checkboxPoint, checkboxPoint, Qt::LeftButton,
                             Qt::LeftButton, Qt::NoModifier);
    QMouseEvent checkboxUp(QEvent::MouseButtonRelease, checkboxPoint, checkboxPoint, Qt::LeftButton,
                           Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&compactOption, &checkboxDown);
    QApplication::sendEvent(&compactOption, &checkboxUp);
    require(compactOption.isChecked(), "Checkbox rejected a tap in the empty part of its row");
    optionsHost.hide();
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            for (bool dark : { false, true }) {
                QWidget host;
                kobalt::ui::WidgetTheme::setDark(&host, dark);
                QPalette palette = host.palette();
                palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
                palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
                host.setPalette(palette);
                host.resize(px(900), px(700));
                host.show();
                PaintCountingOption option("A setting",
                                           "A description that wraps at narrow widths.", &host);
                int clicks = 0, toggles = 0;
                QObject::connect(&option, &QCheckBox::clicked, &host, [&] { ++clicks; });
                QObject::connect(&option, &QCheckBox::toggled, &host, [&] { ++toggles; });
                require(option.presentation().indicator == DescribedOption::Indicator::Toggle
                                && option.presentation().minimumRowHeight
                                        == int(metrics::settings::optionHeight)
                                && option.presentation().labelPixels == int(metrics::text::body)
                                && option.presentation().indicatorSize
                                        == QSize(metrics::settings::toggleWidth,
                                                 metrics::settings::toggleHeight),
                        "Option defaults changed with density");
                QImage previous;
                for (auto indicator :
                     { DescribedOption::Indicator::Toggle, DescribedOption::Indicator::Square,
                       DescribedOption::Indicator::Radio }) {
                    auto presentation = option.presentation();
                    presentation.indicator = indicator;
                    presentation.dividers = Edges(Qt::TopEdge) | Qt::BottomEdge;
                    presentation.horizontalInset = metrics::chrome::inset;
                    presentation.minimumRowHeight = metrics::chrome::optionHeight;
                    presentation.labelPixels = metrics::chrome::labelText;
                    presentation.descriptionPixels = metrics::chrome::descriptionText;
                    presentation.indicatorSize = indicator == DescribedOption::Indicator::Toggle
                            ? QSize(metrics::settings::toggleWidth, metrics::settings::toggleHeight)
                            : QSize(metrics::chrome::checkSize, metrics::chrome::checkSize);
                    const int beforeClicks = clicks, beforeToggles = toggles;
                    const bool beforeChecked = option.isChecked();
                    option.setPresentation(presentation);
                    require(clicks == beforeClicks && toggles == beforeToggles
                                    && option.isChecked() == beforeChecked,
                            "Option presentation emitted intent or changed selection");
                    option.resize(px(700), option.heightForWidth(px(700)));
                    option.show();
                    app.processEvents();
                    const auto unchecked = option.grab().toImage();
                    require(QColor::fromRgba(unchecked.pixel(0, 0)) == dividerColor(&option)
                                    && QColor::fromRgba(unchecked.pixel(0, unchecked.height() - 1))
                                            == dividerColor(&option),
                            "Option lost configured divider edges");
                    if (!previous.isNull())
                        require(previous != unchecked, "Option indicators paint the same shape");
                    previous = unchecked;
                    // Drain queued exposure paints before measuring setter work.
                    bool settled = false;
                    for (int attempt = 0; attempt < 8 && !settled; ++attempt) {
                        const int pendingPaints = option.paints;
                        app.processEvents();
                        settled = option.paints == pendingPaints;
                    }
                    require(settled, "Option exposure paints did not settle");
                    const int paints = option.paints;
                    option.setPresentation(presentation);
                    app.processEvents();
                    require(option.paints == paints, "Unchanged option presentation repainted");
                    const QPointF point(px(20), option.height() / 2);
                    QMouseEvent down(QEvent::MouseButtonPress, point, point, Qt::LeftButton,
                                     Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent up(QEvent::MouseButtonRelease, point, point, Qt::LeftButton,
                                   Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(&option, &down);
                    QApplication::sendEvent(&option, &up);
                    require(clicks == beforeClicks + 1 && toggles == beforeToggles + 1
                                    && option.isChecked(),
                            "Option indicator rejected row input or changed native signal timing");
                    require(option.grab().toImage() != unchecked,
                            "Checked option indicator did not change");
                    option.setEnabled(false);
                    QApplication::sendEvent(&option, &down);
                    QApplication::sendEvent(&option, &up);
                    require(clicks == beforeClicks + 1 && option.isChecked(),
                            "Disabled option accepted row input");
                    option.setEnabled(true);
                    option.setChecked(false);
                    app.processEvents();
                }
                DescribedOption compact("Compact", {}, &host);
                require(compact.heightForWidth(px(700)) == int(metrics::control::stepSize),
                        "Compact option default height changed");
                auto compactPresentation = compact.presentation();
                compactPresentation.indicator = DescribedOption::Indicator::Radio;
                compactPresentation.minimumRowHeight = px(150);
                compact.setPresentation(compactPresentation);
                require(compact.minimumHeight() == px(150),
                        "Option configuration lost caller minimum height");
                require(compact.heightForWidth(px(700))
                                == qMax(px(150), int(metrics::control::stepSize)),
                        "Compact option ignored the configured minimum height");
            }
        }
        setDensity(savedDensity);
    }
}
