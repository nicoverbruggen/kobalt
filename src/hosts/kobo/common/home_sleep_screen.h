#pragma once
#include "native_ui.h"
#include <QVector>
#include <QTimer>
#include <QVariantMap>
#include "storage/record_writer.h"
#include "storage/reader_storage.h"
#include "render/sleep_frame.h"
#include "platform/api/window_presentation.h"
#include <QObject>
#include <QPointer>
#include "battery_tracker.h"
#include <functional>
#include <memory>

namespace kobalt::nickel {
struct ReaderEnvironment;

// What Nickel shows, without separate windows. Empty behind its sleep and USB screens.
QImage nativeScreen();

// While Kobalt Library is open, it supplies the last-read book.
struct LibrarySleepSource
{
    struct Book
    {
        QString title, author;
        // The Library's percentage; -1 when unknown.
        int percent = -1;
    };

    // The open or last opened Library book, or empty to use Nickel's.
    std::function<QString()> identity;
    std::function<Book(const QString &identity)> book;
    // The book's own cover, decoded no larger than the screen.
    std::function<QImage(const QString &identity, QSize screen)> cover;
    // The Library screen, for the designs that dim the current screen.
    std::function<QImage()> page;
    // Whether Kobalt's Library is open; without a book it sleeps with Kobalt's logo.
    std::function<bool()> open;
};

class HomeSleepScreen final : public QObject
{
public:
    explicit HomeSleepScreen(storage::Paths paths, QObject *parent);
    std::function<void(NativeBatteryStatus)> batteryChanged;
    void observeActivity(std::function<void()> changed);
    BatteryTracker::State activity() const;
    void remember(const sleep::Snapshot &, const QString &identity);
    void forget();
    void prepare(bool enabled, bool powerOff = false);
    void preparePowerOff(sleep::Snapshot);
    // Rebuild from the last book's durable privacy choice, never a cached image.
    bool preparePrivateScreen(bool powerOff = false, const QString &identity = {});
    // Kobalt's own screen outside the reader, when Kobalt opened the last book.
    // Draws it from current data: the book's place, Nickel's progress, title
    // and full-size cover, and the wallpaper folder. Reading page and PNG over
    // text dim what Nickel shows, or use the cover when that cannot be read.
    // Nickel's own reading view keeps Nickel's screen. A private book keeps
    // its neutral screen. Returns false to leave Nickel's screen.
    bool prepareHomeScreen(bool powerOff = false, const QString &identity = {});

    // While set, the screen outside the reader follows the Library's last book.
    void setLibrarySource(LibrarySleepSource source);
    void observeBooks();
    void refreshBook();
    void setOpeningBook(const QString &identity, QVariantMap volume);
    void releaseBooks();
    void restoreBooks();
    void pauseBookUpdates(bool pause);
    void setPrivacy(const QString &identity, bool hidden);

    bool bookReady(const QString &identity) const { return states.contains(identity); }

    void setFontSource(ReaderEnvironment &environment, std::function<bool()> install);

    bool waitingForFonts() const { return !fontBackdrop.image.isNull(); }

    void persistPowerOff(const QString &identity);
    void present();
    // Drop the overlay while a sleep or tentative wake is in progress.
    void clearFrame();
    // A completed wake or a different owner ends the current status and orientation.
    void clear();
    // Waits for the background write of a remembered screen.
    void finishSave();
#ifdef KOBALT_SCENARIO_PLAYER
    QJsonObject takeSaveMeasurement();
#endif

private:
    bool eventFilter(QObject *, QEvent *) override;
    void updateBattery();
    void trackView(QWidget *widget, bool visible);
    QPointer<QWidget> homeView, readerView, storeView;
    std::function<void()> activityChanged;
    void privateFrame(bool powerOff, bool libraryLogo, const QJsonObject &bookState,
                      const QJsonObject &preferences, sleep::Snapshot source);
    QTimer bookChanges;
    QString openingBook, rememberedIdentity;
    QVariantMap openingVolume;
    QHash<QString, storage::JsonRead> states;
    bool privateBook(const QString &identity) const;
    QHash<QString, bool> privacyEdits;
    quint64 generation = 0;
    bool released = false, paused = false;
    storage::Paths paths;
    sleep::Snapshot snapshot, shutdownBackdrop, fontBackdrop;
    // What lies under the status, so a battery change repaints only that.
    QVector<QImage> underlay;
    // Clean Home page or shared artwork, before the sleeping status was painted.
    sleep::Snapshot homeBackdrop;
    NativeBatteryStatus paintedBattery;
    LibrarySleepSource library;
    void save(const sleep::Snapshot &, const QString &identity);
    bool poweredOff = false, invalidated = false;
    std::function<bool()> prepareFonts;
    void finishFonts(bool ready);
    sleep::Design statusPick(const QJsonObject &preferences, bool powerOff);
    sleep::Design lastStatus = sleep::Design::Stock;
    bool statusChosen = false;
    Qt::ScreenOrientation homeOrientation = Qt::PrimaryOrientation;
    void composeHome();
    void compose();
    std::unique_ptr<WindowPresentation> presentation;

    struct Saved
    {
        bool ok = false;
        QString token;
#ifdef KOBALT_SCENARIO_PLAYER
        double prepareMs = 0;
        QJsonObject measurement;
#endif
    };

    // Only this generation may supply the remembered image and token.
    std::shared_ptr<Saved> pendingSave;
    sleep::Snapshot remembered;
    QString rememberedToken;
#ifdef KOBALT_SCENARIO_PLAYER
    std::shared_ptr<Saved> measuredSave;
#endif
    storage::RecordWriter stateReader;
};
} // namespace kobalt::nickel
