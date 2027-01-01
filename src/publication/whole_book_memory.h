#pragma once
#include <QByteArray>
#include <functional>

namespace kobalt {
// MemTotal from the text of /proc/meminfo, or -1.
qint64 totalMemoryKib(const QByteArray &meminfo);
// MemAvailable (or MemFree plus Inactive(file) on older kernels) from /proc/meminfo, or -1.
qint64 availableMemoryKib(const QByteArray &meminfo);
// VmRSS from /proc/self/status, or -1.
qint64 processRssKib(const QByteArray &status);

// Live memory snapshot used to decide whether a whole-book layout fits.
struct MemorySample
{
    qint64 totalKib = -1;
    qint64 availableKib = -1;
    qint64 rssKib = -1;
};

// Memory limits for a whole-book build on the current device. Negative values
// mean no limit is enforced.
struct WholeBookMemoryBudget
{
    qint64 maxSpineBytes = -1;
    qint64 maxGrowthKib = -1;
    qint64 minAvailableKib = -1;
};

WholeBookMemoryBudget wholeBookMemoryBudget(qint64 totalKib, qint64 availableKib);
bool wholeBookFitsBudget(qint64 spineBytes, const WholeBookMemoryBudget &budget);
MemorySample currentMemorySample();
bool hasCustomMemorySampleProvider();
void setMemorySampleProvider(std::function<MemorySample()> provider);

// Preflight standalone documents before allocating their source buffers.
qint64 documentByteBudget(MemorySample memory = currentMemorySample());
} // namespace kobalt
