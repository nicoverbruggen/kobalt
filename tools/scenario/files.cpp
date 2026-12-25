#include "files.h"
#include "player.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QPointer>
#include <QJsonDocument>
#include <QSaveFile>
#include <fcntl.h>
#include <unistd.h>

namespace kobalt::scenario {
namespace {
bool writeResults(const QString &path, const QJsonObject &header,
                  const QVector<QJsonObject> &results)
{
    mainthread::blocking("scenario-results-write");
    QSaveFile output(path);
    const auto writeLine = [&](const QJsonObject &object) {
        const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
        return output.write(bytes) == bytes.size();
    };
    if (!output.open(QIODevice::WriteOnly) || !writeLine(header))
        return false;
    for (const auto &result : results)
        if (!writeLine(result))
            return false;
    return output.flush() && !fsync(output.handle()) && output.commit();
}

QString reportPath(const QString &directory)
{
    return directory + QStringLiteral("/validation-report.json");
}

bool writeReport(const QString &directory, const QJsonObject &header,
                 const QVector<QJsonObject> &results)
{
    mainthread::blocking("scenario-report-write");
    QJsonArray rows;
    for (const auto &result : results)
        rows.append(result);
    QSaveFile output(reportPath(directory));
    const auto bytes =
            QJsonDocument(qt::object({ { "run", header }, { "results", rows } })).toJson();
    return output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size()
            && output.commit();
}

// For a reader that is opened again after the run stopped. Collecting builds
// the same report from the journal, see finish_journal in device-summary.cmake.
bool writeStoppedReport(const QString &directory)
{
    mainthread::blocking("scenario-journal-read");
    QFile input(Journal::path(directory));
    if (!input.open(QIODevice::ReadOnly))
        return false;
    auto header = QJsonDocument::fromJson(input.readLine()).object();
    QVector<QJsonObject> results;
    QString running;
    while (!input.atEnd()) {
        const auto line = QJsonDocument::fromJson(input.readLine()).object();
        // A restart can cut off the last line.
        if (!line.contains("id"))
            continue;
        const bool started = line.value("status").toString() == QLatin1String("running");
        running = started ? line.value("id").toString() : QString();
        if (!started)
            results.append(line);
    }
    if (!running.isEmpty())
        results.append(qt::object(
                { { "id", running },
                  { "kind", running.startsWith(QLatin1String("check.")) ? "check" : "e2e" },
                  { "status", "failed" },
                  { "samples", QJsonArray() },
                  { "reason", "Kobalt stopped or restarted during this scenario" } }));
    else {
        const auto reason = results.isEmpty()
                ? QStringLiteral("Kobalt stopped before the first scenario")
                : QStringLiteral("Kobalt stopped after %1, before it saved the results")
                          .arg(results.last().value("id").toString());
        running = QStringLiteral("run");
        results.append(qt::object({ { "id", running },
                                    { "kind", "run" },
                                    { "status", "failed" },
                                    { "samples", QJsonArray() },
                                    { "reason", reason } }));
    }
    header["stopped_in"] = running;
    header["result_count"] = results.size();
    header["outcomes"] = outcomes(results);
    return writeReport(directory, header, results);
}

// The line must survive a restart of the device, not only of the reader.
bool appendLine(const QString &path, const QJsonObject &line)
{
    mainthread::blocking("scenario-journal-write");
    const auto bytes = QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n';
    // Append without O_CREAT. A missing journal must never restart without its header.
    const int file = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_APPEND | O_CLOEXEC);
    if (file < 0)
        return false;
    const bool saved = ::write(file, bytes.constData(), size_t(bytes.size())) == bytes.size()
            && ::fsync(file) == 0;
    return ::close(file) == 0 && saved;
}

void postFileWork(storage::RecordWriter &writer, std::function<bool()> work,
                  std::function<void(bool)> done)
{
    const auto finish = [done](bool ok) {
        qt::invoke(qApp, [done, ok] { done(ok); }, Qt::QueuedConnection);
    };
    if (!writer.tryPost([work, finish] {
            const bool ok = work();
            finish(ok);
            return ok;
        }))
        finish(false);
}

// Waits for `post` to report its result while application events run.
bool await(const std::function<void(std::function<void(bool)>)> &post)
{
    QEventLoop waiting;
    QPointer<QEventLoop> guard(&waiting);
    post([guard](bool ok) {
        if (guard)
            guard->exit(ok ? 1 : 0);
    });
    return waiting.exec() == 1;
}
} // namespace

Journal::Journal(storage::RecordWriter &writer, const QString &path, const QJsonObject &header)
    : writer(writer), file(path)
{
    write([path, header] {
        mainthread::blocking("scenario-journal-reset");
        // Replace the previous journal only when the new header is ready.
        const auto report = reportPath(QFileInfo(path).path());
        return (!QFile::exists(report) || QFile::remove(report)) && writeResults(path, header, {});
    });
}

void Journal::write(storage::RecordWriter::Write work)
{
    if (saved)
        saved = await([&](std::function<void(bool)> done) {
            postFileWork(writer, std::move(work), std::move(done));
        });
}

bool Journal::started(const QString &id)
{
    write([path = file, id] {
        return appendLine(path, qt::object({ { "id", id }, { "status", "running" } }));
    });
    return saved;
}

void Journal::finished(const QJsonObject &result)
{
    write([path = file, result] { return appendLine(path, result); });
}

QString Journal::path(const QString &directory)
{
    return directory + QStringLiteral("/scenarios-running.jsonl");
}

QString Journal::stoppedIn(const QString &path)
{
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly))
        return {};
    // A restart can cut off the last line. The line before it still counts.
    QString id;
    while (!input.atEnd()) {
        const auto line = QJsonDocument::fromJson(input.readLine()).object();
        if (line.contains("id"))
            id = line.value("status").toString() == QLatin1String("running")
                    ? line.value("id").toString()
                    : QString();
    }
    return id.isEmpty() ? QStringLiteral("run") : id;
}

QJsonObject outcomes(const QVector<QJsonObject> &results)
{
    int completed = 0, skipped = 0, failed = 0;
    for (const auto &result : results) {
        const auto status = result.value("status").toString();
        ++(status == QLatin1String("completed")         ? completed
                   : status == QLatin1String("skipped") ? skipped
                                                        : failed);
    }
    return qt::object({ { "completed", completed }, { "skipped", skipped }, { "failed", failed } });
}

bool clearCaches(storage::RecordWriter &writer, const storage::Paths &paths)
{
    if (paths.directory.isEmpty())
        return false;
    // The next step needs cold caches. Continue to dispatch application events until they are ready.
    return await([&](std::function<void(bool)> done) {
        postFileWork(
                writer,
                [paths] {
                    mainthread::blocking("scenario-cache-removal");
                    const QFileInfo document(paths.documentCache());
                    if (document.isSymLink())
                        return QFile::remove(document.filePath());
                    return !document.exists()
                            || (document.isDir() && QDir(document.filePath()).removeRecursively());
                },
                std::move(done));
    });
}

void saveResults(storage::RecordWriter &writer, const QString &path, const QJsonObject &header,
                 const QVector<QJsonObject> &results, std::function<void(bool)> done)
{
    postFileWork(
            writer,
            [path, header, results] {
                const auto directory = QFileInfo(path).path();
                if (!writeResults(path, header, results)
                    || !writeReport(directory, header, results))
                    return false;
                // A leftover journal would make the next start report a stopped run.
                const auto journal = Journal::path(directory);
                return !QFile::exists(journal) || QFile::remove(journal);
            },
            std::move(done));
}

void saveStoppedReport(storage::RecordWriter &writer, const QString &directory,
                       std::function<void(bool)> done)
{
    postFileWork(writer, [directory] { return writeStoppedReport(directory); }, std::move(done));
}

bool matchesDigest(const QString &path, const QString &sha256)
{
    QFile book(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return book.open(QIODevice::ReadOnly) && hash.addData(&book)
            && hash.result().toHex() == sha256.toLatin1();
}

bool pairedBook(const QString &root, const QString &path, const QString &sha256)
{
    return path == root + QStringLiteral("/kobalt-eval/kobalt-benchmark.kepub.epub")
            && matchesDigest(path, sha256);
}

QString profileDirectory(const QString &directory)
{
    return directory + QStringLiteral("/scenarios/profile");
}

QString checkProfile(const QString &directory)
{
    QFile source(directory + QStringLiteral("/scenarios/scenarios.json"));
    if (!source.open(QIODevice::ReadOnly))
        return {};
    const auto file = QJsonDocument::fromJson(source.readAll()).object();
    const auto options = fileOptions(file);
    if (!options.filter.isEmpty() && !needsScratchProfile(file, options))
        return {};
    const auto profile = profileDirectory(directory);
    // A run that stopped can leave any state behind. A paired run brings its own.
    if (!file.value("isolated_profile").toBool() && !QDir(profile).removeRecursively())
        return {};
    // A package that was unpacked by hand has no profile folder yet.
    return QDir().mkpath(profile) ? profile : QString();
}
} // namespace kobalt::scenario
