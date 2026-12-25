#pragma once
#include "storage/record_writer.h"
#include "storage/reader_storage.h"
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <functional>

namespace kobalt::scenario {
// Clears the disposable book caches before the next scenario step.
bool clearCaches(storage::RecordWriter &writer, const storage::Paths &paths);

// Whether a book file has the digest that the catalog pins.
bool matchesDigest(const QString &path, const QString &sha256);
// A library book can have the same name as the packaged fixture.
bool pairedBook(const QString &root, const QString &path, const QString &sha256);

// Device checks and isolated comparisons share this disposable profile.
QString profileDirectory(const QString &directory);

// Select the disposable profile at startup, or return an empty string to
// keep the reader's own profile. The default run and every run that needs the
// disposable one use it. It starts empty on every start of the reader. A filter
// that selects no device check keeps the reader's own. The result is also empty
// when the disposable profile cannot be created, and the player then refuses
// the run.
QString checkProfile(const QString &directory);

// Follows a run on disk, so that a crash, a hang or a forced restart does not
// lose it. The file has the run's header, then a `running` line as a scenario
// starts and its result as it ends. Saving the results removes the file, so a
// file that is there belongs to a run that stopped.
class Journal
{
public:
    // The host's Delivery::All writer outlives the run and its last sync.
    Journal(storage::RecordWriter &writer, const QString &path, const QJsonObject &header);
    // Returns once the line is on the disk, so that the write does not overlap
    // the scenario. Application events run while it waits.
    bool started(const QString &id);
    void finished(const QJsonObject &result);

    // A failed journal must survive. Do not start another scenario or replace
    // it with a final report from a partial run.
    bool good() const { return saved; }

    static QString path(const QString &directory);
    // The scenario in which the run of this journal stopped. Empty without a
    // journal. Returns "run" if no scenario was active.
    static QString stoppedIn(const QString &path);

private:
    void write(storage::RecordWriter::Write work);

    storage::RecordWriter &writer;
    const QString file;
    bool saved = true;
};

// Counts the results by outcome for the header of a finished run.
QJsonObject outcomes(const QVector<QJsonObject> &results);

// Saves the results in `path` and the report next to them. The report is one
// JSON document with everything about the run, for a person or an issue. It has
// no book titles, account data or serial numbers. Removes the journal of the
// run. Delivers the result on the application thread.
void saveResults(storage::RecordWriter &writer, const QString &path, const QJsonObject &header,
                 const QVector<QJsonObject> &results, std::function<void(bool)> done);

// Writes the report of a run that stopped, from the journal in `directory`.
void saveStoppedReport(storage::RecordWriter &writer, const QString &directory,
                       std::function<void(bool)> done);
} // namespace kobalt::scenario
