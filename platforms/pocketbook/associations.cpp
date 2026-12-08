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
            if (!line.startsWith("epub:") && !line.startsWith("epub3:"))
                continue;
            const auto fields = line.split(':');
            int &index = line.startsWith("epub:") ? epub : epub3;
            if (index >= 0 || fields.size() != 5 || fields[2] != "1" || fields[3].isEmpty())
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

bool defaultForEpub(const QString &extensionsPath, const QString &firmwarePath)
{
    Handlers handlers;
    if (!handlers.load(extensionsPath) || handlers.epub < 0)
        return false;
    if (handlers.lines[handlers.epub].split(':')[3].split(',').first() != "kobalt.app")
        return false;
    if (handlers.epub3 < 0 && (!handlers.load(firmwarePath) || handlers.epub3 < 0))
        return true;
    return handlers.lines[handlers.epub3].split(':')[3].split(',').first() == "kobalt.app";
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
        auto readers = fields[3].split(',');
        const auto ext = QString::fromLatin1(fields[0]);
        auto saved = previous.value(ext).toString().toUtf8();
        if (readers.contains(QByteArray()))
            return false;
        const bool current = readers.first() == "kobalt.app";
        readers.removeAll("kobalt.app");
        if (readers.isEmpty()) {
            // A manually copied override may list only Kobalt.
            if (!firmware.load(firmwarePath))
                return false;
            const int index = ext == "epub" ? firmware.epub : firmware.epub3;
            if (index < 0)
                return false;
            readers = firmware.lines[index].split(':')[3].split(',');
            readers.removeAll("kobalt.app");
            if (readers.isEmpty() || readers.contains(QByteArray()))
                return false;
        }
        if (!registered || (enabled && !current && !previous.contains(ext))) {
            saved = readers.first();
            previous.insert(ext, QString::fromUtf8(saved));
        }
        if (saved.isEmpty() || saved == "kobalt.app")
            return false;
        if (enabled) {
            if (!current)
                previous.insert(ext, QString::fromUtf8(readers.first()));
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
        fields[3] = readers.join(',');
        handlers.lines[i] = fields.join(':');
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

IntegrationResult selectIntegration(bool wasStandalone, bool useStandalone,
                                    const std::function<bool(bool)> &saveMode,
                                    const QString &extensionsPath, const QString &recordPath,
                                    const QString &firmwarePath)
{
    if (wasStandalone != useStandalone && !saveMode(useStandalone))
        return IntegrationResult::PreferencesError;
    if (useStandalone || defaultForEpub(extensionsPath, firmwarePath)
        || setDefaultForEpub(extensionsPath, recordPath, true, firmwarePath))
        return IntegrationResult::Saved;
    if (wasStandalone && !saveMode(true))
        return IntegrationResult::RestoreError;
    return IntegrationResult::AssociationError;
}
} // namespace kobalt::pocketbook
