#pragma once
#include "local_book_path.h"
#include <QCryptographicHash>
#include <QDir>

namespace kobalt::nickel {
// The trial carries no path or passage. Only a matching, freshly preloaded
// book can use it. The normal opening still owns progress reconciliation.
struct UpdateReturn
{
    QString identity, path, account;
    QByteArray fingerprint;

    QString ticket(qint64 time, bool fromLibrary) const
    {
        if (time <= 0 || account.isEmpty() || fingerprint.size() != 64
            || localReaderBookPath(identity) != path || !path.startsWith("/mnt/onboard/")
            || !path.endsWith(".epub", Qt::CaseInsensitive) || QDir::cleanPath(path) != path
            || path.contains(QChar(0)) || account.contains(QChar(0)))
            return {};
        const auto prefix = QByteArray::number(time) + (fromLibrary ? "L" : "N");
        const auto input =
                prefix + account.toUtf8() + '\0' + identity.toUtf8() + '\0' + fingerprint;
        return QString::fromLatin1(
                prefix + QCryptographicHash::hash(input, QCryptographicHash::Sha256).toHex());
    }

    bool matches(const QString &record, qint64 now, bool &fromLibrary) const
    {
        if (record.size() <= 65 || record.size() > 84)
            return false;
        const int flag = record.size() - 65;
        const auto time = record.left(flag).toLongLong();
        if (time <= 0 || now < time || now - time > 10 * 60 * 1000)
            return false;
        const bool library = record.at(flag) == 'L';
        if (record != ticket(time, library))
            return false;
        fromLibrary = library;
        return true;
    }
};
} // namespace kobalt::nickel
