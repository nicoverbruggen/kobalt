#include "home_progress.h"
#include "support/main_thread.h"
#include <QDateTime>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>

namespace kobalt::pocketbook {
namespace {
class Connection
{
public:
    Connection(const QString &path, bool write)
        : name(QUuid::createUuid().toString()), db(QSqlDatabase::addDatabase("QSQLITE", name))
    {
        const auto uri = QUrl::fromLocalFile(path).toEncoded();
        db.setDatabaseName(QString::fromLatin1(uri + (write ? "?mode=rw" : "?mode=ro")));
        db.setConnectOptions("QSQLITE_OPEN_URI;QSQLITE_BUSY_TIMEOUT=750");
        db.open();
    }

    ~Connection()
    {
        db = {};
        QSqlDatabase::removeDatabase(name);
    }

    QString name;
    QSqlDatabase db;
};

// Resolve both foreign keys again at save time. Firmware may have rescanned a
// book, switched profiles or updated its position since the opening.
QVariantList read(QSqlDatabase &db, const QString &book, const QString &profile)
{
    QSqlQuery query(db);
    if (!query.prepare("SELECT f.book_id,p.id,s.bookid,s.position,s.position_ts,s.cpage,s.npage,"
                       "s.completed,s.completed_ts,s.opentime FROM files f "
                       "JOIN folders d ON d.id=f.folder_id AND d.storageid=f.storageid "
                       "JOIN profiles p ON p.name=? "
                       "LEFT JOIN books_settings s ON s.bookid=f.book_id AND s.profileid=p.id "
                       "WHERE d.name=? AND f.filename=?"))
        return {};
    const QFileInfo file(book);
    query.addBindValue(profile);
    query.addBindValue(file.absolutePath());
    query.addBindValue(file.fileName());
    if (!query.exec() || !query.next())
        return {};
    QVariantList result;
    for (int i = 0; i < 10; ++i)
        result.append(query.value(i));
    return query.next() ? QVariantList{} : result;
}
} // namespace

HomeProgress::HomeProgress(QString database, QString book, QString profile)
    : database(std::move(database)), book(std::move(book)), profile(std::move(profile))
{
}

bool HomeProgress::capture()
{
    mainthread::blocking("PocketBook library progress read");
    Connection connection(database, false);
    baseline = connection.db.isOpen() ? read(connection.db, book, profile) : QVariantList{};
    return !baseline.isEmpty();
}

ReadingProgress HomeProgress::observed() const
{
    if (baseline.isEmpty())
        return {};
    return { profile + QLatin1Char('/') + book, baseline[3].toString(), baseline[4].toLongLong(),
             baseline[7].toBool() ? 2 : 1, true };
}

bool HomeProgress::save(int page, int pages, bool finished, const QString &position)
{
    mainthread::blocking("PocketBook library progress write");
    if (baseline.isEmpty() || pages <= 0 || page < 0 || page >= pages)
        return false;
    Connection connection(database, true);
    auto &db = connection.db;
    QSqlQuery write(db);
    if (!db.isOpen() || !write.exec("BEGIN IMMEDIATE") || read(db, book, profile) != baseline)
        return false;
    // Keep an unmappable PBReader position untouched. Home can still display
    // Kobalt's page count and explicit completion state.
    if (!write.prepare(
                "INSERT INTO books_settings (bookid,profileid,cpage,npage,completed,completed_ts,"
                "opentime,position,position_ts) VALUES (?,?,?,?,?,?,?,?,?) "
                "ON CONFLICT(bookid,profileid) DO UPDATE SET cpage=excluded.cpage,"
                "npage=excluded.npage,completed=excluded.completed,completed_ts=excluded.completed_ts,"
                "opentime=excluded.opentime,position=excluded.position,position_ts=excluded.position_ts"))
        return false;
    const auto now = QDateTime::currentSecsSinceEpoch();
    const bool moved = !position.isEmpty() && position != baseline[3].toString();
    const QVariantList values{ baseline[0],
                               baseline[1],
                               page,
                               pages,
                               int(finished),
                               finished != baseline[7].toBool() ? QVariant(now) : baseline[8],
                               now,
                               moved ? QVariant(position) : baseline[3],
                               moved ? QVariant(qMax(now, baseline[4].toLongLong() + 1))
                                     : baseline[4] };
    for (const auto &value : values)
        write.addBindValue(value);
    return write.exec() && db.commit();
}
} // namespace kobalt::pocketbook
