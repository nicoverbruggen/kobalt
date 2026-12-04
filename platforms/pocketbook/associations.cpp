#include "associations.h"
#include "support/main_thread.h"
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
        lines = readFile(path).split('\n');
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
        return epub >= 0 && epub3 >= 0;
    }
};
} // namespace

bool defaultForEpub(const QString &extensionsPath)
{
    Handlers handlers;
    if (!handlers.load(extensionsPath))
        return false;
    for (int i : { handlers.epub, handlers.epub3 }) {
        if (handlers.lines[i].split(':')[3].split(',').first() != "kobalt.app")
            return false;
    }
    return true;
}

bool setDefaultForEpub(const QString &extensionsPath, const QString &recordPath, bool enabled)
{
    mainthread::blocking("PocketBook EPUB associations");
    Handlers handlers;
    const auto original = QJsonDocument::fromJson(readFile(recordPath)).object();
    if (original.value("schema").toInt() != 1 || original.value("phase") != "installed"
        || !handlers.load(extensionsPath))
        return false;
    auto previous = original.value("previous").toObject();
    for (int i : { handlers.epub, handlers.epub3 }) {
        auto fields = handlers.lines[i].split(':');
        auto readers = fields[3].split(',');
        const auto ext = QString::fromLatin1(fields[0]);
        const auto saved = previous.value(ext).toString().toUtf8();
        if (saved.isEmpty() || saved == "kobalt.app" || readers.contains(QByteArray()))
            return false;
        const bool current = readers.first() == "kobalt.app";
        readers.removeAll("kobalt.app");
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
        if (!replaceFile(recordPath, QJsonDocument(updated).toJson()))
            return false;
    }
    return replaceFile(extensionsPath, handlers.lines.join('\n'));
}
} // namespace kobalt::pocketbook
