#include "library_sleep.h"
#include "app/reader/settings/dialogs/sleep_greeting.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/sleep/sleep_screen.h"
#include "storage/sleep_snapshot.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/controls/brand_icon.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QPainter>

namespace kobalt::library {
using namespace reader;

namespace {
// Sample artwork is local to the gallery. Never read a previous book or its progress.
QImage sampleCover()
{
    QImage image(480, 720, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(Qt::black, 4));
    painter.drawRect(image.rect().adjusted(20, 20, -20, -20));
    painter.drawRect(image.rect().adjusted(30, 30, -30, -30));
    ui::paintBrandIcon(painter, QRectF(163, 205, 154, 166), Qt::black);
    painter.setFont(ui::interfaceFont(58));
    ui::drawSegmentPrivateText(painter, QRect(40, 390, 400, 100), strings::get("app.wordmark"),
                               Qt::AlignCenter);
    return image;
}

QImage samplePage(bool dark)
{
    QImage image(480, 720, QImage::Format_RGB32);
    image.fill(dark ? Qt::black : Qt::white);
    QPainter painter(&image);
    painter.setPen(QPen(dark ? Qt::white : Qt::black, 4));
    for (int line = 0; line < 28; ++line) {
        const int y = 60 + line * 22;
        painter.drawLine(line % 7 ? 35 : 60, y, line % 7 == 6 ? 285 : 445, y);
    }
    return image;
}
} // namespace

LibrarySleep::LibrarySleep(QWidget &surface, const ReaderHostServices &host,
                           QJsonObject &preferences, std::function<void()> changed)
    : surface(surface), host(host), preferences(preferences), changed(std::move(changed))
{
}

sleep::Snapshot LibrarySleep::sample() const
{
    sleep::Snapshot shot;
    shot.dark = ui::darkTheme(&surface);
    shot.percent = 42;
    shot.progress = strings::get("sleep.percent_read").arg(sleepPercentText(shot, true));
    shot.remaining = sleepTimeLeft(5400000);
    shot.details.title = strings::get("app.name");
    shot.details.clock = QStringLiteral("09:41");
    shot.details.todayMilliseconds = 1800000;
    shot.details.greeting = preferences.value(sleep::greetingKey).toString();
    shot.tile = sleep::savedTile(preferences);
    return shot;
}

QHash<int, sleep::Place> LibrarySleep::places() const
{
    QHash<int, sleep::Place> result;
    for (auto design : sleep::customStatuses)
        result.insert(int(design), sleep::place(preferences, {}, design));
    return result;
}

void LibrarySleep::open()
{
    if (gallery)
        return;
    QVector<SleepGallery::Entry> entries;
    for (auto design : sleep::designs) {
        if (design == sleep::Design::Stock && !host.lifecycle.showStockSleepScreen)
            continue;
        entries.append({ design, design != sleep::Design::Overlay });
    }
    const auto native = host.lifecycle.nativeSleepPreview;
    gallery = new SleepGallery(&surface, entries, sleep::design(preferences), sample(),
                               surface.size(), native ? native() : sleep::NativePreview{},
                               sleep::followsReading(preferences));
    gallery->setGeometry(surface.rect());
    cover = sampleCover();
    page = samplePage(ui::darkTheme(&surface));
    gallery->setCover(cover);
    gallery->setPage(page);
    gallery->setCustom(sleep::custom(preferences));
    gallery->setPlaces(places());
    gallery->followOrientationChanged = [this](bool on, std::function<void(bool)> done) {
        preferences[sleep::followOrientationKey] = on;
        done(true);
    };
    gallery->chosen = [this](sleep::Design design) {
        if (design == sleep::Design::Custom)
            return customize(design);
        sleep::setDesign(preferences, design);
        preferences.remove("kobalt_sleep_screen");
        changed();
        closeGallery();
    };
    gallery->unavailable = [this](sleep::Design design) {
        help("sleepOverlayHelp", SleepGallery::label(design),
             strings::get("settings.sleep_overlay_description"));
    };
    gallery->closed = [this] { closeGallery(); };
    gallery->customize = [this](sleep::Design design) { customize(design); };
    gallery->show();
    gallery->raise();
    gallery->setFocus();
    loadImages();
}

void LibrarySleep::customize(sleep::Design design)
{
    if (editor || !gallery)
        return;
    if (design == sleep::Design::Night) {
        showSleepGreeting(&surface, this, host.integrations.keyboard, greeting, keyboard,
                          preferences, [this](const QJsonObject &next) {
                              preferences = next;
                              if (gallery)
                                  gallery->setSample(sample());
                          });
        return;
    }
    SleepEditor::Setup setup;
    setup.bookAvailable = false;
    setup.arrange = design != sleep::Design::Custom;
    setup.wallpaperHelp = !host.lifecycle.sleepWallpaperDirectories.isEmpty();
    setup.custom = sleep::custom(preferences);
    setup.preset = gallery->look(design);
    setup.sample = sample();
    setup.screen = surface.size();
    if (!sleep::followsReading(preferences) && setup.screen.width() > setup.screen.height())
        setup.screen.transpose();
    setup.places = places();
    if (!setup.arrange && !preferences.contains(sleep::customKey)) {
        sleep::Layer start;
        if (sleep::asLayer(sleep::design(preferences), sleep::savedTile(preferences), start))
            setup.custom.sleep = setup.custom.off = start;
    }
    editor = new SleepEditor(&surface, setup);
    editor->setGeometry(surface.rect());
    editor->setImages(cover, page, overlay);
    editor->wallpaperWanted = [this](const QString &name, QSize size) { wallpaper(name, size); };
    if (!setup.arrange)
        wallpaper({}, {});
    editor->help = [this] {
        help("sleepWallpaperHelp", strings::get("sleep.wallpaper_help_title"),
             strings::get("sleep.wallpaper_help"));
    };
    editor->done = [this] {
        auto global = preferences.value(sleep::placesKey).toObject();
        const auto moved = editor->moved();
        for (auto it = moved.begin(); it != moved.end(); ++it)
            sleep::setPlace(global, sleep::Design(it.key()), it.value());
        if (global.isEmpty())
            preferences.remove(sleep::placesKey);
        else
            preferences[sleep::placesKey] = global;
        if (!editor->arranging()) {
            sleep::setCustom(preferences, editor->custom());
            sleep::setDesign(preferences, sleep::Design::Custom);
            preferences.remove("kobalt_sleep_screen");
            gallery->setCustom(editor->custom());
            gallery->setCurrent(sleep::Design::Custom);
            loadImages();
        }
        gallery->setPlaces(places());
        editor->hide();
        editor->deleteLater();
        editor.clear();
        gallery->setFocus();
        changed();
    };
    editor->show();
    editor->raise();
    editor->setFocus();
}

void LibrarySleep::help(const QString &name, const QString &title, const QString &message)
{
    auto *notice = new ui::NoticeModal(&surface, { message, title, {}, name + "Title" },
                                       { strings::get("common.ok"), name + "Close" });
    notice->setObjectName(name + "Popup");
    notice->setGeometry(surface.rect());
    notice->dismissed = [notice] {
        notice->hide();
        notice->deleteLater();
    };
    connect(notice->primaryButton(), &QPushButton::clicked, notice, notice->dismissed);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
}

void LibrarySleep::closeGallery()
{
    gallery->hide();
    gallery->deleteLater();
    gallery.clear();
    ++generation;
    cover = page = overlay = QImage();
}

bool LibrarySleep::dismiss()
{
    if (editor)
        editor->done();
    else if (gallery)
        closeGallery();
    else
        return false;
    return true;
}

void LibrarySleep::turn(int direction)
{
    if (!editor)
        ui::turnVisiblePageControl(gallery, direction);
}

void LibrarySleep::resize()
{
    if (gallery)
        gallery->setGeometry(surface.rect());
    if (editor)
        editor->setGeometry(surface.rect());
}

// Use the sleep image worker so USB handoff can stop queued file reads.
void LibrarySleep::loadImages()
{
    const auto overlays = host.lifecycle.sleepOverlayDirectories;
    const auto backgrounds = host.lifecycle.sleepWallpaperDirectories;
    if (overlays.isEmpty() && backgrounds.isEmpty())
        return;
    const auto custom = sleep::custom(preferences);
    const auto bound = surface.size();
    const auto request = ++generation;
    const QPointer<LibrarySleep> guard(this);
    storage::queueSleepSnapshotWork(QStringLiteral("library-gallery"), [=] {
        const auto layer = overlays.isEmpty() ? QImage() : storage::loadSleepOverlay(overlays);
        const auto image = [&](const sleep::Layer &item) {
            return item.backdrop == sleep::Mode::Wallpaper
                    ? storage::loadSleepWallpaper(backgrounds, item.wallpaper, bound)
                    : QImage();
        };
        const auto sleeping = image(custom.sleep);
        const auto off = custom.same ? sleeping : image(custom.off);
        qt::invoke(
                qApp,
                [=] {
                    if (!guard || guard->generation != request || !guard->gallery)
                        return;
                    guard->overlay = layer;
                    guard->gallery->setEnabled(sleep::Design::Overlay, !layer.isNull());
                    guard->gallery->setOverlay(layer);
                    guard->gallery->setWallpapers(sleeping, off);
                    if (guard->editor)
                        guard->editor->setOverlay(layer);
                },
                Qt::QueuedConnection);
    });
}

void LibrarySleep::wallpaper(const QString &name, QSize size)
{
    const auto directories = host.lifecycle.sleepWallpaperDirectories;
    if (directories.isEmpty())
        return;
    const auto target = editor;
    storage::queueSleepSnapshotWork(
            QStringLiteral("library-wallpaper-") + name + QString::number(size.width()), [=] {
                const auto names = storage::sleepWallpapers(directories);
                const auto image = size.isEmpty()
                        ? QImage()
                        : storage::loadSleepWallpaper(directories, name, size);
                qt::invoke(
                        qApp,
                        [=] {
                            if (!target)
                                return;
                            target->setWallpapers(names);
                            if (!size.isEmpty())
                                target->setWallpaper(name, size, image);
                        },
                        Qt::QueuedConnection);
            });
}
} // namespace kobalt::library
