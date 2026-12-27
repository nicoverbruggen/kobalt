#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/back_button.h"
#include "ui/controls/buttons/check_cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/word_icons.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/metrics.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QtMath>
#include "check.h"

void checkIcons()
{
    {
        using namespace kobalt::ui;
        QVector<int> icons;
        for (int id = int(ControlIcon::Search); id <= int(ControlIcon::More); ++id)
            icons.append(id);
        for (const auto icon :
             { ControlIcon::SearchChapter, ControlIcon::SearchBefore, ControlIcon::SearchAfter,
               ControlIcon::SearchOptions, ControlIcon::DeviceRotate, ControlIcon::Battery,
               wordIcons::MyWords, ControlIcon::WordsAdd, ControlIcon::WordsSaved })
            icons.append(int(icon));
        for (const int id : icons) {
            const auto black = controlIcon(ControlIcon(id))
                                       .pixmap(64, 64)
                                       .toImage()
                                       .convertToFormat(QImage::Format_ARGB32);
            const auto white = controlIcon(ControlIcon(id), Qt::white)
                                       .pixmap(64, 64)
                                       .toImage()
                                       .convertToFormat(QImage::Format_ARGB32);
            require(!black.isNull() && black.size() == white.size(),
                    "Bundled icon resource is missing");
            int ink = 0;
            for (int y = 0; y < black.height(); ++y)
                for (int x = 0; x < black.width(); ++x) {
                    const auto b = QColor::fromRgba(black.pixel(x, y)),
                               w = QColor::fromRgba(white.pixel(x, y));
                    require(b.alpha() == w.alpha(), "Icon tint changed its shape");
                    if (b.alpha() > 128) {
                        ++ink;
                        require(b.lightness() == 0 && w.lightness() == 255,
                                "Icon tint lost theme contrast");
                    }
                }
            require(ink > 20, "Bundled icon is empty");
        }
        const auto words = controlIcon(wordIcons::MyWords).pixmap(48, 48).toImage();
        require(words.pixelColor(18, 9).alpha() == 0 && words.pixelColor(32, 38).alpha() == 0,
                "The My Words menu icon leaves the cover and page edges unfilled");
        const auto saved = controlIcon(ControlIcon::WordsSaved).pixmap(48, 48).toImage();
        require(saved.pixelColor(36, 30).alpha() > 200 && saved.pixelColor(34, 39).alpha() < 50,
                "The saved word badge needs a solid circle with a clear checkmark");
    }
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            CheckCellButton button(ControlIcon::DeviceRotate, nullptr);
            button.resize(button.sizeHint());
            button.show();
            QApplication::processEvents();
            const auto unchecked = button.grab().toImage();
            int toggles = 0;
            QObject::connect(&button, &QPushButton::toggled, &button, [&] { ++toggles; });
            button.click();
            require(button.isCheckable() && button.isChecked() && toggles == 1,
                    "Checkbox header button must toggle once per click");
            const auto checked = button.grab().toImage();
            require(checked != unchecked, "Checkbox header button did not show its checked state");
            const QRect top(0, 0, unchecked.width(), unchecked.height() / 2);
            require(checked.copy(top) == unchecked.copy(top),
                    "Checking a header button moved or inverted its icon");
            button.setEnabled(false);
            button.click();
            require(button.isChecked() && toggles == 1,
                    "Disabled checkbox header button changed its saved choice");
        }
        setDensity(savedDensity);
    }
    {
        using namespace kobalt::ui;
        const int savedDensity = density();
        for (int ppi : { 167, 212, 300 }) {
            setDensity(ppi);
            for (int id = int(ControlIcon::Search); id <= int(ControlIcon::Download); ++id) {
                const auto glyph = ControlIcon(id);
                const auto icon = controlIcon(glyph);
                for (int size : { 19, 37, 83, 256 }) {
                    const auto raster = icon.pixmap(size, size).toImage();
                    require(raster.size() == QSize(size, size),
                            "Vector icon did not render at its requested pixel size");
                    int visible = 0;
                    for (int y = 0; y < size; ++y)
                        for (int x = 0; x < size; ++x)
                            visible += qAlpha(raster.pixel(x, y)) > 32;
                    require(visible > 3, "Vector glyph has no visible ink");
                    QImage direct(size, size, QImage::Format_ARGB32_Premultiplied);
                    direct.fill(Qt::transparent);
                    {
                        QPainter painter(&direct);
                        icon.paint(&painter, direct.rect());
                    }
                    require(direct.convertToFormat(QImage::Format_ARGB32)
                                    == raster.convertToFormat(QImage::Format_ARGB32),
                            "Icon pixmap and direct drawing use different geometry");
                }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                for (qreal dpr : { 1., 1.5, 2. }) {
                    const int pixels = qRound(38 * dpr);
                    const auto raster = icon.pixmap(QSize(38, 38), dpr);
                    require(raster.size() == QSize(pixels, pixels)
                                    && qFuzzyCompare(raster.devicePixelRatio(), dpr),
                            "Vector icon applied device pixel ratio twice or lost its physical resolution");
                    QImage direct(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
                    direct.fill(Qt::transparent);
                    direct.setDevicePixelRatio(dpr);
                    {
                        QPainter painter(&direct);
                        icon.paint(&painter, QRect(0, 0, 38, 38));
                    }
                    require(direct.convertToFormat(QImage::Format_ARGB32)
                                    == raster.toImage().convertToFormat(QImage::Format_ARGB32),
                            "High-DPI icon bitmap differs from direct vector drawing");
                }
#endif
            }
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, false);
            Button action(&host);
            for (auto glyph : { ControlIcon::Close, ControlIcon::Search, ControlIcon::Portrait,
                                ControlIcon::Download }) {
                action.setIconConfiguration({ glyph, IconRendition::Action });
                for (auto state : { QIcon::Off, QIcon::On }) {
                    const auto image = action.icon()
                                               .pixmap(QSize(128, 128), QIcon::Normal, state)
                                               .toImage()
                                               .convertToFormat(QImage::Format_ARGB32);
                    int ink = 0;
                    QRect bounds;
                    for (int y = 0; y < image.height(); ++y)
                        for (int x = 0; x < image.width(); ++x) {
                            const auto color = QColor::fromRgba(image.pixel(x, y));
                            if (color.alpha() > 128) {
                                require(color.lightness() == (state == QIcon::Off ? 0 : 255),
                                        "Action icon lost its active color");
                                bounds = bounds.united(QRect(x, y, 1, 1));
                                ++ink;
                            }
                        }
                    require(ink > 20, "Action rendition has no visible ink");
                    int extent = qRound(128.
                                        * int(glyph == ControlIcon::Close
                                                      ? metrics::control::closeInkSize
                                                      : metrics::control::actionInkSize)
                                        / int(metrics::control::iconCanvas));
                    if (glyph == ControlIcon::Search || glyph == ControlIcon::Download) {
                        // Regular Phosphor icons keep a shared scale rather than
                        // stretching each silhouette to the same visible extent.
                        const auto original = controlIcon(glyph).pixmap(256, 256).toImage();
                        QRect originalBounds;
                        for (int y = 0; y < original.height(); ++y)
                            for (int x = 0; x < original.width(); ++x)
                                if (qAlpha(original.pixel(x, y)) > 128)
                                    originalBounds = originalBounds.united(QRect(x, y, 1, 1));
                        extent = qRound(128. * int(metrics::control::actionInkSize)
                                        / int(metrics::control::iconCanvas)
                                        * qMax(originalBounds.width(), originalBounds.height())
                                        / 224.);
                    }
                    require(qAbs(qMax(bounds.width(), bounds.height()) - extent) <= 2,
                            "Action icon does not fit its configured vector scale");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                    const auto highDpi =
                            action.icon().pixmap(QSize(38, 38), 2., QIcon::Normal, state);
                    QImage direct(76, 76, QImage::Format_ARGB32_Premultiplied);
                    direct.fill(Qt::transparent);
                    direct.setDevicePixelRatio(2.);
                    {
                        QPainter painter(&direct);
                        action.icon().paint(&painter, QRect(0, 0, 38, 38), Qt::AlignCenter,
                                            QIcon::Normal, state);
                    }
                    require(highDpi.size() == QSize(76, 76) && highDpi.devicePixelRatio() == 2.
                                    && direct.convertToFormat(QImage::Format_ARGB32)
                                            == highDpi.toImage().convertToFormat(
                                                    QImage::Format_ARGB32),
                            "Action or active icon loses final device resolution");
#endif
                }
            }
        }
        setDensity(savedDensity);
        const auto cachedIcon = controlIcon(ControlIcon::Search, QColor("#153759"));
        const auto first = cachedIcon.pixmap(64, 64);
        const auto repeated = cachedIcon.pixmap(64, 64);
        require(first.cacheKey() == repeated.cacheKey(),
                "Repeated icon requests did not reuse their final-size raster");
        const auto recreated = controlIcon(ControlIcon::Search, QColor("#153759")).pixmap(64, 64);
        require(first.cacheKey() == recreated.cacheKey(),
                "Short-lived icons did not share their final-size raster");
        for (int color = 0; color < 80; ++color)
            controlIcon(ControlIcon::Search, QColor(color, 100, 200)).pixmap(64, 64);
        const auto evicted = cachedIcon.pixmap(64, 64);
        require(first.cacheKey() != evicted.cacheKey() && first.toImage() == evicted.toImage(),
                "Bounded icon cache failed to evict or changed regenerated pixels");
        const auto oversized = cachedIcon.pixmap(400, 400);
        const auto oversizedAgain = cachedIcon.pixmap(400, 400);
        require(oversized.cacheKey() != oversizedAgain.cacheKey()
                        && oversized.toImage() == oversizedAgain.toImage(),
                "Oversized icon entered the bounded cache or changed uncached output");
        const auto disabled = cachedIcon.pixmap(QSize(64, 64), QIcon::Disabled);
        require(disabled.toImage() != evicted.toImage(),
                "Icon cache mixed disabled and normal pixels");
        for (const QColor &ink : { QColor(Qt::black), QColor(Qt::white), QColor("#666666") }) {
            for (int transform = 0; transform < 5; ++transform) {
                QImage expected(120, 120, QImage::Format_ARGB32_Premultiplied);
                expected.fill(QColor("#4675a3"));
                QImage actual = expected;
                const auto prepare = [transform](QPainter &painter) {
                    if (transform == 1)
                        painter.translate(.25, .5);
                    if (transform == 2)
                        painter.scale(1.5, .75);
                    if (transform == 3) {
                        painter.translate(110, 0);
                        painter.scale(-1, 1);
                    }
                    if (transform == 4)
                        painter.setOpacity(.8);
                };
                {
                    QPainter painter(&expected);
                    prepare(painter);
                    paintOpeningIcon(painter, ControlIcon::Lock, QRect(10, 10, 64, 64), ink);
                }
                {
                    QPainter painter(&actual);
                    prepare(painter);
                    controlIcon(ControlIcon::Lock, ink).paint(&painter, QRect(10, 10, 64, 64));
                }
                require(actual == expected,
                        "Cached or transformed icon changed direct vector edge composition");
            }
        }
        QImage paper(96, 96, QImage::Format_ARGB32_Premultiplied);
        paper.fill(QColor("#4675a3"));
        QPainter painter(&paper);
        painter.setOpacity(.8);
        painter.setPen(Qt::red);
        painter.setBrush(Qt::green);
        painter.translate(2, 3);
        painter.setClipRect(QRect(0, 0, 90, 90));
        const auto transform = painter.transform();
        const auto pen = painter.pen();
        const auto brush = painter.brush();
        const auto clip = painter.clipRegion();
        for (int turn = 0; turn < 4; ++turn)
            controlIcon(ControlIcon(int(ControlIcon::Portrait) + turn), Qt::black, true)
                    .paint(&painter, QRect(5, 5, 76, 76));
        require(painter.transform() == transform && painter.pen() == pen && painter.brush() == brush
                        && painter.clipRegion() == clip && qFuzzyCompare(painter.opacity(), .8)
                        && painter.compositionMode() == QPainter::CompositionMode_SourceOver,
                "Drawing an icon changed its caller's painter state");
        painter.end();
        for (int y = 0; y < paper.height(); ++y)
            for (int x = 0; x < paper.width(); ++x)
                require(qAlpha(paper.pixel(x, y)) == 255,
                        "Orientation icon erased its caller's background");
    }
    {
        using namespace kobalt::ui;
        // The thick bezel must match the physical edge after Qt's rotation.
        for (bool sideButtons : { false, true }) {
            for (int turn = 0; turn < 4; ++turn) {
                const auto image = controlIcon(ControlIcon(int(ControlIcon::Portrait) + turn),
                                               Qt::black, sideButtons)
                                           .pixmap(128, 128)
                                           .toImage();
                int ink[4]{}; // top, right, bottom, left
                for (int along = 45; along < 83; ++along)
                    for (int edge = 0; edge < 40; ++edge) {
                        ink[0] += qAlpha(image.pixel(along, edge));
                        ink[1] += qAlpha(image.pixel(127 - edge, along));
                        ink[2] += qAlpha(image.pixel(along, 127 - edge));
                        ink[3] += qAlpha(image.pixel(edge, along));
                    }
                const int expected = ((sideButtons ? 1 : 2) - turn + 4) % 4;
                for (int edge = 0; edge < 4; ++edge)
                    require(edge == expected || ink[expected] > ink[edge],
                            "Rotation icon shows the wrong physical bezel edge");
            }
        }
    }
}
