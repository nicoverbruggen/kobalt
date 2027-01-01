#pragma once
#include "opening_result.h"
#include <QByteArray>
#include <QStringList>
#include <QVector>
#include <QIODevice>
#include <QMap>
#include <QSet>

namespace kobalt {
class ZipResourceIndex;

// Lists archive members and checks decoded obfuscated fonts with FreeType.
// Other payloads come from the selected resource adapter.
class Publication
{
public:
    bool zip64() const { return zip64_; }

    bool protectedBook() const { return protected_; }

    static QString packagePath(const QByteArray &container);
    // One named resource with no archive or package document.
    static Publication document(const QString &name, const QByteArray &bytes);
    static QByteArray documentPrefix(const QString &name);
    static Publication chapters(QMap<QString, qint64> sizes, QByteArray fingerprint);

    bool inspect(const QByteArray &source, QString *error, OpeningResult *result = nullptr);
    bool inspect(QIODevice &source, QString *error, OpeningResult *result = nullptr,
                 ZipResourceIndex *index = nullptr);

    const QMap<QString, qint64> &sizes() const { return sizes_; }

    const QStringList &names() const { return names_; }

    const QSet<QString> &skippedFonts() const { return skippedFonts_; }

    // For built-in documents, SHA-256 of the format and normalized bytes. For archives, SHA-256
    // of the file length, the ZIP directory and its end record. The
    // directory holds each member's CRC-32 and sizes, so an edit to any member
    // changes it without reading the whole book.
    const QByteArray &fingerprint() const { return fingerprint_; }

    bool append(const QString &name, const QByteArray &data, QString *error);
    QByteArray finish(QString *error);
    static constexpr int maxBytes = 64 * 1024 * 1024;
    static constexpr int maxResource = 16 * 1024 * 1024;

private:
    bool protected_ = false, zip64_ = false;
    QStringList names_;
    QMap<QString, qint64> sizes_;
    QSet<QString> skippedFonts_;
    QByteArray archive_, directory_, fingerprint_;
    int received_ = 0;
};
} // namespace kobalt
