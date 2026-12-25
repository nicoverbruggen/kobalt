#pragma once
#include <QJsonObject>
#include <QPair>
#include <QPoint>
#include <QPointF>
#include <QString>
#include <QVector>
#include <functional>

class QWidget;
class QWindow;

namespace kobalt::scenario {
// What a platform supplies so the player can drive its reader. The player
// itself only presses widgets by name, sends keys and waits for widgets and
// diagnostics events, so the same scenario file runs on every platform.
struct Host
{
    // The open reader window, or null. Required for opening books.
    std::function<QWidget *()> reader;
    // Starts opening the book with this key from the scenario file's `books`.
    // Returns false when the host cannot open books by itself; scenarios that
    // need it are then skipped.
    std::function<bool(const QString &key)> open;
    // Whether the host can open the book with this key at all, asked before
    // the open book closes. Optional; without it every key is assumed.
    std::function<bool(const QString &key)> opens;
    // Whether the reader's engine has work in flight. Required for open, hold and settle.
    std::function<bool()> busy;
    // Whether no book is open and nothing is still closing. Optional.
    std::function<bool()> idle;
    // Removes the disposable caches of the book with this key, so its next
    // opening starts cold. Called only while no book is open. Optional.
    std::function<bool(const QString &key)> forget;
    // Whether a dictionary is installed. Optional; without it the player
    // assumes one is.
    std::function<bool()> dictionary;
    // Whether the device has a front light. Optional; scenarios that need it
    // are skipped without it.
    std::function<bool()> light;
    // Whether the reader's rotation choices turn the screen. Optional;
    // scenarios that need it are skipped without it.
    std::function<bool()> rotation;
    // Whether Kobalt draws the sleep screen of this device. Optional;
    // scenarios that need it are skipped when it does not.
    std::function<bool()> sleepScreens;
    // The window that receives input for `point` in `widget`, and the point in
    // that window. Input goes through the window system, as real input does.
    std::function<QPair<QWindow *, QPointF>(QWidget *widget, const QPoint &point)> locate;
    // Presses or releases at `point` in `widget` instead, for a platform whose
    // input filters must not see synthesized window-system input. Optional.
    std::function<void(QWidget *widget, const QPoint &point, bool press)> press;
    // Evaluation-only sleep persistence benchmark. Returns measurements, or an
    // `error`. An empty request restores overrides and drains pending writes.
    std::function<QJsonObject(const QJsonObject &)> sleepPersistence;
    // Whether KOSync can turn Wi-Fi on and off on this host. Optional;
    // scenarios that need it are skipped without it.
    std::function<bool()> wifiControl;
    // Starts the host's own sync with its store, as the host's sync button
    // does, and returns without waiting for the sync to end. Returns an empty
    // string or why the sync did not start. Optional; scenarios that need it
    // are skipped without it.
    std::function<QString()> nativeSync;
    // Whether that sync is still running. Optional.
    std::function<bool()> nativeSyncing;
    // Turns Wi-Fi off and returns an empty string, or why it could not. It
    // may return before the radio is down. Optional; a `wifi` step without it
    // skips the scenario.
    std::function<QString()> wifiOff;
    // Whether the radio is up. Optional; without it a `wifi` step does not
    // wait for the radio to go down.
    std::function<bool()> wifiUp;
    // Real time in milliseconds, including time the device spent suspended.
    // Optional; without it `wait_ms` counts the process's elapsed time, which
    // stops while a Kobo is in standby.
    std::function<qint64()> realMilliseconds;
    // Keeps the device awake (true) or lets it suspend again (false). The
    // player keeps it awake for the whole run, except for a scenario that sets
    // `"standby": true`. Optional.
    std::function<void(bool)> keepAwake;
};

struct Options
{
    // Runs only scenarios whose id starts with this, or that this starts with.
    // A list separated by commas runs exactly the scenarios it names.
    QString filter;
    // Multiplies each scenario's repetitions. Warm-up runs stay as they are.
    double repeatScale = 1;
    // The key of the book that is already open, if any.
    QString openBook;
    // Whether the host reads and writes the scratch profile. A run that needs
    // it plays nothing without it.
    bool scratchProfile = false;
    // Without a filter, also runs the device checks. They come after every
    // timed scenario, so they cannot change a timing.
    bool checks = false;
    // Called before each scenario, and with its result after it. Neither
    // counts towards the scenario's own time. False stops the run before
    // any action when the host cannot record the start.
    std::function<bool(const QString &id)> started;
    std::function<void(const QJsonObject &result)> finished;
    // Whether the host is closing. The run then ends without a result for the
    // scenario that was interrupted. Optional.
    std::function<bool()> closing;
};

// The filter, repetitions and device checks that a scenario file asks for. The
// host fills in the rest.
Options fileOptions(const QJsonObject &file);

// Whether this run must not touch the reader's own profile: it plays a device
// check, or it is the default or a paired run. A filter that could name a check
// counts too.
bool needsScratchProfile(const QJsonObject &file, const Options &options);

// The scenarios of `file` that a run with these options plays, in order.
QVector<QJsonObject> selected(const QJsonObject &file, const Options &options);

// Runs the scenarios in `file`, a parsed scenario file, and returns one result
// per scenario: its id, kind, paths, unit, fixture, status (`completed`,
// `skipped` or `failed`), duration_ms, reason, samples and stages. Diagnostics must be
// active, because samples come from diagnostics events.
QVector<QJsonObject> run(const QJsonObject &file, const Host &host, const Options &options = {});
} // namespace kobalt::scenario
