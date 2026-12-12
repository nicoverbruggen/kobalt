#pragma once
#include <QString>

namespace kobalt {
// The newest reports that installCrashReports keeps.
inline constexpr int crashReportLimit = 20;
// Installs handlers for fatal signals in the whole process. Each crash writes
// one report to directory. The previous handlers still run afterwards, so the
// host keeps its own crash handling. When mount is not empty, a report is
// written only while that path is a mount point. A crash while the storage is
// exported over USB then cannot write to the root file system. Call once, on
// the main thread. Only that thread gets an alternate signal stack, so a stack
// overflow in another thread is not reported.
void installCrashReports(const QString &directory, const QString &mount = {});

// The newest firmware crash log copies that collectFirmwareCrashLogs keeps,
// and the most it copies of each log.
inline constexpr int firmwareCrashLogLimit = 20;
inline constexpr qint64 firmwareCrashLogBytes = 1024 * 1024;
// Kobo's crash dumper, hindenburg, writes stack_NN.log after each Nickel
// crash, and after each freeze that the sickel watchdog ends: in .kobo on
// firmware 4, in .kobo/logs/stacks on firmware 6. A log can hold up to 2000
// syslog lines, so it can name files and networks. Nickel
// deletes these logs when it uploads its analytics. Copies each one from
// source into directory as firmware-<modified time>-<name>, so it sorts next
// to Kobalt's report of the same crash, and keeps the newest copies. The
// originals stay for Nickel. Writes storage: call it while no screen takes
// input, such as during startup.
void collectFirmwareCrashLogs(const QString &source, const QString &directory);
} // namespace kobalt
