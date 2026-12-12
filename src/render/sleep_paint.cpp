#include "sleep_paint.h"
#include "page_refresh_regions.h"
#include <QPainter>

namespace kobalt::sleep {
bool needsImageCleanup(const QImage &frame, bool colorDisplay)
{
    if (frame.isNull())
        return true;
    const int columns = qMin(64, frame.width()), rows = qMin(64, frame.height());
    const int samples = columns * rows;
    const auto midtone = [](QRgb pixel) {
        const int gray = qGray(pixel);
        return gray >= 32 && gray <= 223;
    };
    int color = 0, midtones = 0;
    for (int row = 0; row < rows; ++row) {
        const int y = (2 * row + 1) * qint64(frame.height()) / (2 * rows);
        for (int col = 0; col < columns; ++col) {
            // Stagger alternate rows to avoid following the same text stems.
            const int x = (4 * col + 1 + 2 * (row % 2)) * qint64(frame.width()) / (4 * columns);
            const QRgb pixel = frame.pixel(x, y);
            if (qAlpha(pixel) != 255)
                return true;
            if (colorDisplay && hasVisibleColor(pixel))
                ++color;
            // Text edges contain gray too. Look for gray that extends across
            // and down the screen instead of counting isolated edge pixels.
            if (midtone(pixel) && midtone(frame.pixel(qMin(x + 1, frame.width() - 1), y))
                && midtone(frame.pixel(x, qMin(y + 1, frame.height() - 1))))
                ++midtones;
        }
    }
    // A color thumbnail or a sizable area of gray warrants a clean refresh.
    // Ordinary black text, its antialiased edges and small icons do not.
    return color * 100 >= samples || midtones * 10 >= samples;
}

Snapshot privateSnapshot(QSize size, bool dark, bool followReading)
{
    if (size.isEmpty() || qint64(size.width()) * size.height() > 4 * 1024 * 1024)
        size = QSize(800, 1200);
    Snapshot snapshot;
    snapshot.image = QImage(followReading ? size
                                          : QSize(qMin(size.width(), size.height()),
                                                  qMax(size.width(), size.height())),
                            QImage::Format_RGB32);
    snapshot.image.fill(dark ? Qt::black : Qt::white);
    snapshot.orientation = Qt::PortraitOrientation;
    snapshot.dark = dark;
    snapshot.mode = Mode::Plain;
    snapshot.design = Design::Card;
    snapshot.tile = Tile::Card;
    snapshot.dimPage = false;
    snapshot.privateBook = true;
    return snapshot;
}

QRect coverArea(QSize cover, QSize size)
{
    if (cover.isEmpty() || size.isEmpty())
        return {};
    const auto fitted = cover.scaled(size, Qt::KeepAspectRatio);
    return { QPoint((size.width() - fitted.width()) / 2, (size.height() - fitted.height()) / 2),
             fitted };
}

QImage coverBackground(const QImage &cover, QSize size)
{
    if (cover.isNull() || size.isEmpty() || qint64(size.width()) * size.height() > 4 * 1024 * 1024)
        return {};
    QImage background(size, QImage::Format_RGB32);
    if (background.isNull())
        return {};
    background.fill(Qt::black);
    const QRect area = coverArea(cover.size(), size);
    QPainter painter(&background);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(area, cover);
    painter.end();
    return background;
}

void drawOverlay(QImage &page, const QImage &overlay)
{
    const QSize size = overlay.size().scaled(page.size(), Qt::KeepAspectRatio);
    const QRect area(QPoint((page.width() - size.width()) / 2, (page.height() - size.height()) / 2),
                     size);
    QPainter painter(&page);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(area, overlay);
}

Snapshot privateSnapshot(QSize size, const QJsonObject &preferences, Snapshot source,
                         bool followReading, bool poweredOff, Design picked)
{
    auto snapshot = privateSnapshot(size, preferences.value("dark_mode").toBool(source.dark),
                                    followReading);
    const auto chosen = look(preferences, poweredOff, picked);
    snapshot.design = chosen.design;
    snapshot.tile = chosen.tile;
    if (snapshot.design == Design::Stock) {
        snapshot.design = Design::Card;
        snapshot.tile = Tile::Card;
    }
    if (chosen.mode == Mode::Cover)
        snapshot.image.fill(Qt::black);
    snapshot.place = source.place;
    snapshot.percent = source.percent;
    snapshot.percentTenths = source.percentTenths;
    snapshot.progress = source.progress;
    snapshot.remaining = source.remaining;
    snapshot.details = source.details;
    snapshot.details.title.clear();
    snapshot.details.author.clear();
    snapshot.details.chapter.clear();
    snapshot.details.greeting = preferences.value(greetingKey).toString();
    return snapshot;
}
} // namespace kobalt::sleep
