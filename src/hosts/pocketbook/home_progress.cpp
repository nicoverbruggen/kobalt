#include "home_progress.h"
#include "library/book_metadata.h"
#include "publication/zip_directory.h"
#include "storage/preview_store.h"
#include "storage/reader_storage.h"
#include "support/main_thread.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>
#include <fcntl.h>
#include <unistd.h>

namespace kobalt::pocketbook {
namespace {
QByteArray recentCoverKey(const QString &path, qint64 size, qint64 modified)
{
    return QByteArray::number(size) + ':' + QByteArray::number(modified) + ':' + path.toUtf8();
}

// PocketBook mirrors each storage volume under "cover_chache/<storageid>".
QString firmwareCover(const QString &internal, qint64 volume, const QString &relative)
{
    return internal + "/system/cover_chache/" + QString::number(volume) + relative + ".png";
}

QImage recentCover(const library::Book &book, const QString &cache)
{
    auto cover = library::readShelfCover(book.cover);
    if (!cover.isNull())
        return cover;

    // Match the Library's file checks so a cache hit never needs to open the book.
    const auto key = recentCoverKey(book.key, book.size, book.modified);
    cover = storage::readPreview(cache, key);
    if (!cover.isNull())
        return cover;

    QFile file(book.key);
    if (file.open(QIODevice::ReadOnly)) {
        cover = library::readBookMetadata(file, book.key).cover;
        if (!cover.isNull())
            storage::writePreview(cache, key, cover, storage::PreviewStore::storageLimit);
    }
    return cover;
}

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

void HomeProgress::addTransferCaches(library::TransferCatalog &index, const QString &database,
                                     const QString &directory, const QString &internal)
{
    index.lookup = [database, internal, connection = std::shared_ptr<Connection>()](
                           const QString &path, library::TransferCatalog::Entry &book) mutable {
        if (!path.startsWith(internal + '/'))
            return;
        if (!connection)
            connection = std::make_shared<Connection>(database, false);
        if (!connection->db.isOpen())
            return;
        QSqlQuery query(connection->db);
        if (!query.prepare("SELECT b.title,f.storageid,b.hidden FROM files f "
                           "JOIN folders d ON d.id=f.folder_id AND d.storageid=f.storageid "
                           "JOIN books_impl b ON b.id=f.book_id WHERE d.name=? AND f.filename=?"))
            return;
        const QFileInfo file(path);
        query.addBindValue(file.absolutePath());
        query.addBindValue(file.fileName());
        if (!query.exec() || !query.next())
            return;
        if (query.value(2).toBool()) {
            book.hidden = true;
            return;
        }
        if (book.title.isEmpty())
            book.title = query.value(0).toString().trimmed();
        if (book.cover.isEmpty())
            book.cover =
                    firmwareCover(internal, query.value(1).toLongLong(), path.mid(internal.size()));
    };
    const auto cache = storage::Paths{ directory }.previews() + "/recent-covers";
    index.cachedCover = [cache](const QString &path, qint64 size, qint64 modified) {
        // recentCover() would open the publication on a miss.
        return storage::readPreview(cache, recentCoverKey(path, size, modified));
    };
}

bool HomeProgress::supportsFileName(const QString &name)
{
    return !name.startsWith('.') && !name.contains('/')
            && (name.endsWith(".epub", Qt::CaseInsensitive)
                || name.endsWith(".epub3", Qt::CaseInsensitive));
}

HomeProgress::HomeProgress(QString database, QString book, QString profile)
    : database(std::move(database)), book(std::move(book)), profile(std::move(profile))
{
}

// Home reads the progress row before the reader opens the book. Keep the FAT
// inode alive across that gap and while a proposed resume shares the snapshot.
struct HomeProgress::Source
{
    explicit Source(QFile &source) : descriptor(::fcntl(source.handle(), F_DUPFD_CLOEXEC, 3)) { }

    ~Source()
    {
        if (descriptor >= 0)
            ::close(descriptor);
    }
    Q_DISABLE_COPY(Source)
    const int descriptor;
    zip::FileIdentity identity{};
};

bool HomeProgress::capture()
{
    baseline.clear();
    file.reset();
    mainthread::blocking("PocketBook library progress read");
    QFile source(book);
    if (!source.open(QIODevice::ReadOnly))
        return false;
    auto captured = std::make_shared<Source>(source);
    if (captured->descriptor < 0 || !zip::identity(source, captured->identity))
        return false;
    file = std::move(captured);
    if (!supportsFileName(QFileInfo(book).fileName()))
        return false;
    Connection connection(database, false);
    baseline = connection.db.isOpen() ? read(connection.db, book, profile) : QVariantList{};
    return !baseline.isEmpty();
}

bool HomeProgress::sameFile() const
{
    QFile source(book);
    zip::FileIdentity current{};
    return file && source.open(QIODevice::ReadOnly) && zip::identity(source, current)
            && current == file->identity;
}

HomeProgress::Resume HomeProgress::checkResume(const QString &currentProfile)
{
    mainthread::blocking("PocketBook resume check");
    if (profile != currentProfile || !sameFile())
        return {};
    if (!supportsFileName(QFileInfo(book).fileName()))
        return { true, {} };
    Connection connection(database, false);
    if (!connection.db.isOpen())
        return {};
    const auto row = read(connection.db, book, profile);
    if (row == baseline)
        return { true, {} };
    if (row.isEmpty() || baseline.isEmpty())
        return {};
    // Tapping the cover advances opentime before the firmware activates us.
    // Accept only that change and keep the full row for the next guarded save.
    if (row.last().toLongLong() > baseline.last().toLongLong()) {
        auto tapped = baseline;
        tapped.last() = row.last();
        if (row == tapped) {
            baseline = row;
            return { true, {} };
        }
    }
    // A rescan, finish or reset needs the normal opening rules. Never infer
    // a passage from a firmware page number or the direction of a timestamp.
    if (row[0] != baseline[0] || row[1] != baseline[1] || row[7].toBool()
        || row[3].toString().isEmpty() || row[3] == baseline[3])
        return {};
    auto moved = std::make_shared<HomeProgress>(*this);
    moved->baseline = row;
    return { true, moved };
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
    if (baseline.isEmpty() || pages <= 0 || page < 0 || page >= pages || !sameFile())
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
    if (!write.exec())
        return false;
    // Read back the stored types and defaults under the same lock. A first
    // insert also changes the joined book ID from NULL to the firmware ID.
    const auto committed = read(db, book, profile);
    if (committed.isEmpty() || !db.commit())
        return false;
    baseline = committed;
    return true;
}

library::Store::RecentSource HomeProgress::recentSource(const QString &directory,
                                                        const QString &internal,
                                                        const QString &card) const
{
    // Keep these per-profile and separate from the Kobalt Library. Removing an
    // opening must never change the reading position or ordering on Home.
    const auto name = QStringLiteral("pocketbook-recent-books:") + profile;
    constexpr int limit = 256 * 1024;
    const auto readState = [directory, name](QJsonObject &state) {
        const auto result = storage::readRecord(directory, name, {}, limit);
        if (result.status != storage::ReadStatus::Ok
            && result.status != storage::ReadStatus::Missing)
            return false;
        state = result.object;
        return !state.contains("dismissed") || state.value("dismissed").isObject();
    };
    const auto saveState = [directory, name](QJsonObject state, const QJsonObject &hidden) {
        state.insert("schema", 1);
        state.insert("dismissed", hidden);
        if (!storage::writeRecord(directory, name, {}, state, limit))
            qWarning("Could not save PocketBook Recent books removal");
    };
    library::Store::RecentSource source;
    source.dismiss = [=](const library::Book &removed) {
        QJsonObject state;
        if (!readState(state))
            return;
        auto hidden = state.value("dismissed").toObject();
        hidden.insert(removed.key, QString::number(removed.opened));
        saveState(state, hidden);
    };
    source.load = [=, path = database, user = profile](
                          library::Index &index, const QString &current, const QString &target,
                          int capacity, const std::atomic_bool &cancelled) {
        mainthread::blocking("PocketBook recent books");
        library::Store::CheckedBooks books;
        QJsonObject state;
        if (!readState(state))
            return books;
        auto hidden = state.value("dismissed").toObject();
        const int before = hidden.size();
        Connection connection(path, false);
        if (!connection.db.isOpen())
            return books;
        QSqlQuery query(connection.db);
        query.setForwardOnly(true);
        QString sql = QStringLiteral(
                "SELECT d.name,f.filename,s.opentime,b.title,f.storageid,s.bookid FROM books_settings s "
                "JOIN profiles p ON p.id=s.profileid JOIN books_impl b ON b.id=s.bookid "
                "JOIN files f ON f.book_id=s.bookid "
                "JOIN folders d ON d.id=f.folder_id AND d.storageid=f.storageid "
                "WHERE p.name=? AND s.opentime>0 AND b.hidden=0 ");
        if (target.isEmpty())
            sql += QStringLiteral("ORDER BY s.opentime DESC,s.bookid DESC,f.id");
        else
            sql += QStringLiteral("AND d.name=? AND f.filename=?");
        if (!query.prepare(sql))
            return books;
        query.addBindValue(user);
        if (!target.isEmpty()) {
            const QFileInfo file(target);
            query.addBindValue(file.absolutePath());
            query.addBindValue(file.fileName());
        }
        if (!query.exec())
            return books;
        QSet<qint64> seen;
        while (!cancelled && books.size() < capacity && query.next()) {
            const auto folder = query.value(0).toString();
            const auto file = query.value(1).toString();
            const auto id = query.value(5).toLongLong();
            if (seen.contains(id) || !supportsFileName(file))
                continue;
            const auto key = QDir(folder).filePath(file);
            const auto stamp = query.value(2).toLongLong();
            if (key == current || key != QDir::cleanPath(key)
                || (!key.startsWith(internal + '/') && !key.startsWith(card + '/'))
                || hidden.value(key).toString() == QString::number(stamp))
                continue;
            const QFileInfo info(key);
            if (!info.isFile() || !info.isReadable() || info.isSymLink())
                continue;
            hidden.remove(key);
            library::Book entry;
            entry.key = key;
            entry.name = file;
            entry.size = info.size();
            entry.modified = info.lastModified().toMSecsSinceEpoch();
            entry.title = query.value(3).toString().trimmed();
            entry.opened = stamp;
            const auto &root = key.startsWith(card + '/') ? card : internal;
            entry.cover =
                    firmwareCover(internal, query.value(4).toLongLong(), key.mid(root.size()));
            index.books.insert(key, entry);
            books.append(qMakePair(key, QImage()));
            seen.insert(id);
        }
        query.finish();
        if (hidden.size() != before)
            saveState(state, hidden);
        // Keep image decoding outside the firmware database read transaction.
        if (target.isEmpty()) {
            const auto cache = storage::Paths{ directory }.previews() + "/recent-covers";
            for (auto &row : books) {
                if (cancelled)
                    break;
                row.second = recentCover(*index.books.constFind(row.first), cache);
            }
        }
        return books;
    };
    return source;
}
} // namespace kobalt::pocketbook
