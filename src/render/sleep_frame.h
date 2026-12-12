#pragma once

#include "model/sleep_settings.h"
#include <QImage>
#include <QRect>

namespace kobalt::sleep {
// Text the newer designs draw besides the status, captured at sleep.
// Empty strings and a negative time mean unknown; designs leave those out.
struct Details
{
    // `left` is the time left without "to go", for the letter.
    // `font` is the reader's chosen body face, for the letter. `greeting`
    // replaces "Goodnight" on the Night screen when the reader set one.
    QString title{}, author{}, chapter{}, clock{}, left{}, font{}, greeting{};
    qint64 todayMilliseconds = -1;
};

// Keep the backdrop separate from the card so sleep and power-off can use
// the same saved page with their own current status.
struct Snapshot
{
    QImage image;
    Qt::ScreenOrientation orientation = Qt::PrimaryOrientation;
    QString progress, remaining;
    bool dark = false;
    Mode mode = Mode::Stock;
    bool dimPage = true;
    // Unknown in snapshots saved before the percentage was stored.
    int percent = -1;
    // Tenths of a percent when Progress percentages shows one decimal,
    // otherwise -1 and the designs show the whole `percent`.
    int percentTenths = -1;
    Tile tile = Tile::Bookmark;
    // The design that draws the status. A Custom screen is captured as the
    // status it chose, such as Seal, over its own `mode`.
    Design design = Design::Bookmark;
    Place place = Place::Default;
    Details details{};
    // Where the fitted cover sits in a Cover backdrop; empty when unknown.
    QRect coverArea{};
    // Set only when the native full-size cover supplied the decoded image.
    QString coverPath{};
    qint64 coverBytes = 0, coverModified = 0;
    bool privateBook = false;
    // Kobalt's Library logo screen on Kobo: the bookmark shows only the
    // status and is shorter. Never saved.
    bool statusOnly = false;
};

} // namespace kobalt::sleep
