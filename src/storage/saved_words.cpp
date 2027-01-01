#include "saved_words.h"
#include "profile_database.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTextDocumentFragment>
#include <QVariant>
#include <mutex>

namespace kobalt {
namespace {
using storage::boundedText;
using storage::profileBytes;

// The columns are selected as BLOBs, so embedded NUL characters and a leading
// U+FEFF survive.
constexpr const char *columns =
        "CAST(book AS BLOB),CAST(word AS BLOB),CAST(identity AS BLOB),CAST(fingerprint AS BLOB),"
        "CAST(source_key AS BLOB),CAST(title AS BLOB),CAST(author AS BLOB),CAST(chapter AS BLOB),"
        "CAST(context AS BLOB),CAST(position AS BLOB),CAST(dictionary AS BLOB),CAST(definition AS BLOB),"
        "created,looked_up,lookups,CAST(word_key AS BLOB)";
constexpr const char *listColumns =
        "CAST(book AS BLOB),CAST(word_key AS BLOB),CAST(word AS BLOB),CAST(title AS BLOB),"
        "CAST(chapter AS BLOB),CAST(position AS BLOB),created,looked_up";

SavedWord listRow(const QSqlQuery &query)
{
    SavedWord word;
    word.book = storage::profileText(query.value(0));
    word.storedKey = storage::profileText(query.value(1));
    word.word = storage::profileText(query.value(2));
    word.title = storage::profileText(query.value(3));
    word.chapter = storage::profileText(query.value(4));
    word.position = storage::profileText(query.value(5));
    word.created = query.value(6).toLongLong();
    word.lookedUp = query.value(7).toLongLong();
    return word;
}

SavedWord row(const QSqlQuery &query)
{
    SavedWord word;
    QString *fields[] = { &word.book,      &word.word,     &word.identity,   &word.fingerprint,
                          &word.sourceKey, &word.title,    &word.author,     &word.chapter,
                          &word.context,   &word.position, &word.dictionary, &word.definition };
    for (int i = 0; i < 12; ++i)
        *fields[i] = storage::profileText(query.value(i));
    word.created = query.value(12).toLongLong();
    word.lookedUp = query.value(13).toLongLong();
    word.lookups = query.value(14).toInt();
    word.storedKey = storage::profileText(query.value(15));
    return word;
}

bool findWord(QSqlDatabase &db, const QString &book, const QString &key, bool &found)
{
    QSqlQuery query(db);
    query.prepare(
            "SELECT 1 FROM saved_words WHERE book=CAST(? AS TEXT) AND word_key=CAST(? AS TEXT)");
    query.addBindValue(profileBytes(book));
    query.addBindValue(profileBytes(key));
    if (!query.exec())
        return false;
    found = query.next();
    return !query.lastError().isValid();
}
} // namespace

QString SavedWord::key(const QString &word)
{
    return word.simplified().toCaseFolded();
}

QString SavedWord::gloss() const
{
    auto plain = QTextDocumentFragment::fromHtml(definition).toPlainText().simplified();
    // The entry usually repeats the headword first.
    if (plain.startsWith(word, Qt::CaseInsensitive))
        plain = plain.mid(word.size()).trimmed();
    return plain.left(240);
}

struct SavedWords::Queue
{
    struct Item
    {
        std::function<bool(QSqlDatabase &)> operation;
        std::function<void(bool)> done;
    };

    std::mutex mutex;
    QVector<Item> items;
};

SavedWords::SavedWords(QString directory, QObject *parent)
    : QObject(parent), directory(std::move(directory)), queue(std::make_shared<Queue>())
{
}

// The writer finishes queued words, so a lookup made just before closing is
// kept. Owners destroy the store where the main thread may wait.
SavedWords::~SavedWords() = default;

// A RecordWriter keeps one waiting write and replaces it. Each posted write
// takes every queued item, so a replaced write loses nothing.
void SavedWords::enqueue(std::function<bool(QSqlDatabase &)> operation,
                         std::function<void(bool)> done)
{
    {
        std::lock_guard<std::mutex> lock(queue->mutex);
        queue->items.append({ std::move(operation), std::move(done) });
    }
    QPointer<SavedWords> guard(this);
    writer.post(
            [queue = queue, directory = directory, guard] {
                QVector<Queue::Item> items;
                {
                    std::lock_guard<std::mutex> lock(queue->mutex);
                    items.swap(queue->items);
                }
                bool all = true;
                for (const auto &item : items) {
                    bool ok = false;
                    try {
                        ok = storage::profileTransaction(directory, item.operation);
                    } catch (...) {
                    }
                    all = all && ok;
                    if (!ok)
                        diagnostic("saved-words-failed", {}, DiagnosticSeverity::Error);
                    if (item.done && guard)
                        qt::invoke(
                                guard.data(),
                                [guard, done = item.done, ok] {
                                    if (guard)
                                        done(ok);
                                },
                                Qt::QueuedConnection);
                }
                return all;
            },
            {});
}

void SavedWords::record(SavedWord word, std::function<void(bool)> finished, Existing existing)
{
    const auto key = SavedWord::key(word.word);
    if (word.book.isEmpty() || key.isEmpty()) {
        if (finished)
            finished(false);
        return;
    }
    word.word = boundedText(word.word.simplified(), 256);
    for (auto *field : { &word.identity, &word.fingerprint, &word.sourceKey, &word.title,
                         &word.author, &word.chapter, &word.position, &word.dictionary })
        *field = boundedText(*field, maxText);
    word.context = boundedText(word.context.simplified(), maxContext);
    word.definition = boundedText(word.definition, maxDefinition);
    word.created = qMax<qint64>(0, word.created);
    word.lookedUp = qMax(word.created, word.lookedUp);
    // Check on the writer in the same transaction, even if the lookup has already closed.
    auto kept = existing == Existing::Keep ? std::make_shared<bool>(false) : nullptr;
    enqueue(
            [word, key, kept](QSqlDatabase &db) {
                if (kept) {
                    if (!findWord(db, word.book, key, *kept))
                        return false;
                    if (*kept)
                        return true;
                }
                // Kobo's Qt 5 SQLite can predate upsert, so update first, then insert.
                QSqlQuery update(db);
                update.prepare(
                        "UPDATE saved_words SET lookups=lookups+1,looked_up=max(looked_up,?),"
                        "dictionary=CASE WHEN ? THEN CAST(? AS TEXT) ELSE dictionary END,"
                        "definition=CASE WHEN ? THEN CAST(? AS TEXT) ELSE definition END,"
                        "identity=CAST(? AS TEXT),fingerprint=CAST(? AS TEXT),source_key=CAST(? AS TEXT),"
                        "title=CAST(? AS TEXT),author=CAST(? AS TEXT) "
                        "WHERE book=CAST(? AS TEXT) AND word_key=CAST(? AS TEXT)");
                // A word saved without a dictionary entry keeps an entry it had.
                // Firmware 4's driver binds a bool as text, which SQL reads as false.
                const int defined = word.definition.isEmpty() ? 0 : 1;
                update.addBindValue(word.lookedUp);
                update.addBindValue(defined);
                update.addBindValue(profileBytes(word.dictionary));
                update.addBindValue(defined);
                update.addBindValue(profileBytes(word.definition));
                for (const auto &value : { word.identity, word.fingerprint, word.sourceKey,
                                           word.title, word.author, word.book, key })
                    update.addBindValue(profileBytes(value));
                if (!update.exec())
                    return false;
                if (update.numRowsAffected() == 1)
                    return true;
                QSqlQuery insert(db);
                insert.prepare(
                        "INSERT INTO saved_words(book,word_key,word,identity,fingerprint,source_key,title,author,"
                        "chapter,context,position,dictionary,definition,created,looked_up,lookups) "
                        "VALUES(CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),"
                        "CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),"
                        "CAST(? AS TEXT),CAST(? AS TEXT),CAST(? AS TEXT),?,?,1)");
                for (const auto &value :
                     { word.book, key, word.word, word.identity, word.fingerprint, word.sourceKey,
                       word.title, word.author, word.chapter, word.context, word.position,
                       word.dictionary, word.definition })
                    insert.addBindValue(profileBytes(value));
                insert.addBindValue(word.created);
                insert.addBindValue(word.lookedUp);
                return insert.exec();
            },
            [this, finished, kept](bool ok) {
                if (ok && (!kept || !*kept) && changed)
                    changed();
                if (finished)
                    finished(ok);
            });
}

void SavedWords::remove(const QString &book, const QString &word,
                        std::function<void(bool)> finished)
{
    removeKey(book, SavedWord::key(word), std::move(finished));
}

void SavedWords::removeKey(const QString &book, const QString &key,
                           std::function<void(bool)> finished)
{
    enqueue(
            [book, key](QSqlDatabase &db) {
                QSqlQuery query(db);
                query.prepare(
                        "DELETE FROM saved_words WHERE book=CAST(? AS TEXT) AND word_key=CAST(? AS TEXT)");
                query.addBindValue(profileBytes(book));
                query.addBindValue(profileBytes(key));
                return query.exec();
            },
            [this, finished](bool ok) {
                if (ok && changed)
                    changed();
                if (finished)
                    finished(ok);
            });
}

void SavedWords::relocate(const QString &book, const QString &sourceKey, const QString &title,
                          const QString &author)
{
    if (book.isEmpty())
        return;
    enqueue(
            [book, sourceKey = boundedText(sourceKey, maxText), title = boundedText(title, maxText),
             author = boundedText(author, maxText)](QSqlDatabase &db) {
                QSqlQuery query(db);
                query.prepare(
                        "UPDATE saved_words SET source_key=CAST(? AS TEXT),title=CAST(? AS TEXT),"
                        "author=CAST(? AS TEXT) WHERE book=CAST(? AS TEXT) AND (source_key<>CAST(? AS TEXT) OR "
                        "title<>CAST(? AS TEXT) OR author<>CAST(? AS TEXT))");
                for (const auto &value :
                     { sourceKey, title, author, book, sourceKey, title, author })
                    query.addBindValue(profileBytes(value));
                return query.exec();
            },
            {});
}

void SavedWords::load(const QString &book, Loaded loaded, Fields fields,
                      const QString &sourceFolder)
{
    auto result = std::make_shared<QVector<SavedWord>>();
    enqueue(
            [book, result, fields, sourceFolder](QSqlDatabase &db) {
                QSqlQuery query(db);
                query.setForwardOnly(true);
                QString sql = QString("SELECT %1 FROM saved_words")
                                      .arg(fields == Fields::List ? listColumns : columns);
                if (!book.isEmpty())
                    sql += " WHERE book=CAST(? AS TEXT)";
                if (!sourceFolder.isEmpty()) {
                    // Match a literal path prefix without loading paths into every list row.
                    sql += book.isEmpty() ? " WHERE " : " AND ";
                    // Firmware 4's driver binds a QByteArray as text, which never equals a BLOB.
                    sql += "substr(CAST(source_key AS BLOB),1,?)=CAST(? AS BLOB)";
                }
                query.prepare(sql + " ORDER BY looked_up DESC,word_key");
                if (!book.isEmpty())
                    query.addBindValue(profileBytes(book));
                if (!sourceFolder.isEmpty()) {
                    const auto prefix = profileBytes(sourceFolder + '/');
                    query.addBindValue(int(prefix.size()));
                    query.addBindValue(prefix);
                }
                if (!query.exec())
                    return false;
                while (query.next())
                    result->append(fields == Fields::List ? listRow(query) : row(query));
                return !query.lastError().isValid();
            },
            [loaded, result](bool ok) { loaded(ok, ok ? *result : QVector<SavedWord>()); });
}

void SavedWords::loadDetails(QVector<SavedWord> words, Loaded loaded)
{
    auto result = std::make_shared<QVector<SavedWord>>(std::move(words));
    enqueue(
            [result](QSqlDatabase &db) {
                QSqlQuery query(db);
                query.setForwardOnly(true);
                if (!query.prepare(
                            QString("SELECT %1 FROM saved_words WHERE book=CAST(? AS TEXT) AND "
                                    "word_key=CAST(? AS TEXT)")
                                    .arg(columns)))
                    return false;
                for (auto &word : *result) {
                    query.bindValue(0, profileBytes(word.book));
                    query.bindValue(1, profileBytes(word.storedKey));
                    if (!query.exec())
                        return false;
                    word = query.next() ? row(query) : SavedWord{};
                    if (query.lastError().isValid())
                        return false;
                    query.finish();
                }
                return true;
            },
            [loaded, result](bool ok) { loaded(ok, ok ? *result : QVector<SavedWord>()); });
}

void SavedWords::contains(const QString &book, const QString &word,
                          std::function<void(bool)> answer)
{
    auto found = std::make_shared<bool>(false);
    enqueue([book, key = SavedWord::key(word),
             found](QSqlDatabase &db) { return findWord(db, book, key, *found); },
            [answer, found](bool ok) { answer(ok && *found); });
}
} // namespace kobalt
