#include "font_metadata.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QSaveFile>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 4 || args.size() % 2 != 0)
        qFatal("Supply an output path and digest/path pairs for the staged fonts");

    QMap<QString, QByteArray> digests;
    for (int i = 2; i < args.size(); i += 2) {
        const auto &path = args[i + 1];
        QFile font(path);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!font.open(QIODevice::ReadOnly) || !hash.addData(&font))
            qFatal("Cannot read %s", qPrintable(path));
        const auto digest = hash.result().toHex();
        if (digest != args[i].toLatin1())
            qFatal("Staged font does not match the manifest: %s", qPrintable(path));
        digests.insert(path, digest);
    }

    const auto data = kobalt::bundledFontTable(digests);
    QFile existing(args[1]);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == data)
        return 0;
    QSaveFile file(args[1]);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        qFatal("Cannot write %s", qPrintable(file.fileName()));
}
