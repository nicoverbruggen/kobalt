#include "associations.h"
#include "support/main_thread.h"
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace kobalt::pocketbook {
namespace {
bool replaceFile(const QString &path, const QByteArray &contents)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size()
            && file.commit();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// InkView reads 127 bytes at a time and splits at the first four colons.
// The icon can spill into another read. Moving a chunk with four more
// colons could change which other file types the firmware recognizes.
bool editableEntry(QByteArrayView line)
{
    constexpr int chunk = 127;
    return line.left(chunk).count(':') >= 4
            && (line.size() <= chunk || line.sliced(chunk).count(':') < 4) && !line.contains('\0');
}

// InkView returns the program field verbatim. Finish must still rewrite
// a padded name or a leading comma before reporting Kobalt as the default.
bool kobaltFirst(const QByteArray &field)
{
    return field == "kobalt.app" || field.startsWith("kobalt.app,");
}

QList<QByteArray> programs(const QByteArray &field)
{
    auto readers = field.split(',');
    for (auto &reader : readers)
        reader = reader.trimmed();
    readers.removeAll(QByteArray());
    return readers;
}

struct Handlers
{
    QList<QByteArray> lines;
    int epub = -1;
    int epub3 = -1;

    bool load(const QString &path)
    {
        epub = epub3 = -1;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        lines = file.readAll().split('\n');
        if (file.error() != QFile::NoError)
            return false;
        for (int i = 0; i < lines.size(); ++i) {
            const auto &line = lines[i];
            const auto extension = line.left(line.indexOf(':')).toLower();
            if (extension != "epub" && extension != "epub3")
                continue;
            int &index = extension == "epub" ? epub : epub3;
            if (index >= 0 || !editableEntry(line))
                return false;
            const auto fields = line.split(':');
            if (fields[2].toInt() != 1 || programs(fields[3]).isEmpty())
                return false;
            index = i;
        }
        return true;
    }
};
} // namespace

QString associationRecord()
{
    const QString installed =
            QStringLiteral("/mnt/ext1/applications/kobalt/installation/associations.json");
    // A website installation owns its file manifest and backups. A manual
    // installation needs only the previous EPUB readers.
    return QFileInfo::exists(installed)
            ? installed
            : QStringLiteral("/mnt/ext1/applications/kobalt/installation/reader-associations.json");
}

bool hasPriorProfile(const QString &profile)
{
    return QFileInfo::exists(profile + "/config") || QFileInfo::exists(profile + "/.reader-build")
            || QFileInfo::exists(profile + "/diagnostics");
}

bool takeIntegrationOffer(const QString &profile, bool firstLauncherStart,
                          const QString &extensionsPath, const QString &recordPath,
                          const QString &firmwarePath)
{
    // Count direct book opens too. Consume the offer before showing any UI,
    // including when the user dismisses it without saving either preference.
    QFile marker(profile + "/.launcher-started");
    if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    return firstLauncherStart && !QFileInfo::exists(recordPath)
            && !defaultForEpub(extensionsPath, firmwarePath);
}

bool defaultForEpub(const QString &extensionsPath, const QString &firmwarePath)
{
    Handlers handlers;
    if (!handlers.load(extensionsPath) || handlers.epub < 0)
        return false;
    if (!kobaltFirst(handlers.lines[handlers.epub].split(':')[3]))
        return false;
    if (handlers.epub3 < 0 && (!handlers.load(firmwarePath) || handlers.epub3 < 0))
        return true;
    return kobaltFirst(handlers.lines[handlers.epub3].split(':')[3]);
}

bool setDefaultForEpub(const QString &extensionsPath, const QString &recordPath, bool enabled,
                       const QString &firmwarePath)
{
    mainthread::blocking("PocketBook EPUB associations");
    Handlers handlers;
    if (QFileInfo::exists(extensionsPath) && !handlers.load(extensionsPath))
        return false;
    Handlers firmware;
    if (enabled && (handlers.epub < 0 || handlers.epub3 < 0) && firmware.load(firmwarePath)) {
        // User overrides can contain just one format. Copy only missing EPUB rows.
        for (auto pair : { qMakePair(&handlers.epub, firmware.epub),
                           qMakePair(&handlers.epub3, firmware.epub3) }) {
            if (*pair.first >= 0 || pair.second < 0)
                continue;
            if (!handlers.lines.isEmpty() && handlers.lines.last().isEmpty())
                handlers.lines.removeLast();
            *pair.first = handlers.lines.size();
            handlers.lines.append(firmware.lines[pair.second]);
            handlers.lines.append(QByteArray());
        }
    }
    // Some devices use the EPUB entry for both EPUB versions.
    if (handlers.epub < 0)
        return false;
    const bool registered = QFileInfo::exists(recordPath);
    auto original = QJsonDocument::fromJson(readFile(recordPath)).object();
    if (registered
        && (original.value("schema").toInt() != 1 || original.value("phase") != "installed"
            || !original.value("previous").isObject()))
        return false;
    if (!registered)
        original = { { "schema", 1 }, { "phase", "installed" } };
    auto previous = original.value("previous").toObject();
    for (int i : { handlers.epub, handlers.epub3 }) {
        if (i < 0)
            continue;
        auto fields = handlers.lines[i].split(':');
        auto readers = programs(fields[3]);
        const auto ext = QString::fromLatin1(fields[0].toLower());
        auto saved = previous.value(ext).toString().toUtf8().trimmed();
        const bool current = kobaltFirst(fields[3]);
        readers.removeAll("kobalt.app");
        if (readers.isEmpty()) {
            // A manually copied override may list only Kobalt.
            if (!firmware.load(firmwarePath))
                return false;
            const int index = ext == "epub" ? firmware.epub : firmware.epub3;
            if (index < 0)
                return false;
            readers = programs(firmware.lines[index].split(':')[3]);
            readers.removeAll("kobalt.app");
            if (readers.isEmpty())
                return false;
        }
        if (previous.contains(ext) && saved.isEmpty())
            return false;
        if (!previous.contains(ext) || (enabled && !current)) {
            saved = readers.first();
            previous.insert(ext, QString::fromUtf8(saved));
        }
        if (saved == "kobalt.app")
            return false;
        if (enabled) {
            readers.prepend("kobalt.app");
        } else {
            if (current) {
                if (!readers.contains(saved))
                    return false;
                readers.removeAll(saved);
                readers.prepend(saved);
            }
            readers.append("kobalt.app");
        }
        // Leave the entire icon suffix intact. Adding a newline here can
        // activate a previously ignored reader for a different file type.
        fields[3] = readers.join(',');
        handlers.lines[i] = fields.join(':');
        if (!editableEntry(handlers.lines[i]))
            return false;
    }
    if (previous != original.value("previous").toObject()) {
        auto updated = original;
        updated.insert("previous", previous);
        if (!QDir().mkpath(QFileInfo(recordPath).absolutePath())
            || !replaceFile(recordPath, QJsonDocument(updated).toJson()))
            return false;
    }
    return replaceFile(extensionsPath, handlers.lines.join('\n'));
}

IntegrationResult selectIntegration(IntegrationChoices before, IntegrationChoices after,
                                    const std::function<bool(bool)> &saveLibrary,
                                    const QString &extensionsPath, const QString &recordPath,
                                    const QString &firmwarePath)
{
    const bool libraryChanged = before.showLibrary != after.showLibrary;
    if (libraryChanged && !saveLibrary(after.showLibrary))
        return IntegrationResult::PreferencesError;
    // A Library-only change must leave even a partial EPUB association alone.
    if (before.automatic == after.automatic
        || setDefaultForEpub(extensionsPath, recordPath, after.automatic, firmwarePath))
        return IntegrationResult::Saved;
    if (libraryChanged && !saveLibrary(before.showLibrary))
        return IntegrationResult::RestoreError;
    return IntegrationResult::AssociationError;
}
} // namespace kobalt::pocketbook
