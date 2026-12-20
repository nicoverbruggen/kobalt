#include "library_sleep_frame.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "library/library_store.h"
#include "app/reader/sleep/sleep_screen.h"
#include "reading/sleep_status.h"
#include "render/sleep_paint.h"
#include "support/strings.h"
#include <QImageReader>
#include <utility>

namespace kobalt::shell {
QImage librarySleepFrame(const ReaderLifecycleController &controller, const library::Store &store,
                         QSize screenSize, BatteryStatus battery, const QString &clock,
                         bool poweredOff)
{
    const auto preferences = controller.preferences();
    const auto picked = sleep::randomStatus(preferences, poweredOff)
            ? sleep::pickStatus(sleep::Design::Random)
            : sleep::Design::Bookmark;
    const auto look = sleep::look(preferences, poweredOff, picked);
    if (look.mode == sleep::Mode::Stock)
        return {};

    const library::Book *last = nullptr;
    for (const auto &book : store.index().books)
        if (!book.hidden && book.mark != library::Book::Mark::Unread && book.opened > 0
            && (!last || book.opened > last->opened))
            last = &book;

    sleep::Snapshot shot;
    shot.design = look.design;
    shot.tile = look.tile;
    shot.mode = look.mode;
    shot.dimPage = false;
    shot.dark = preferences.value("dark_mode").toBool();
    shot.details.clock = clock;
    shot.details.greeting = preferences.value(sleep::greetingKey).toString();
    const auto saved = last ? controller.savedState(last->key) : QJsonObject{};
    shot.place = sleep::place(preferences, saved.value("sleep_positions").toObject(), look);
    if (last && !saved.isEmpty()) {
        shot.percent = last->status() == library::Status::Finished ? 100 : last->percent;
        shot.progress =
                strings::get("sleep.percent_read").arg(reader::sleepPercentText(shot, true));
        if (saved.value("hide_book_on_sleep_screen").toBool()) {
            shot = sleep::privateSnapshot(screenSize, preferences, shot, true, poweredOff, picked);
        } else {
            shot.details.title = last->displayTitle();
            shot.details.author = last->author;
            // With no open page, use the cached cover as the book backdrop.
            if (look.mode != sleep::Mode::Plain && !last->cover.isEmpty()) {
                QImageReader coverReader(store.coverPath(last->cover));
                const auto dimensions = coverReader.size();
                if (dimensions.isValid() && dimensions.width() <= 1024
                    && dimensions.height() <= 1024) {
                    const auto cover = coverReader.read();
                    if (!cover.isNull()) {
                        shot.image = reader::sleepCoverBackground(cover, screenSize);
                        shot.coverArea = sleep::coverArea(cover.size(), screenSize);
                    }
                }
            }
        }
    }
    if (shot.image.isNull()) {
        if (look.design == sleep::Design::Cover
            || (look.tile == sleep::Tile::None && sleep::tiled(look.design)))
            return {};
        shot.image = QImage(screenSize, QImage::Format_RGB32);
        shot.image.fill(shot.dark ? Qt::black : Qt::white);
    }
    const auto status = poweredOff ? reader::SleepStatus::PoweredOff
            : battery.fullyCharged ? reader::SleepStatus::Charged
            : battery.charging     ? reader::SleepStatus::Charging
                                   : reader::SleepStatus::Sleeping;
    auto backdrop = std::exchange(shot.image, {});
    return reader::sleepDesignImage(std::move(backdrop), shot, battery.percent, status);
}
} // namespace kobalt::shell
