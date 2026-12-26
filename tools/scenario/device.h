#pragma once
#include "storage/record_writer.h"
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <functional>

class QGraphicsView;
class QWidget;

namespace kobalt {
class ReaderLifecycleController;
struct ReaderHostServices;

namespace scenario {
// Prepare the packaged books before the reader takes input.
struct DeviceRun
{
    // Empties the scratch profile. The event log of a run that stopped moves
    // to `stopped-events.jsonl`.
    bool prepare(const QString &home);
    // Runs the timed scenarios and then the device checks. The result stays on
    // the screen until the user confirms it, and then the window closes. After
    // a run that stopped, it shows where and starts only when the user asks.
    void start(QWidget &window, ReaderLifecycleController &controller, QGraphicsView &canvas,
               const ReaderHostServices &services, std::function<void(const QString &)> open);

    QString directory;
    // The books of the package by their name in the catalog.
    QMap<QString, QString> books;
    // The scenario in which the run before this start stopped, if it did.
    QString stopped;
    // Close the window without waiting for someone to read the result.
    bool unattended = false;
    // Extra host-level busy check (e.g. an Android loading overlay still covering the canvas).
    std::function<bool()> busy;
    QJsonObject catalog, header;
    storage::RecordWriter writer{ storage::RecordWriter::Delivery::All };
};
} // namespace scenario
} // namespace kobalt
