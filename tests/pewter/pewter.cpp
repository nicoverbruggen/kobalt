// Pewter's test interface: the database, the options, the call log and the
// checks. The fake Nickel classes are in nickel.h.
#include "nickel.h"
#include "database_formats.h"
#include <QCoreApplication>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStringList>
#include <QThread>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace pewter {
namespace {
const auto nickelConnection = QStringLiteral("pewter-nickel");
const auto testConnection = QStringLiteral("pewter-test");

struct State
{
    Options options;
    QList<Call> calls;
    QString databasePath;
    bool transaction = false;
};

State &state()
{
    static State value;
    return value;
}

[[noreturn]] void fail(const char *message, const QSqlError &error = {})
{
    std::fprintf(stderr, "FAIL pewter: %s %s\n", message, qPrintable(error.text()));
    std::fflush(stderr);
    std::_Exit(1);
}

} // namespace

void record(const char *name, QVariantMap arguments)
{
    Call call;
    call.name = name;
    call.arguments = std::move(arguments);
    call.mainThread = QCoreApplication::instance()
            && QThread::currentThread() == QCoreApplication::instance()->thread();
    call.inTransaction = state().transaction;
    state().calls.append(call);
}

QSqlDatabase nickelDatabase()
{
    return QSqlDatabase::database(nickelConnection, false);
}

QVariantMap loadContent(const QSqlDatabase &db, const QString &id)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT * FROM content WHERE ContentID = ?"));
    query.addBindValue(id);
    if (!query.exec())
        fail("cannot read content", query.lastError());
    QVariantMap result;
    if (query.next()) {
        const auto record = query.record();
        for (int i = 0; i < record.count(); ++i)
            result.insert(record.fieldName(i), query.value(i));
    }
    return result;
}

bool transactionOpen()
{
    return state().transaction;
}

void setTransactionOpen(bool open)
{
    state().transaction = open;
}

void start(const QString &directory)
{
    for (const auto &name : { nickelConnection, testConnection }) {
        if (QSqlDatabase::contains(name)) {
            QSqlDatabase::database(name, false).close();
            QSqlDatabase::removeDatabase(name);
        }
    }
    auto &s = state();
    s = State();
    s.databasePath = directory + QStringLiteral("/KoboReader.sqlite");
    auto nickel = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), nickelConnection);
    nickel.setDatabaseName(s.databasePath);
    if (!nickel.open())
        fail("cannot create KoboReader.sqlite", nickel.lastError());
    QString error;
    if (!formats::createDatabase(nickel, formats::nativeFormat(), &error))
        fail("cannot create the schema", QSqlError(error, QString()));
    auto test = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), testConnection);
    test.setDatabaseName(s.databasePath);
    if (!test.open())
        fail("cannot open the test connection", test.lastError());
}

Options &options()
{
    return state().options;
}

const QList<Call> &calls()
{
    return state().calls;
}

QList<QByteArray> callNames()
{
    QList<QByteArray> names;
    for (const auto &call : state().calls)
        names.append(call.name);
    return names;
}

const Call *find(const QByteArray &name)
{
    for (const auto &call : state().calls)
        if (call.name == name)
            return &call;
    return nullptr;
}

void clearCalls()
{
    state().calls.clear();
}

QSqlDatabase database()
{
    return QSqlDatabase::database(testConnection, false);
}

void addContent(const QVariantMap &columns)
{
    QString error;
    if (!formats::addContent(database(), columns, &error))
        fail("cannot add content", QSqlError(error, QString()));
}

QVariantMap row(const QString &contentId)
{
    return loadContent(database(), contentId);
}

void requireAt(bool condition, const char *message, const char *file, int line)
{
    if (condition)
        return;
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, message);
    std::fflush(stderr);
    std::_Exit(1);
}

void requireSameAt(const QVariant &actual, const QVariant &expected, const char *message,
                   const char *file, int line)
{
    if (actual == expected)
        return;
    std::fprintf(stderr, "  actual: %s\n  expected: %s\n", qPrintable(actual.toString()),
                 qPrintable(expected.toString()));
    requireAt(false, message, file, line);
}

void requireNamesAt(const QList<QByteArray> &actual, const QList<QByteArray> &expected,
                    const char *message, const char *file, int line)
{
    if (actual == expected)
        return;
    for (const auto &name : actual)
        std::fprintf(stderr, "  called: %s\n", name.constData());
    requireAt(false, message, file, line);
}
} // namespace pewter
