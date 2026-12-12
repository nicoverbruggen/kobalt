#include "dictionary.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QDebug>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir temporary;
    if (argc != 2 || !temporary.isValid())
        return 1;
    const auto source = temporary.filePath("dictionaries");
    const auto cache = temporary.filePath("cache");
    const auto file = source + "/test.mobi";
    if (!QDir().mkpath(source) || !QFile::copy(QFile::decodeName(argv[1]), file)
        || !kobalt::kindle::prepareDictionaries(source, cache))
        return 1;
    const QByteArray defaults = R"([{"defaultDictionaryTitle":"Libmobi sample file"}])";
    auto dictionary = kobalt::kindle::installedDictionaries(source, cache, defaults);
    const auto pl = dictionary->preferredDictionary("pl");
    QString error;
    if (dictionary->choices().size() != 1 || pl.isEmpty()
        || !dictionary->preferredDictionary("en").isEmpty()
        || !dictionary->select("book", pl, &error))
        return 1;
    const auto hit = dictionary->lookup("book", QString::fromUtf8("BYĆ"));
    const auto miss = dictionary->lookup("book", "absent");
    if (!hit.received || !hit.html.contains("to be") || !miss.received || !miss.html.isEmpty()
        || dictionary->select("book", "kindle:missing", &error))
        return 1;
    // The sample has only lowercase headwords. Add a second spelling to its
    // disposable index to exercise exact matches and folded fallback together.
    const auto indexes = QDir(cache).entryList({ "*.sqlite" }, QDir::Files);
    if (indexes.size() != 1)
        return 1;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "spelling-test");
        db.setDatabaseName(QDir(cache).filePath(indexes.first()));
        if (!db.open()
            || !QSqlQuery(db).exec(
                    "INSERT INTO words (folded, word, offset, html) "
                    "VALUES ('być', 'BYĆ', 1, 'uppercase'), ('być', 'BYĆ', 2, 'second article')"))
            return 1;
    }
    QSqlDatabase::removeDatabase("spelling-test");
    if (dictionary->lookup("book", QStringLiteral("BYĆ")).html != "uppercase<hr/>second article"
        || !dictionary->lookup("book", QStringLiteral("być")).html.contains("to be")
        || !dictionary->lookup("book", QStringLiteral("Być")).html.contains("to be"))
        return 1;
    const auto abandoned = QDir(cache).filePath("import-Q12abc");
    if (!QDir().mkdir(abandoned)
        || !QFile(abandoned + "/dictionary.sqlite").open(QIODevice::WriteOnly)
        || !QFile(abandoned + "/dictionary.sqlite-journal").open(QIODevice::WriteOnly)
        || !kobalt::kindle::prepareDictionaries(source, cache) || QFileInfo::exists(abandoned))
        return 1;
    if (!QFile::remove(file) || !kobalt::kindle::prepareDictionaries(source, cache)
        || !QDir(cache).entryList({ "*.sqlite" }, QDir::Files).isEmpty()
        || !kobalt::kindle::installedDictionaries(source, cache, defaults)->choices().isEmpty())
        return 1;
    // The sample's first INDX has an ORDT2 table. Older files can declare
    // CP1252 here although libmobi returns the translated labels in UTF-8.
    QFile legacy(file);
    QFile sample(QFile::decodeName(argv[1]));
    if (!sample.open(QIODevice::ReadOnly))
        return 1;
    auto bytes = sample.readAll();
    const auto index = bytes.indexOf("INDX");
    if (index < 0 || bytes.mid(index + 28, 4).toHex() != "0000fdea")
        return 1;
    bytes.replace(index + 28, 4, QByteArray::fromHex("000004e4"));
    if (!legacy.open(QIODevice::WriteOnly) || legacy.write(bytes) != bytes.size())
        return 1;
    legacy.close();
    if (!kobalt::kindle::prepareDictionaries(source, cache))
        return 1;
    dictionary = kobalt::kindle::installedDictionaries(source, cache, defaults);
    if (!dictionary->select("book", dictionary->preferredDictionary("pl"), &error)
        || !dictionary->lookup("book", QStringLiteral("być")).html.contains("to be"))
        return 1;
    // A MOBI with no orthographic index is permanently ineligible until
    // replaced. The marker must never be treated as a selectable dictionary.
    const auto unsupportedPath = source + "/unsupported.mobi";
    QFile unsupported(unsupportedPath);
    auto invalid = bytes;
    const auto mobi = invalid.indexOf("MOBI");
    if (mobi < 0)
        return 1;
    invalid.replace(mobi + 24, 4, QByteArray(4, char(0xff)));
    if (!unsupported.open(QIODevice::WriteOnly) || unsupported.write(invalid) != invalid.size())
        return 1;
    unsupported.close();
    if (!kobalt::kindle::prepareDictionaries(source, cache)
        || QDir(cache).entryList({ "*.unsupported" }, QDir::Files).size() != 1
        || !kobalt::kindle::prepareDictionaries(source, cache)
        || kobalt::kindle::installedDictionaries(source, cache, defaults)->choices().size() != 1)
        return 1;
    if (!QFile::remove(unsupportedPath) || !kobalt::kindle::prepareDictionaries(source, cache)
        || !QDir(cache).entryList({ "*.unsupported" }, QDir::Files).isEmpty())
        return 1;
    qInfo() << "Kindle dictionary selection, headword lookup and removal passed";
    return 0;
}
