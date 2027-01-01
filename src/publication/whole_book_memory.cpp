#include "whole_book_memory.h"
#include "resource_cache.h"
#include <QFile>
#include <QMutex>
#include <limits>
#include <utility>
#ifdef __APPLE__
#  include <unistd.h>
#endif

namespace kobalt {
qint64 totalMemoryKib(const QByteArray &meminfo)
{
    for (const auto &line : meminfo.split('\n')) {
        if (!line.startsWith("MemTotal:"))
            continue;
        bool ok = false;
        const qint64 value = line.mid(9).simplified().split(' ').value(0).toLongLong(&ok);
        return ok ? value : -1;
    }
    return -1;
}

qint64 availableMemoryKib(const QByteArray &meminfo)
{
    qint64 free = -1;
    qint64 inactiveFile = 0;
    for (const auto &line : meminfo.split('\n')) {
        const auto readKib = [&] {
            bool ok = false;
            const auto fields = line.mid(line.indexOf(':') + 1).simplified();
            const auto value = fields.split(' ').value(0).toLongLong(&ok);
            return ok && value >= 0 ? value : qint64(-1);
        };
        if (line.startsWith("MemAvailable:")) {
            const auto available = readKib();
            if (available >= 0)
                return available;
        } else if (line.startsWith("MemFree:")) {
            free = readKib();
        } else if (line.startsWith("Inactive(file):")) {
            inactiveFile = readKib();
        }
    }
    // Older kernels omit MemAvailable. Count only inactive file pages as reclaimable.
    if (free < 0 || inactiveFile < 0 || inactiveFile > std::numeric_limits<qint64>::max() - free)
        return free;
    return free + inactiveFile;
}

qint64 processRssKib(const QByteArray &status)
{
    for (const auto &line : status.split('\n')) {
        if (!line.startsWith("VmRSS:"))
            continue;
        bool ok = false;
        const qint64 value = line.mid(6).simplified().split(' ').value(0).toLongLong(&ok);
        return ok && value >= 0 ? value : -1;
    }
    return -1;
}

WholeBookMemoryBudget wholeBookMemoryBudget(qint64 totalKib, qint64 availableKib)
{
    if (totalKib <= 0)
        return {};
    // Keep headroom for the kernel, Nickel and active chapter reading so a
    // whole-book build does not drive a memory-limited device into reclaim
    // stalls or an OOM kill.
    const qint64 minAvailableKib = qBound(qint64(48 * 1024), totalKib / 5, qint64(128 * 1024));
    const qint64 usableKib = availableKib >= 0 ? qMax(qint64(0), availableKib - minAvailableKib)
                                               : qMax(qint64(0), totalKib / 2 - minAvailableKib);
    // CREngine expands uncompressed XHTML by roughly 5x in memory for DOM
    // nodes, UTF-32 attribute tables, ID maps, layout rects and caches.
    const qint64 maxSpineBytes = (usableKib * 1024) / 5;
    return { maxSpineBytes, usableKib, minAvailableKib };
}

bool wholeBookFitsBudget(qint64 spineBytes, const WholeBookMemoryBudget &budget)
{
    if (budget.maxSpineBytes < 0)
        return true;
    return budget.maxSpineBytes > 0 && spineBytes <= budget.maxSpineBytes;
}

namespace {
QMutex memoryProviderMutex;
std::function<MemorySample()> memorySampleProvider;
} // namespace

bool hasCustomMemorySampleProvider()
{
    QMutexLocker lock(&memoryProviderMutex);
    return bool(memorySampleProvider);
}

void setMemorySampleProvider(std::function<MemorySample()> provider)
{
    QMutexLocker lock(&memoryProviderMutex);
    memorySampleProvider = std::move(provider);
}

MemorySample currentMemorySample()
{
    {
        QMutexLocker lock(&memoryProviderMutex);
        if (memorySampleProvider)
            return memorySampleProvider();
    }
    MemorySample sample;
#ifdef __linux__
    QFile meminfo(QStringLiteral("/proc/meminfo"));
    if (meminfo.open(QIODevice::ReadOnly)) {
        const auto bytes = meminfo.readAll();
        sample.totalKib = totalMemoryKib(bytes);
        sample.availableKib = availableMemoryKib(bytes);
    }
    QFile status(QStringLiteral("/proc/self/status"));
    if (status.open(QIODevice::ReadOnly))
        sample.rssKib = processRssKib(status.readAll());
#endif
    return sample;
}

qint64 documentByteBudget(MemorySample memory)
{
#ifdef __APPLE__
    // macOS has no /proc. Use the existing total-memory fallback on desktop.
    if (memory.totalKib < 0 && !hasCustomMemorySampleProvider()) {
        const auto pages = sysconf(_SC_PHYS_PAGES);
        const auto pageSize = sysconf(_SC_PAGESIZE);
        if (pages > 0 && pageSize > 0)
            memory.totalKib = qint64(pages) * pageSize / 1024;
    }
#endif
    const auto budget = wholeBookMemoryBudget(memory.totalKib, memory.availableKib);
    // Keep an unknown device bounded by the ordinary resource cache. Qt 5
    // and Blaze use signed int lengths. Leave room for a trailing byte.
    if (budget.maxGrowthKib < 0)
        return ResourceCache::budgetBytes;
    // Use one conservative limit from import through layout. In addition
    // to the estimated 5x DOM cost, standalone books retain the source
    // and Markdown can keep generated markup alive while building the DOM.
    const qint64 bytes = budget.maxGrowthKib * 1024 / 7;
    return qMin(bytes, qint64(std::numeric_limits<int>::max() - 1));
}
} // namespace kobalt
