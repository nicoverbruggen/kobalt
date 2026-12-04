#include "dictionary.h"
#include "support/strings.h"
#include <mobi.h>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <QSet>

namespace kobalt::kindle {
namespace {
QStringList sources(const QString &source)
{
    QStringList files;
    QDirIterator it(source, { "*.mobi", "*.azw", "*.prc", "*.azw3" },
                    QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext())
        files.append(it.next());
    files.sort();
    return files;
}

QString cacheName(const QFileInfo &file)
{
    const auto key = QByteArray("headwords-v3:") + file.absoluteFilePath().toUtf8() + '\0'
            + QByteArray::number(file.size()) + ':'
            + QByteArray::number(file.lastModified().toMSecsSinceEpoch());
    return QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex() + ".sqlite";
}

class Connection
{
public:
    Connection(const QString &path, bool write = false)
        : name(QUuid::createUuid().toString()), db(QSqlDatabase::addDatabase("QSQLITE", name))
    {
        db.setDatabaseName(path);
        if (!write)
            db.setConnectOptions("QSQLITE_OPEN_READONLY");
        db.open();
    }

    ~Connection()
    {
        db = {};
        QSqlDatabase::removeDatabase(name);
    }

    const QString name;
    QSqlDatabase db;
};

QString normalized(const QString &word)
{
    return word.trimmed().normalized(QString::NormalizationForm_C);
}

// MOBI dictionary records use UTF-8 or Windows-1252. Qt builds without ICU
// do not provide a Windows-1252 converter.
QString decode(const char *text, int length, bool western)
{
    if (!western)
        return QString::fromUtf8(text, length);
    static constexpr char16_t punctuation[] =
            u"€\u0081‚ƒ„…†‡ˆ‰Š‹Œ\u008dŽ\u008f\u0090‘’“”•–—˜™š›œ\u009džŸ";
    auto value = QString::fromLatin1(text, length);
    for (auto &character : value) {
        const auto code = character.unicode();
        if (code >= 0x80 && code <= 0x9f)
            character = QChar(punctuation[code - 0x80]);
    }
    return value;
}

bool indexFile(const QFileInfo &file, const QString &path, bool &unsupported)
{
    std::unique_ptr<FILE, decltype(&fclose)> input(fopen(QFile::encodeName(file.filePath()), "rb"),
                                                   fclose);
    std::unique_ptr<MOBIData, decltype(&mobi_free)> book(mobi_init(), mobi_free);
    if (!input || !book)
        return false;
    const auto parsed = [&](MOBI_RET status) {
        unsupported = !ferror(input.get())
                && (status == MOBI_DATA_CORRUPT || status == MOBI_FILE_ENCRYPTED
                    || status == MOBI_FILE_UNSUPPORTED);
        return status == MOBI_SUCCESS;
    };
    if (!parsed(mobi_load_file(book.get(), input.get())))
        return false;
    if (!mobi_is_dictionary(book.get()) || mobi_is_encrypted(book.get())
        || mobi_get_text_maxsize(book.get()) > 64 * 1024 * 1024) {
        unsupported = true;
        return false;
    }
    std::unique_ptr<MOBIRawml, decltype(&mobi_free_rawml)> raw(mobi_init_rawml(book.get()),
                                                               mobi_free_rawml);
    if (!raw || !parsed(mobi_parse_rawml_opt(raw.get(), book.get(), false, true, false)))
        return false;
    if (!raw->orth || !raw->flow || !raw->flow->data || !raw->orth->entries_count) {
        unsupported = true;
        return false;
    }
    Connection connection(path, true);
    QSqlQuery query(connection.db);
    if (!connection.db.isOpen() || !connection.db.transaction()
        || !query.exec("CREATE TABLE dictionary(title TEXT, language TEXT)")
        || !query.exec(
                "CREATE TABLE words(folded TEXT, word TEXT, offset INTEGER, html TEXT, PRIMARY KEY(folded,word,offset)) WITHOUT ROWID"))
        return false;
    std::unique_ptr<char, decltype(&free)> title(mobi_meta_get_title(book.get()), free);
    const auto *language = book->mh->dict_input_lang;
    query.prepare("INSERT INTO dictionary VALUES(?, ?)");
    query.addBindValue(title ? QString::fromUtf8(title.get()) : file.completeBaseName());
    query.addBindValue(
            language ? QString::fromLatin1(mobi_get_locale_string(*language)).section('-', 0, 0)
                     : QString());
    if (!query.exec() || !query.prepare("INSERT OR IGNORE INTO words VALUES(?, ?, ?, ?)"))
        return false;

    // Older dictionaries omit entry lengths. Text order can differ from
    // headword order, and multiple headwords can share a definition.
    std::vector<uint32_t> offsets;
    for (size_t i = 0; i < raw->orth->entries_count; ++i)
        offsets.push_back(mobi_get_orth_entry_offset(&raw->orth->entries[i]));
    offsets.push_back(raw->flow->size);
    std::sort(offsets.begin(), offsets.end());
    int indexed = 0;
    for (size_t i = 0; i < raw->orth->entries_count; ++i) {
        const auto &entry = raw->orth->entries[i];
        const auto start = mobi_get_orth_entry_offset(&entry);
        if (!entry.label || start >= raw->flow->size)
            continue;
        auto length = mobi_get_orth_entry_length(&entry);
        if (length == 0 || length == MOBI_NOTSET)
            length = *std::upper_bound(offsets.begin(), offsets.end(), start) - start;
        if (length > raw->flow->size - start || length > 1024 * 1024)
            continue;
        const auto word =
                normalized(decode(entry.label, int(strlen(entry.label)),
                                  !raw->orth->labels_utf8 && raw->orth->encoding == MOBI_CP1252));
        if (word.isEmpty())
            continue;
        query.bindValue(0, word.toCaseFolded());
        query.bindValue(1, word);
        query.bindValue(2, start);
        query.bindValue(3,
                        decode(reinterpret_cast<const char *>(raw->flow->data + start), length,
                               book->mh->text_encoding && *book->mh->text_encoding == MOBI_CP1252));
        if (!query.exec())
            return false;
        ++indexed;
    }
    unsupported = !indexed;
    return indexed && connection.db.commit();
}

class Installed final : public DictionaryService
{
public:
    Installed(const QString &source, const QString &cache, const QByteArray &defaults)
    {
        for (const auto &item : QJsonDocument::fromJson(defaults).array())
            preferredTitles.insert(item.toObject().value("defaultDictionaryTitle").toString());
        for (const auto &path : sources(source)) {
            const QString database = QDir(cache).filePath(cacheName(QFileInfo(path)));
            if (!QFileInfo::exists(database))
                continue;
            Connection connection(database);
            QSqlQuery query(connection.db);
            if (!query.exec("SELECT title, language FROM dictionary") || !query.next())
                continue;
            const auto id = "kindle:" + QDir(source).relativeFilePath(path);
            entries.append({ id, query.value(0).toString(), query.value(1).toString() });
            databases.insert(id, database);
        }
    }

    QVector<DictionaryChoice> choices() const override { return entries; }

    QString preferredDictionary(const QString &language) const override
    {
        for (const auto &entry : entries)
            if (entry.language == language && preferredTitles.contains(entry.name))
                return entry.id;
        return {};
    }

    bool select(const QString &, const QString &id, QString *error) override
    {
        if (id.isEmpty() || databases.contains(id)) {
            selected = id;
            return true;
        }
        if (error)
            *error = strings::get("dictionaries.no_dictionary_installed");
        return false;
    }

    DictionaryResult lookup(const QString &, const QString &word) override
    {
        DictionaryResult result;
        result.word = word;
        if (!databases.contains(selected)) {
            result.error = strings::get("dictionaries.no_dictionary_installed");
            return result;
        }
        Connection connection(databases.value(selected));
        QSqlQuery query(connection.db);
        const auto spelling = normalized(word);
        query.prepare(
                "SELECT word, html FROM words WHERE folded=? ORDER BY (word=?) DESC, word, offset");
        query.addBindValue(spelling.toCaseFolded());
        query.addBindValue(spelling);
        result.received = query.exec();
        if (!result.received)
            result.error = strings::get("dictionaries.dictionary_index_is_damaged");
        else if (query.next()) {
            const bool exact = query.value(0).toString() == spelling;
            QStringList articles;
            do {
                articles.append(query.value(1).toString());
            } while (query.next() && (!exact || query.value(0).toString() == spelling));
            result.html = articles.join(QStringLiteral("<hr/>"));
        }
        result.dictionaryId = selected;
        return result;
    }

private:
    QVector<DictionaryChoice> entries;
    QSet<QString> preferredTitles;
    QHash<QString, QString> databases;
    QString selected;
};
} // namespace

bool prepareDictionaries(const QString &source, const QString &cache)
{
    const auto files = sources(source);
    if (files.isEmpty() && !QFileInfo::exists(cache))
        return true;
    if (!QDir().mkpath(cache))
        return false;
    QDir directory(cache);
    QLockFile lock(directory.filePath("import.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        return false;
    // A terminated importer cannot run its QTemporaryDir destructor. Only
    // remove files created by SQLite inside our staging directories.
    static const QRegularExpression staging(QStringLiteral("^import-[A-Za-z0-9]{6}$"));
    for (const auto &name : directory.entryList({ "import-*" }, QDir::Dirs | QDir::NoSymLinks)) {
        if (!staging.match(name).hasMatch())
            continue;
        QDir partial(directory.filePath(name));
        for (const auto *file : { "dictionary.sqlite", "dictionary.sqlite-journal" })
            partial.remove(file);
        directory.rmdir(name);
    }
    bool ok = true;
    QSet<QString> current;
    for (const auto &path : files) {
        const QFileInfo file(path);
        const auto name = cacheName(file);
        current.insert(name);
        const auto output = QDir(cache).filePath(name);
        const auto skipped = name + ".unsupported";
        current.insert(skipped);
        if (directory.exists(skipped) || QFileInfo::exists(output)
            || file.size() > 64 * 1024 * 1024)
            continue;
        QTemporaryDir temp(QDir(cache).filePath("import-XXXXXX"));
        const auto partial = temp.filePath("dictionary.sqlite");
        bool unsupported = false;
        if (temp.isValid() && indexFile(file, partial, unsupported)) {
            if (cacheName(QFileInfo(path)) != name || !QFile::rename(partial, output))
                ok = false;
        } else if (unsupported && cacheName(QFileInfo(path)) == name) {
            QSaveFile marker(directory.filePath(skipped));
            if (!marker.open(QIODevice::WriteOnly) || !marker.commit())
                ok = false;
        } else {
            ok = false;
        }
    }
    static const QRegularExpression generated(
            QStringLiteral("^[a-f0-9]{64}\\.sqlite(?:\\.unsupported)?$"));
    for (const auto &name : directory.entryList({ "*.sqlite", "*.sqlite.unsupported" },
                                                QDir::Files | QDir::NoSymLinks))
        if (generated.match(name).hasMatch() && !current.contains(name))
            ok = directory.remove(name) && ok;
    return ok;
}

std::unique_ptr<DictionaryService>
installedDictionaries(const QString &source, const QString &cache, const QByteArray &defaults)
{
    return std::make_unique<Installed>(source, cache, defaults);
}
} // namespace kobalt::kindle
