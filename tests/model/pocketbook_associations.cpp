#include "platforms/pocketbook/associations.h"
#include <QFile>
#include <QTemporaryDir>

using namespace kobalt::pocketbook;

static void put(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        qFatal("Could not write fixture");
}

static QByteArray get(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Could not read fixture");
    return file.readAll();
}

// Restore both EPUB defaults and preserve changes made in PocketBook.
int main()
{
    QTemporaryDir directory;
    if (!directory.isValid())
        qFatal("Could not create fixture directory");
    const auto cfg = directory.filePath("extensions.cfg");
    const auto record = directory.filePath("associations.json");
    const QByteArray installed = "epub:@EPUB:1:kobalt.app,koreader.app,stock.app:ICON\r\n"
                                 "pdf:@PDF:1:pdf.app:ICON\r\n"
                                 "epub3:@EPUB:1:kobalt.app,other.app:ICON\r\n";
    const QByteArray restored = "epub:@EPUB:1:koreader.app,stock.app,kobalt.app:ICON\r\n"
                                "pdf:@PDF:1:pdf.app:ICON\r\n"
                                "epub3:@EPUB:1:other.app,kobalt.app:ICON\r\n";
    put(cfg, installed);
    put(record,
        R"({"schema":1,"phase":"installed","previous":{"epub":"koreader.app","epub3":"other.app"}})");
    if (!defaultForEpub(cfg) || !setDefaultForEpub(cfg, record, false) || defaultForEpub(cfg)
        || get(cfg) != restored)
        qFatal("Disabling must restore each original default and leave Kobalt in Open with");
    auto newChoice = restored;
    newChoice.replace("koreader.app,stock.app", "stock.app,koreader.app");
    put(cfg, newChoice);
    if (!setDefaultForEpub(cfg, record, true) || !setDefaultForEpub(cfg, record, false)
        || get(cfg) != newChoice)
        qFatal("Enabling must remember a default changed in the meantime");
    const auto duplicate = installed + installed;
    put(cfg, duplicate);
    if (setDefaultForEpub(cfg, record, true) || get(cfg) != duplicate)
        qFatal("Duplicate rows must leave the firmware configuration intact");
}
