#include "library_index.h"
#include "support/qt_compat.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include <QCryptographicHash>
#include <QFile>
#include <QSet>
#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>

namespace kobalt::library {
namespace {
const QStringList fields{ "key",      "folder",       "name",     "title",    "author", "cover",
                          "series",   "series_index", "size",     "modified", "added",  "opened",
                          "metadata", "percent",      "finished", "mark",     "hidden" };

bool textColumn(int column)
{
    return column <= 6 || column == 15;
}

bool boolColumn(int column)
{
    return column == 14 || column == 16;
}

QJsonObject options(const Settings &settings)
{
    const char *views[] = { "list", "grid", "home" };
    const char *sorts[] = { "opened", "added", "title", "author", "series" };
    const char *covers[] = { "small", "medium", "large" };
    QJsonObject result;
    result["view"] = QLatin1String(views[int(settings.view)]);
    result["sort"] = QLatin1String(sorts[int(settings.sort)]);
    result["cover_size"] = QLatin1String(covers[int(settings.coverSize)]);
    result["hide_finished"] = settings.hideFinished;
    result["check_at_start"] = settings.checkAtStart;
    return result;
}

Settings parseSettings(const QJsonObject &object)
{
    Settings result;
    const auto view = object.value("view").toString();
    if (view == "list")
        result.view = View::List;
    else if (view == "home")
        result.view = View::Home;
    const auto sort = object.value("sort").toString();
    const QStringList sorts{ "opened", "added", "title", "author", "series" };
    if (sorts.contains(sort))
        result.sort = Sort(sorts.indexOf(sort));
    const auto cover = object.value("cover_size").toString();
    if (cover == "small")
        result.coverSize = CoverSize::Small;
    else if (cover == "large")
        result.coverSize = CoverSize::Large;
    result.hideFinished = object.value("hide_finished").toBool(false);
    result.checkAtStart = object.value("check_at_start").toBool(true);
    return result;
}

bool saveFolders(QSqlDatabase &db, const QVector<Folder> &folders)
{
    QSqlQuery query(db);
    if (!query.exec("SELECT CAST(key AS BLOB),CAST(label AS BLOB),ordinal FROM library_folders"))
        return false;
    QHash<QByteArray, QPair<QByteArray, qint64>> stored;
    while (query.next())
        stored.insert(query.value(0).toByteArray(),
                      qMakePair(query.value(1).toByteArray(), query.value(2).toLongLong()));
    if (query.lastError().isValid())
        return false;
    query.finish();
    for (int i = 0; i < folders.size(); ++i) {
        const auto key = folders[i].key.toUtf8();
        const auto label = folders[i].label.isEmpty() ? QByteArray("") : folders[i].label.toUtf8();
        auto found = stored.find(key);
        if (found != stored.end()) {
            const bool unchanged = found->first == label && found->second == i;
            stored.erase(found);
            if (unchanged)
                continue;
            if (!query.prepare(
                        "UPDATE library_folders SET label=CAST(? AS TEXT),ordinal=? WHERE key=CAST(? AS TEXT)"))
                return false;
        } else if (
                !query.prepare(
                        "INSERT INTO library_folders(label,ordinal,key) VALUES(CAST(? AS TEXT),?,CAST(? AS TEXT))"))
            return false;
        query.addBindValue(label);
        query.addBindValue(i);
        query.addBindValue(key);
        if (!query.exec())
            return false;
    }
    if (!stored.isEmpty()
        && !query.prepare("DELETE FROM library_folders WHERE key=CAST(? AS TEXT)"))
        return false;
    for (auto it = stored.constBegin(); it != stored.constEnd(); ++it) {
        query.bindValue(0, it.key());
        if (!query.exec())
            return false;
    }
    return true;
}

bool saveBooks(QSqlDatabase &db, const QMap<QString, Book> &books, const QList<QByteArray> &removed)
{
    QSqlQuery query(db);
    if (!removed.isEmpty() && !query.prepare("DELETE FROM library_books WHERE key=CAST(? AS TEXT)"))
        return false;
    for (const auto &key : removed) {
        query.bindValue(0, key);
        if (!query.exec())
            return false;
    }
    if (books.isEmpty())
        return true;
    QStringList columns, placeholders, matches;
    for (int i = 0; i < fields.size(); ++i) {
        columns.append(fields[i]);
        placeholders.append(textColumn(i) ? "CAST(? AS TEXT)" : "?");
        matches.append(columns.last() + "=" + placeholders.last());
    }
    const auto statement = "INSERT OR REPLACE INTO library_books(" + columns.join(',') + ") SELECT "
            + placeholders.join(',') + " WHERE NOT EXISTS(SELECT 1 FROM library_books WHERE "
            + matches.join(" AND ") + ')';
    if (!query.prepare(statement))
        return false;
    for (const auto &book : books) {
        const auto object = book.json();
        int parameter = 0;
        for (int repeat = 0; repeat < 2; ++repeat)
            for (int i = 0; i < fields.size(); ++i) {
                const auto value = object.value(fields[i]);
                if (textColumn(i))
                    query.bindValue(parameter++, storage::profileBytes(value.toString()));
                else if (boolColumn(i))
                    query.bindValue(parameter++, value.toBool() ? 1 : 0);
                else
                    query.bindValue(parameter++, value.toDouble());
            }
        if (!query.exec())
            return false;
    }
    return true;
}

bool saveRows(QSqlDatabase &db, const Index &index)
{
    QSqlQuery query(db);
    if (!query.exec("SELECT CAST(key AS BLOB) FROM library_books"))
        return false;
    QList<QByteArray> removed;
    while (query.next())
        if (!index.books.contains(storage::profileText(query.value(0))))
            removed.append(query.value(0).toByteArray());
    if (query.lastError().isValid())
        return false;
    query.finish();
    return saveBooks(db, index.books, removed) && saveFolders(db, index.folders);
}
} // namespace

Book Book::fromDatabaseRow(const QSqlQuery &row)
{
    // Column order follows fields above. Read text as bytes to preserve embedded
    // NULs and leading byte order marks with both versions of Qt.
    Book book;
    book.key = storage::profileText(row.value(0));
    book.folder = storage::profileText(row.value(1));
    book.name = storage::profileText(row.value(2));
    book.title = storage::profileText(row.value(3));
    book.author = storage::profileText(row.value(4));
    book.cover = storage::profileText(row.value(5));
    book.series = storage::profileText(row.value(6));
    book.seriesIndex = row.value(7).toDouble();
    book.size = qint64(row.value(8).toDouble());
    book.modified = qint64(row.value(9).toDouble());
    book.added = qint64(row.value(10).toDouble());
    book.opened = qint64(row.value(11).toDouble());
    // Existing catalogues use the JSON integer rules: a fractional or
    // out-of-range value defaults to zero.
    book.metadata = QJsonValue(row.value(12).toDouble()).toInt();
    book.percent = QJsonValue(row.value(13).toDouble()).toInt();
    book.finished = row.value(14).toBool();
    book.hidden = row.value(16).toBool();
    book.normalizeStoredFields(storage::profileText(row.value(15)));
    return book;
}

bool Index::loadDatabase(const QString &directory)
{
    Index loaded;
    const auto legacy = directory + "/library.json";
    bool imported = false;
    const bool ok = storage::profileTransaction(directory, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        query.setForwardOnly(true);
        if (!query.exec("SELECT format FROM profile_state WHERE name='library'"))
            return false;
        const bool exists = query.next();
        if (exists && query.value(0).toInt() != 1)
            return false;
        query.finish();
        auto preferences = storage::readPreferences(directory + "/reader-settings.json");
        if (preferences.status != storage::ReadStatus::Ok
            && preferences.status != storage::ReadStatus::Missing)
            return false;
        if (!exists) {
            const auto source = storage::readJsonFile(legacy, 16 * 1024 * 1024);
            if (source.status != storage::ReadStatus::Ok
                && source.status != storage::ReadStatus::Missing)
                return false;
            if (source.status == storage::ReadStatus::Ok && !loaded.restore(source.object))
                return false;
            if (!preferences.object.contains("library")) {
                const auto before = preferences.object;
                preferences.object["library"] = options(loaded.settings);
                if (!storage::updatePreferences(directory + "/reader-settings.json", before,
                                                preferences.object))
                    return false;
            }
            if (!saveRows(db, loaded)
                || !query.exec(
                        "INSERT INTO profile_state(name,format,payload) VALUES('library',1,'{}')"))
                return false;
            if (source.status == storage::ReadStatus::Ok) {
                QFile file(legacy);
                if (!file.open(QIODevice::ReadOnly))
                    return false;
                const auto bytes = file.read(16 * 1024 * 1024 + 1);
                if (bytes.size() > 16 * 1024 * 1024)
                    return false;
                const auto checked = storage::parseJsonObject(bytes);
                if (checked.status != storage::ReadStatus::Ok || checked.object != source.object)
                    return false;
                if (!query.prepare("INSERT INTO imports VALUES(?,?,'library')"))
                    return false;
                query.addBindValue(legacy);
                query.addBindValue(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));
                if (!query.exec())
                    return false;
                imported = true;
            }
        } else {
            if (!query.exec(
                        "SELECT CAST(key AS BLOB),CAST(label AS BLOB) FROM library_folders ORDER BY ordinal"))
                return false;
            QSet<QString> folderKeys;
            while (query.next()) {
                const auto key = storage::profileText(query.value(0));
                folderKeys.insert(key);
                loaded.folders.append({ key, storage::profileText(query.value(1)) });
            }
            if (query.lastError().isValid())
                return false;
            query.finish();
            QStringList columns;
            for (int i = 0; i < fields.size(); ++i)
                columns.append(textColumn(i) ? "CAST(" + fields[i] + " AS BLOB)" : fields[i]);
            if (!query.exec("SELECT " + columns.join(',') + " FROM library_books"))
                return false;
            while (query.next()) {
                auto book = Book::fromDatabaseRow(query);
                if (book.key.isEmpty()
                    || (!book.folder.isEmpty() && !folderKeys.contains(book.folder)))
                    return false;
                loaded.books.insert(book.key, book);
            }
            if (query.lastError().isValid())
                return false;
        }
        loaded.settings = parseSettings(preferences.object.value("library").toObject());
        return true;
    });
    if (!ok)
        return false;
    *this = std::move(loaded);
    // Also retries a rename interrupted after the previous successful commit.
    if (imported || QFile::exists(legacy))
        storage::archiveImportedSource(directory, legacy);
    return true;
}

namespace {
bool saveSettings(const QString &directory, const Settings &settings)
{
    auto preferences = storage::readPreferences(directory + "/reader-settings.json");
    if (preferences.status != storage::ReadStatus::Ok
        && preferences.status != storage::ReadStatus::Missing)
        return false;
    const auto known = preferences.object.value("library").toObject();
    const auto next = options(settings);
    auto updated = known;
    for (auto it = next.begin(); it != next.end(); ++it)
        updated[it.key()] = it.value();
    if (updated != known
        && !storage::updatePreferences(directory + "/reader-settings.json",
                                       qt::object({ { "library", known } }),
                                       qt::object({ { "library", updated } })))
        return false;
    return true;
}

bool supportedCatalogue(QSqlDatabase &db)
{
    QSqlQuery query(db);
    return query.exec("SELECT format FROM profile_state WHERE name='library'") && query.next()
            && query.value(0).toInt() == 1;
}
} // namespace

bool Index::saveDatabase(const QString &directory) const
{
    return saveSettings(directory, settings)
            && storage::profileTransaction(directory, [&](QSqlDatabase &db) {
                   return supportedCatalogue(db) && saveRows(db, *this);
               });
}

bool CatalogueChanges::saveDatabase(const QString &directory) const
{
    if (settingsChanged && !saveSettings(directory, settings))
        return false;
    if (books.isEmpty() && removedBooks.isEmpty() && !foldersChanged)
        return true;
    return storage::profileTransaction(directory, [&](QSqlDatabase &db) {
        QList<QByteArray> removed;
        for (const auto &key : removedBooks)
            removed.append(storage::profileBytes(key));
        return supportedCatalogue(db) && saveBooks(db, books, removed)
                && (!foldersChanged || saveFolders(db, folders));
    });
}
} // namespace kobalt::library
