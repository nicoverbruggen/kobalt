#pragma once
#include "book_protection.h"
#include <QThread>

namespace kobalt::nickel {
// Keep each read-only connection on its worker thread.
class NickelDatabase
{
public:
    NickelDatabase()
        : name(QStringLiteral("kobalt-library-%1").arg(quintptr(QThread::currentThreadId()), 0, 16))
    {
        auto database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        database.setDatabaseName(QStringLiteral("/mnt/onboard/.kobo/KoboReader.sqlite"));
        database.setConnectOptions(
                QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=100"));
        database.open();
    }

    ~NickelDatabase() { QSqlDatabase::removeDatabase(name); }

    QSqlDatabase connection() const { return QSqlDatabase::database(name, false); }

    BookProtection protection(const QString &identity)
    {
        return bookProtection(connection(), identity, schema);
    }

private:
    QString name;
    BookProtectionSchema schema;
};
} // namespace kobalt::nickel
