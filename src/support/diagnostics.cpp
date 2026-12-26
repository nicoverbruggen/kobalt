#include "build_info.h"
#include "qt_compat.h"
#include "diagnostics.h"
#include "diagnostic_system.h"
#include "crash_context.h"
#include "main_thread.h"
#include "strings.h"
#include <QDateTime>
#include <QCoreApplication>
#include <QThread>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QMutexLocker>
#include <QVector>
#include <QWaitCondition>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fcntl.h>
#include <sys/stat.h>
#include <system_error>
#include <thread>
#include <utility>
#include <unistd.h>

namespace kobalt {
namespace {
QMutex mutex;
std::atomic<int> retainedFontBytes{ 0 }, previewBytes{ 0 };
QString logPath, markerPath;
bool paused = false, detailed = true;
bool syncing = true;
std::function<void(const QJsonObject &)> observer;
bool fileWrites = true;
DiagnosticSystem diagnosticSystem;

DiagnosticSystem systemProvider()
{
    QMutexLocker lock(&mutex);
    return diagnosticSystem;
}

constexpr qint64 normalLimit = 128 * 1024;
constexpr qint64 verboseLimit = 16 * 1024 * 1024;
constexpr int verboseHistory = 5;
constexpr qint64 batchLimit = 128 * 1024;
constexpr std::size_t queueLimit = 2048;
constexpr qint64 quietMilliseconds = 1000, maximumDelay = 5000;
// Routine activity in normal mode waits longer, so reading does not write the
// log every few seconds. Warnings, errors, verbose mode and forced flushes at
// sleep, close, USB and power-off keep the short delay.
constexpr qint64 routineQuietMilliseconds = 30000, routineMaximumDelay = 60000;

qint64 monotonicMilliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
}

struct Entry
{
    QString path;
    QByteArray event;
    QJsonObject fields;
    DiagnosticSeverity severity = DiagnosticSeverity::Activity;
    qint64 monotonic = 0, utc = 0;
    qint64 boot = -1;
    quintptr thread = 0;
    bool mainThread = false;
    qint64 fileLimit = normalLimit;
    bool keepContext = false;
    int history = 1;
    std::function<void(QJsonObject)> memorySample = {};
    std::function<void()> sample = {};
};

// Keep the queue alive even on exit paths that skip Qt application destruction.
// The fatal handler never accesses it.
std::deque<Entry> &queue = *new std::deque<Entry>;
QWaitCondition &wake = *new QWaitCondition, &idle = *new QWaitCondition;
std::thread *writer = nullptr;
thread_local bool onWriter = false;
bool stopping = false, writing = false, forceFlush = false;
bool writerStartDeferred = false;
int activeOpenings = 0;
bool openingFinished = false;
qint64 firstPending = 0, lastInput = 0;
void addMemory(QJsonObject &fields);

QJsonObject record(const Entry &entry)
{
    auto fields = entry.fields;
    fields["event"] = QString::fromLatin1(entry.event);
    fields["severity"] = QString::fromLatin1(entry.severity == DiagnosticSeverity::Error ? "error"
                                                     : entry.severity == DiagnosticSeverity::Warning
                                                     ? "warning"
                                                     : "activity");
    fields["monotonic_ms"] = double(entry.monotonic);
    fields["utc"] =
            QDateTime::fromMSecsSinceEpoch(entry.utc).toUTC().toString("yyyy-MM-ddTHH:mm:ss.zzz")
            + 'Z';
    fields["pid"] = int(getpid());
    if (entry.boot >= 0)
        fields["boot_ms"] = double(entry.boot);
    fields["thread"] = QString::number(entry.thread, 16);
    fields["main_thread"] = entry.mainThread;
    return fields;
}

// One descriptor held in reserve: with none left, listing them or opening the
// log would fail. Whoever needs the slot closes the reserve, uses the slot and
// takes the reserve back at once.
std::atomic<int> descriptorReserve{ -1 };
std::atomic<qint64> descriptorReported{ -1 };

void takeDescriptorReserve()
{
    if (descriptorReserve.load() >= 0)
        return;
    int reserve = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    // Keep standard input, output and error free for their usual numbers.
    if (reserve >= 0 && reserve < 3) {
        const int moved = ::fcntl(reserve, F_DUPFD_CLOEXEC, 3);
        ::close(reserve);
        reserve = moved;
    }
    int expected = -1;
    if (reserve >= 0 && !descriptorReserve.compare_exchange_strong(expected, reserve))
        ::close(reserve);
}

bool releaseDescriptorReserve()
{
    const int reserve = descriptorReserve.exchange(-1);
    if (reserve < 0)
        return false;
    ::close(reserve);
    return true;
}

// True only if the entire batch reached the active file and was synced.
bool append(const QString &name, const QByteArray &bytes, bool sync, qint64 fileLimit, int history)
{
    bool synced = false;
    const auto path = QFile::encodeName(name);
    const int flags = O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
    int fd = ::open(path.constData(), flags, 0600);
    // Out of descriptors, the log uses the reserve's slot.
    if (fd < 0 && (errno == EMFILE || errno == ENFILE) && releaseDescriptorReserve())
        fd = ::open(path.constData(), flags, 0600);
    struct stat info{};
    if (fd >= 0 && fstat(fd, &info) == 0 && S_ISREG(info.st_mode)) {
        if (info.st_size + bytes.size() > fileLimit) {
            ::close(fd);
            fd = -1;
            const auto previous = [&path](int generation) {
                return path + ".previous"
                        + (generation == 1 ? QByteArray() : '.' + QByteArray::number(generation));
            };
            bool shifted = true;
            for (int generation = history; generation > 1; --generation) {
                if (::rename(previous(generation - 1).constData(), previous(generation).constData())
                            < 0
                    && errno != ENOENT) {
                    shifted = false;
                    break;
                }
            }
            if (shifted && ::rename(path.constData(), previous(1).constData()) == 0)
                fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                            0600);
        }
        if (fd >= 0) {
            qint64 written = 0;
            while (written < bytes.size()) {
                const auto count = ::write(fd, bytes.constData() + written, bytes.size() - written);
                if (count < 0 && errno == EINTR)
                    continue;
                if (count <= 0)
                    break;
                written += count;
            }
            if (sync)
                synced = ::fdatasync(fd) == 0 && written == bytes.size();
        }
    }
    if (fd >= 0 && ::close(fd) != 0)
        synced = false;
    takeDescriptorReserve();
    return synced;
}

bool enqueue(Entry entry)
{
    if (queue.size() >= queueLimit)
        return false;
    if (queue.empty())
        firstPending = monotonicMilliseconds();
    queue.push_back(std::move(entry));
    return true;
}

// aboutToQuit handlers still log events. Finish those before Qt tears down
// the services the writer uses for timestamps and file access.
void stopWriter()
{
    mainthread::blocking("diagnostic-log-flush");
    QMutexLocker lock(&mutex);
    stopping = true;
    forceFlush = true;
    wake.wakeAll();
    auto *thread = std::exchange(writer, nullptr);
    lock.unlock();
    thread->join();
    delete thread;
}

// Called with the mutex held. No formatting, sampling or I/O holds it.
bool startWriter()
{
    if (stopping)
        return false;
    if (writer)
        return true;
    if (writerStartDeferred)
        return false;
    const auto run = [] {
        onWriter = true;
        QMutexLocker lock(&mutex);
        qint64 lastMemory = 0;
        QString contextPath;
        QJsonObject context;
        for (;;) {
            while (queue.empty()) {
                if (stopping)
                    return;
                wake.wait(&mutex);
            }
            const auto now = monotonicMilliseconds();
            const bool urgent =
                    detailed || std::any_of(queue.begin(), queue.end(), [](const Entry &entry) {
                        return entry.severity != DiagnosticSeverity::Activity;
                    });
            const auto quiet = urgent ? quietMilliseconds : routineQuietMilliseconds;
            const auto longest = urgent ? maximumDelay : routineMaximumDelay;
            // A stalled opening must reach the log even if the user keeps
            // tapping. Batch bursts of font and progress events together.
            const auto deadline = activeOpenings
                    ? firstPending + quietMilliseconds
                    : std::min(firstPending + longest, std::max(firstPending, lastInput) + quiet);
            const auto delay = deadline - now;
            const bool sampling = std::any_of(queue.begin(), queue.end(), [](const Entry &entry) {
                return bool(entry.memorySample) || bool(entry.sample);
            });
            if (!forceFlush && !openingFinished && !sampling && delay > 0) {
                wake.wait(&mutex, static_cast<unsigned long>(delay));
                continue;
            }
            std::deque<Entry> batch;
            batch.swap(queue);
            const bool sync = syncing
                    && (activeOpenings || openingFinished || forceFlush
                        || std::any_of(batch.begin(), batch.end(), [](const Entry &entry) {
                               return entry.severity != DiagnosticSeverity::Activity;
                           }));
            openingFinished = false;
            const bool sample = now - lastMemory >= 1000;
            const bool writeSample = detailed;
            writing = true;
            lock.unlock();
            QString path;
            QByteArray bytes;
            qint64 fileLimit = normalLimit;
            int history = 1;
            bool sampled = false;
            for (const auto &entry : batch) {
                if (entry.sample) {
                    // A queued task can read or clear the log. Finish earlier
                    // events first, even when they came in the same batch.
                    if (!bytes.isEmpty()) {
                        append(path, bytes, sync, fileLimit, history);
                        bytes.clear();
                    }
                    entry.sample();
                    continue;
                }
                if (entry.memorySample) {
                    QJsonObject fields;
                    addMemory(fields);
                    entry.memorySample(std::move(fields));
                    continue;
                }
                if (entry.event.isEmpty()) {
                    // A successful batch sync also covers this lifecycle boundary.
                    // An empty batch still needs to sync earlier writes.
                    bool synced = false;
                    if (!bytes.isEmpty()) {
                        synced = append(path, bytes, sync, fileLimit, history);
                        bytes.clear();
                    }
                    if (!synced || path != entry.path || fileLimit != entry.fileLimit
                        || history != entry.history)
                        append(entry.path, {}, sync, entry.fileLimit, entry.history);
                    continue;
                }
                auto fields = record(entry);
                if (sample && !sampled) {
                    // Normal logs keep the sample out of the line. Taking it still
                    // refreshes the crash report's resource snapshot and raises
                    // memory-pressure warnings.
                    if (writeSample) {
                        addMemory(fields);
                    } else {
                        QJsonObject unwritten;
                        addMemory(unwritten);
                    }
                    sampled = true;
                    lastMemory = now;
                }
                // Keep build and power capabilities independently of event rotation.
                // Driver inventory also survives rotation. All context writes run here.
                if (entry.keepContext
                    && (entry.event == "startup" || entry.event == "power-observer"
                        || entry.event == "standby-input-device"
                        || entry.event == "standby-diagnostic-capabilities"
                        || entry.event == "standby-kernel-capabilities")) {
                    if (contextPath != entry.path || entry.event == "startup") {
                        contextPath = entry.path;
                        context = {};
                    }
                    if (entry.event == "standby-input-device") {
                        auto devices = context.value("input_devices").toObject();
                        devices[fields.value("event_device").toString()] = fields;
                        context["input_devices"] = devices;
                    } else {
                        const auto key = entry.event == "startup"              ? "startup"
                                : entry.event == "standby-kernel-capabilities" ? "standby_kernel"
                                : entry.event == "power-observer"              ? "power_observer"
                                                                  : "standby_diagnostics";
                        context[key] = fields;
                    }
                    QSaveFile snapshot(
                            QFileInfo(entry.path).dir().filePath("session-context.json"));
                    const auto data = QJsonDocument(context).toJson();
                    if (snapshot.open(QIODevice::WriteOnly) && snapshot.write(data) == data.size())
                        snapshot.commit();
                }
                const auto line = QJsonDocument(fields).toJson(QJsonDocument::Compact) + '\n';
                if (line.size() > 4096)
                    continue;
                if (!bytes.isEmpty()
                    && (path != entry.path || fileLimit != entry.fileLimit
                        || history != entry.history || bytes.size() + line.size() > batchLimit)) {
                    append(path, bytes, sync, fileLimit, history);
                    bytes.clear();
                }
                path = entry.path;
                fileLimit = entry.fileLimit;
                history = entry.history;
                bytes += line;
            }
            if (!bytes.isEmpty())
                append(path, bytes, sync, fileLimit, history);
            lock.relock();
            writing = false;
            if (queue.empty()) {
                forceFlush = false;
                idle.wakeAll();
            }
        }
    };
    try {
        writer = new std::thread(run);
    } catch (const std::system_error &) {
        return false;
    }
    qAddPostRoutine(stopWriter);
    return true;
}

// The caller holds the queue lock. Leave a rejected callback with its caller
// so its captures are released after unlocking.
bool enqueueTask(std::function<void()> &task)
{
    const bool queued = enqueue({});
    if (queued)
        queue.back().sample.swap(task);
    if (startWriter())
        wake.wakeAll();
    return queued;
}

bool drain(int milliseconds)
{
    if (!startWriter())
        return false;
    // A queued boundary also syncs bytes from earlier unsynced batches when
    // the queue is empty. All file access remains on the writer thread.
    if (fileWrites && !logPath.isEmpty()) {
        Entry boundary{ logPath,
                        {},
                        {},
                        DiagnosticSeverity::Activity,
                        monotonicMilliseconds(),
                        QDateTime::currentMSecsSinceEpoch() };
        boundary.fileLimit = detailed ? verboseLimit : normalLimit;
        boundary.history = detailed ? verboseHistory : 1;
        enqueue(std::move(boundary));
    }
    forceFlush = true;
    wake.wakeAll();
    QElapsedTimer timer;
    timer.start();
    while (!queue.empty() || writing) {
        if (milliseconds < 0) {
            idle.wait(&mutex);
            continue;
        }
        const auto left = milliseconds - timer.elapsed();
        if (left <= 0 || !idle.wait(&mutex, (unsigned long)left))
            return queue.empty() && !writing;
    }
    forceFlush = false;
    return true;
}

// Resident memory when the first book began to open, in KiB, or -1.
std::atomic<qint64> memoryBase{ -1 };

// Resident and peak resident memory in KiB, or -1 where unknown, and the
// part above the base once it is known.
void addMemory(QJsonObject &fields)
{
    const auto system = systemProvider();
    if (system.sample) {
        const auto sample = system.sample(monotonicMilliseconds());
        for (auto it = sample.begin(); it != sample.end(); ++it)
            fields[it.key()] = it.value();
    }
    fields["private_font_bytes"] = retainedFontBytes.load();
    fields["font_preview_bitmap_bytes"] = previewBytes.load();
    fields["resource_sample_monotonic_ms"] = double(monotonicMilliseconds());
    // Keep pressure evidence even in release logs. The available value is not
    // interchangeable with MemFree; old kernels may provide only the latter.
    const bool low = fields.contains("available_kib")
            && fields.value("available_kib").toDouble() < 16 * 1024;
    if (fields.contains("available_kib"))
        fields["memory_pressure"] = low;
    static qint64 lastWarning = -60000;
    const auto now = monotonicMilliseconds();
    if (low && now - lastWarning >= 60000) {
        lastWarning = now;
        diagnostic("memory-pressure", { { "available_kib", fields.value("available_kib") } },
                   DiagnosticSeverity::Warning);
    }
    QJsonObject resources;
    for (const auto *key :
         { "resource_sample_monotonic_ms", "rss_kib", "peak_rss_kib", "virtual_kib", "data_kib",
           "available_kib", "free_kib", "threads", "fd_count", "fd_highest", "fd_soft_limit",
           "fd_hard_limit", "memory_pressure", "private_font_bytes", "font_preview_bitmap_bytes" })
        if (fields.contains(key))
            resources[key] = fields.value(key);
    const auto snapshot = QJsonDocument(resources).toJson(QJsonDocument::Compact) + '\n';
    crashContext::resources.store(snapshot.constData(), std::size_t(snapshot.size()));
    const qint64 base = memoryBase;
    if (base < 0)
        return;
    if (fields.value("rss_kib").isDouble())
        fields["kobalt_rss_kib"] = fields.value("rss_kib").toDouble() - double(base);
    if (fields.value("peak_rss_kib").isDouble())
        fields["kobalt_peak_kib"] = fields.value("peak_rss_kib").toDouble() - double(base);
}
} // namespace

void setDiagnosticSystem(DiagnosticSystem system)
{
    QMutexLocker lock(&mutex);
    diagnosticSystem = std::move(system);
}

void setDiagnosticFontBytes(qint64 bytes)
{
    retainedFontBytes.store(int(bytes));
}

void setDiagnosticPreviewBytes(int bytes)
{
    previewBytes.store(bytes);
}

void setDiagnosticsSync(bool enabled)
{
    QMutexLocker lock(&mutex);
    syncing = enabled;
}

bool setDiagnosticFileWrites(bool enabled)
{
    QMutexLocker lock(&mutex);
    const bool previous = fileWrites;
    fileWrites = enabled;
    if (!enabled && !queue.empty()) {
        forceFlush = true;
        wake.wakeAll();
    }
    return previous;
}

bool diagnosticWriterIdle()
{
    QMutexLocker lock(&mutex);
    return queue.empty() && !writing;
}

void setDiagnosticObserver(std::function<void(const QJsonObject &)> value)
{
    QMutexLocker lock(&mutex);
    observer = std::move(value);
}

QString diagnosticErrorCode(const QString &reason)
{
    if (reason.isEmpty())
        return {};
    int count = 0;
    const auto *entries = strings::entries(&count);
    // Never persist arbitrary error text: it may contain a private file path.
    for (int i = 0; i < count; ++i) {
        const auto &entry = entries[i];
        if (std::strncmp(entry.key, "error.", 6) == 0
            && (reason == QString::fromUtf8(entry.value) || reason == QLatin1String(entry.key)))
            return QString::fromLatin1(entry.key);
    }
    return QStringLiteral("unknown");
}

void pauseDiagnostics(bool value)
{
    // Storage can be exported next. Finish the queued events first.
    if (value)
        mainthread::blocking("diagnostic-log-flush");
    QMutexLocker lock(&mutex);
    paused = value;
    if (value) {
        // A failed pre-USB drain must not write to storage during export.
        writerStartDeferred = !drain(-1);
    } else if (writerStartDeferred) {
        writerStartDeferred = false;
        if (!queue.empty() && startWriter())
            wake.wakeAll();
    }
}

bool diagnosticsActive()
{
    QMutexLocker lock(&mutex);
    return !stopping && !paused && (detailed || bool(observer)) && !logPath.isEmpty();
}

bool diagnosticsRequested(const QString &profile)
{
#ifdef KOBALT_VERBOSE_DIAGNOSTICS
    Q_UNUSED(profile);
    return true;
#else
    return qgetenv("KOBALT_DIAGNOSTICS") == "1" || QFile::exists(profile + "/diagnostics-enabled");
#endif
}

void initializeDiagnostics(const QString &directory, bool verbose)
{
    {
        QMutexLocker lock(&mutex);
        if (!QDir().mkpath(directory))
            return;
        logPath = directory + "/events.jsonl";
        detailed = verbose;
        takeDescriptorReserve();
        lastInput = monotonicMilliseconds();
    }
    auto fields = kobalt::qt::object({ { "build", __DATE__ " " __TIME__ }, { "qt", qVersion() } });
#ifdef KOBALT_VERSION
    fields["version"] = QString::fromLatin1(KOBALT_VERSION);
#endif
    const auto system = systemProvider();
    if (system.startup) {
        const auto device = system.startup();
        for (auto it = device.begin(); it != device.end(); ++it)
            fields[it.key()] = it.value();
    }
    fields["source_commit"] = QString::fromLatin1(kobaltCommit);
    fields["source_modified"] = bool(KOBALT_COMMIT_MODIFIED);
    fields["verbose"] = verbose;
    fields["log_limit_bytes"] = double(verbose ? verboseLimit : normalLimit);
    fields["log_history_files"] = verbose ? verboseHistory : 1;
    diagnostic("startup", fields);
}

OpeningDiagnostics::OpeningDiagnostics()
{
    QMutexLocker lock(&mutex);
    ++activeOpenings;
    if (!queue.empty())
        wake.wakeAll();
}

OpeningDiagnostics::~OpeningDiagnostics()
{
    QMutexLocker lock(&mutex);
    --activeOpenings;
    // The writer syncs any batch it already took. Request an immediate sync
    // for the pending batch without keeping forceFlush set during reading.
    if (!queue.empty()) {
        openingFinished = true;
        wake.wakeAll();
    }
}

void diagnosticInput()
{
    QMutexLocker lock(&mutex);
    lastInput = monotonicMilliseconds();
}

void sampleDiagnosticMemory(std::function<void(QJsonObject)> done)
{
    QMutexLocker lock(&mutex);
    if (stopping || !done)
        return;
    if (queue.size() < queueLimit) {
        if (queue.empty())
            firstPending = monotonicMilliseconds();
        queue.emplace_front();
        queue.front().memorySample.swap(done);
    }
    // Keep the owned callback queued if the worker cannot start yet.
    if (startWriter())
        wake.wakeAll();
}

bool diagnosticTask(std::function<void()> task)
{
    QMutexLocker lock(&mutex);
    if (stopping || !task)
        return false;
    return enqueueTask(task);
}

void setDiagnosticsMarker(const QString &profile)
{
#ifdef KOBALT_VERBOSE_DIAGNOSTICS
    Q_UNUSED(profile);
#else
    QMutexLocker lock(&mutex);
    markerPath = profile.isEmpty() ? QString() : profile + "/diagnostics-enabled";
#endif
}

QString diagnosticsMarker()
{
    QMutexLocker lock(&mutex);
    return markerPath;
}

bool detailedDiagnostics()
{
    QMutexLocker lock(&mutex);
    return detailed;
}

void setDetailedDiagnostics(bool value)
{
    QString marker;
    {
        QMutexLocker lock(&mutex);
        detailed = value;
        marker = markerPath;
    }
    if (marker.isEmpty())
        return;
    diagnosticTask([marker, value] {
        if (!value) {
            QFile::remove(marker);
            return;
        }
        QFile file(marker);
        if (file.open(QIODevice::WriteOnly))
            file.close();
    });
}

namespace {
QStringList logGenerations(const QString &log)
{
    QStringList paths{ log, log + ".previous" };
    for (int generation = 2; generation <= verboseHistory; ++generation)
        paths.append(log + ".previous." + QString::number(generation));
    return paths;
}
} // namespace

void clearDiagnosticLog()
{
    const auto log = diagnosticLogPath();
    if (log.isEmpty())
        return;
    diagnosticTask([log] {
        for (const auto &file : logGenerations(log))
            QFile::remove(file);
    });
}

qint64 diagnosticLogBytes()
{
    const auto log = diagnosticLogPath();
    if (log.isEmpty())
        return -1;
    qint64 total = 0;
    for (const auto &file : logGenerations(log))
        total += QFileInfo(file).size();
    return total;
}

QJsonObject diagnosticStartupFields()
{
    const auto system = systemProvider();
    return system.startup ? system.startup() : QJsonObject();
}

QString diagnosticLogPath()
{
    QMutexLocker lock(&mutex);
    return logPath;
}

bool sampleDiagnostics(std::function<void()> sample)
{
    QMutexLocker lock(&mutex);
    if (stopping || !sample || paused || (!detailed && !observer) || logPath.isEmpty())
        return false;
    return enqueueTask(sample);
}

void markMemoryBase()
{
    static std::atomic_bool marked{ false };
    if (marked.exchange(true))
        return;
    sampleDiagnosticMemory([](QJsonObject fields) {
        const auto rss = fields.value("rss_kib");
        if (!rss.isDouble())
            return;
        memoryBase = qint64(rss.toDouble());
        // Not `rss_kib`: a detailed log adds its own sample under that name.
        QJsonObject base;
        base["base_rss_kib"] = rss;
        diagnostic("memory-base", base, DiagnosticSeverity::Activity);
    });
}

void diagnostic(const char *event, QJsonObject fields, bool)
{
    diagnostic(event, std::move(fields), DiagnosticSeverity::Activity);
}

void diagnostic(const char *event, QJsonObject fields, DiagnosticSeverity severity)
{
    const int savedErrno = errno;
    // Record only event names and resource counters, never arbitrary paths,
    // book identifiers or user text. This survives an unflushed event queue.
    char recent[1024];
    int used = std::snprintf(recent, sizeof(recent), "event=%.*s monotonic_ms=%lld", 96, event,
                             static_cast<long long>(monotonicMilliseconds()));
    for (const auto *key :
         { "file_bytes", "retained_bytes", "budget_bytes", "released_bytes", "id" }) {
        if (!fields.contains(key) || used < 0 || used >= int(sizeof(recent)) - 2)
            continue;
        const int n = std::snprintf(recent + used, sizeof(recent) - std::size_t(used), " %s=%.0f",
                                    key, fields.value(key).toDouble());
        if (n > 0)
            used = qMin(int(sizeof(recent)) - 2, used + n);
    }
    if (used > 0 && used < int(sizeof(recent)) - 1) {
        recent[used++] = '\n';
        crashContext::event(recent, std::size_t(used));
    }
    Entry entry{ {},       QByteArray(event),       std::move(fields),
                 severity, monotonicMilliseconds(), QDateTime::currentMSecsSinceEpoch() };

    entry.thread = reinterpret_cast<quintptr>(QThread::currentThreadId());
    entry.mainThread = QCoreApplication::instance()
            && QThread::currentThread() == QCoreApplication::instance()->thread();
    std::function<void(const QJsonObject &)> notify;
    {
        QMutexLocker lock(&mutex);
        if (diagnosticSystem.bootMilliseconds)
            entry.boot = diagnosticSystem.bootMilliseconds();
        // Samples accepted before shutdown can still produce log entries.
        if ((!stopping || onWriter) && !paused && !logPath.isEmpty()) {
            entry.path = logPath;
            entry.fileLimit = detailed ? verboseLimit : normalLimit;
            entry.keepContext = detailed;
            entry.history = detailed ? verboseHistory : 1;
            notify = observer;
            if (fileWrites) {
                enqueue(entry);
                if (startWriter())
                    wake.wakeAll();
            }
        }
    }
    // Evaluation observes the original fields regardless of disk policy.
    if (notify)
        notify(record(entry));
    errno = savedErrno;
}

DiagnosticOperation::DiagnosticOperation(const char *name, std::function<bool()> stopped)
    : operation(name), interrupted(std::move(stopped))
{
    if (!name || !diagnosticsActive())
        return;
    static std::atomic<quint64> sequence{ 0 };
    id = ++sequence;
    elapsed.start();
    diagnostic("operation-start",
               { { "operation", QString::fromLatin1(operation) }, { "operation_id", double(id) } },
               false);
}

DiagnosticOperation::~DiagnosticOperation()
{
    if (!id)
        return;
    diagnostic("operation-end",
               { { "operation", QString::fromLatin1(operation) },
                 { "operation_id", double(id) },
                 { "interrupted", interrupted && interrupted() },
                 { "elapsed_ms", elapsed.nsecsElapsed() / 1e6 } },
               false);
}

bool flushDiagnostics(int milliseconds)
{
    mainthread::blocking("diagnostic-log-flush");
    QMutexLocker lock(&mutex);
    return drain(milliseconds);
}

void reportDescriptorExhaustion(const char *context, int error)
{
    if (error != EMFILE && error != ENFILE)
        return;
    const int savedError = errno;
    const auto now = monotonicMilliseconds();
    auto last = descriptorReported.load();
    if ((last >= 0 && now - last < 60000)
        || !descriptorReported.compare_exchange_strong(last, now)) {
        errno = savedError;
        return;
    }
    const auto system = systemProvider();
    releaseDescriptorReserve();
    auto fields = system.descriptors ? system.descriptors() : qt::object({ { "listed", false } });
    takeDescriptorReserve();
    fields["context"] = QString::fromLatin1(context);
    fields["errno"] = error;
    diagnostic("descriptor-exhaustion", fields, DiagnosticSeverity::Error);
    errno = savedError;
}
} // namespace kobalt
