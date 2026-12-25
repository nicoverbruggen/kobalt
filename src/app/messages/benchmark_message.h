#pragma once
#include "platform/api/reader_host_services.h"
#include "support/strings.h"
#include <QJsonObject>
#include <QStringList>
#include <QVector>
#include <functional>
#include <utility>

namespace kobalt {
// The titles for the end of a run. A scenario file can declare its own as
// `success_title` and `failure_title`.
struct BenchmarkTitles
{
    QString finished, failed;

    explicit BenchmarkTitles(const QJsonObject &file)
        : finished(file.value("success_title").toString(strings::get("benchmark.finished"))),
          failed(file.value("failure_title").toString(strings::get("benchmark.failed")))
    {
    }
};

// What the reader tells the user when a benchmark run ends. A run fails when
// a scenario failed, every check or timing was skipped, or the results could
// not be saved. `folder` holds the results, as the user finds it on a computer.
inline ReaderNotice benchmarkNotice(const QVector<QJsonObject> &results, bool saved,
                                    const QString &folder, const BenchmarkTitles &titles)
{
    struct Counts
    {
        int completed = 0, failed = 0, skipped = 0;

        int total() const { return completed + failed + skipped; }

        bool ran() const { return completed || !total(); }

        QString text(const char *key) const
        {
            return strings::get(key).arg(completed).arg(failed).arg(skipped);
        }
    } checks, timings;

    QString firstFailure, reason;
    for (const auto &result : results) {
        auto &counts = result.value("kind").toString() == QLatin1String("check") ? checks : timings;
        const auto status = result.value("status").toString();
        if (status == QLatin1String("completed")) {
            ++counts.completed;
        } else if (status == QLatin1String("skipped")) {
            ++counts.skipped;
        } else {
            if (checks.failed + timings.failed == 0) {
                firstFailure = result.value("id").toString();
                reason = result.value("reason").toString();
            }
            ++counts.failed;
        }
    }
    const int failed = checks.failed + timings.failed;
    QStringList parts;
    if (!saved)
        parts.append(strings::get("benchmark.not_saved"));
    else if (results.isEmpty())
        parts.append(strings::get("benchmark.no_scenarios"));
    if (checks.total())
        parts.append(checks.text("benchmark.checks"));
    if (timings.total())
        parts.append(timings.text("benchmark.timings"));
    if (failed && reason.isEmpty())
        parts.append(strings::get("benchmark.first_failure").arg(firstFailure));
    else if (failed)
        parts.append(strings::get("benchmark.first_failure_reason").arg(firstFailure, reason));
    parts.append(strings::get("benchmark.connect").arg(folder));
    const bool succeeded = saved && !results.isEmpty() && !failed && checks.ran() && timings.ran();
    return { succeeded ? titles.finished : titles.failed, parts.join(QStringLiteral("\n\n")),
             QStringLiteral("benchmarkNotice") };
}

// What the reader tells the user when the run before this start never ended.
// A new run waits for the user, because it could stop in the same place.
inline ReaderNotice benchmarkStoppedNotice(const QString &scenario, const QString &folder,
                                           const BenchmarkTitles &titles,
                                           std::function<void()> startAgain)
{
    const auto message = scenario == QLatin1String("run")
            ? strings::get("benchmark.stopped")
            : strings::get("benchmark.stopped_in").arg(scenario);
    return { titles.failed,
             message + QStringLiteral("\n\n") + strings::get("benchmark.connect").arg(folder),
             QStringLiteral("benchmarkNotice"), strings::get("benchmark.start_again"),
             std::move(startAgain) };
}
} // namespace kobalt
