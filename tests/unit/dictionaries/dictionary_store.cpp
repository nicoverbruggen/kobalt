#include "dictionary_fixture.h"
#include "dictionaries/manager.h"
#include "dictionaries/stardict.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <atomic>
#include <cstring>
#include <QMap>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QCryptographicHash>
#include <QtEndian>
#include <zlib.h>
using namespace kobalt;

namespace {
using namespace test::dictionary;

void replace16(QByteArray &bytes, int at, quint16 value)
{
    qToLittleEndian(value, reinterpret_cast<uchar *>(bytes.data() + at));
}

void replace32(QByteArray &bytes, int at, quint32 value)
{
    qToLittleEndian(value, reinterpret_cast<uchar *>(bytes.data() + at));
}

void checkFolderRetry(const QString &folder)
{
    const auto prefix = folder + "/sample";
    const auto invalid = prefix + ".ifo.kobalt-invalid";
    const auto ready = prefix + ".ifo.kobalt-ready";
    test::dictionary::singleEntry(folder, "sample", "word", "definition");
    QFile ifo(prefix + ".ifo");
    require(ifo.open(QIODevice::ReadOnly), "Read dictionary metadata");
    const auto metadata = ifo.readAll();
    ifo.close();
    save(ifo.fileName(), metadata + "synwordcount=1\n");
    FolderDictionaries::prepare(folder);
    require(!QFile::exists(invalid), "Missing synonym file should remain retryable");
    save(ifo.fileName(), QByteArray(metadata).replace("wordcount=1", "wordcount=20"));
    int checks = 0;
    FolderDictionaries::prepare(folder, [&] { return ++checks == 3; });
    require(!QFile::exists(invalid) && !QFile::exists(ready), "Cancellation is retryable");
    FolderDictionaries::prepare(folder);
    require(QFile::exists(invalid) && !QFile::exists(ready), "Remember a late count mismatch");
    checks = 0;
    FolderDictionaries::prepare(folder, [&] {
        ++checks;
        return false;
    });
    require(checks == 1, "An unchanged invalid dictionary reached the indexer again");

    save(ifo.fileName(), metadata);
    const auto output = prefix + ".idx.kobalt";
    require(QDir().mkdir(output), "Block the derived index write");
    FolderDictionaries::prepare(folder);
    require(!QFile::exists(ready), "Write failure published a dictionary");
    require(QDir().rmdir(output), "Unblock the index write");
    FolderDictionaries::prepare(folder);
    require(QFile::exists(ready) && !QFile::exists(invalid),
            "Retry a repaired dictionary after a transient write failure");

    FolderDictionaryScan scan(folder);
    FolderDictionaries live(scan);
    scan.startOnce();
    require(scan.wait(5000), "Finish the old scan");
    scan.cancel();
    QCoreApplication::processEvents();
    require(live.choices().isEmpty(), "Published queued choices after USB handoff");
    test::dictionary::singleEntry(folder, "alpha", "other", "another");
    scan.startOnce();
    require(scan.wait(5000), "Rescan after storage returns");
    QCoreApplication::processEvents();
    require(live.choices().size() == 2 && live.choices().first().name == "alpha",
            "New and cached dictionaries should be sorted together");
    require(live.lookup("book", "other").html == "another", "Reader missed new choices");
}

// A Polish dictionary with a plain body, no language tag and a separate inflection index.
void checkStarDict3(const QString &directory)
{
    require(QDir().mkpath(directory), "make StarDict 3 folder");
    const auto prefix = directory + "/pl";
    const QByteArray wall("<p>wall</p>"), city("<p>city</p>"), boat("<p>boat</p>");
    const auto body = city + boat + wall;
    QByteArray index;
    const auto add = [&](const char *word, int offset, int size) {
        index += word;
        index += '\0';
        be32(index, offset);
        be32(index, size);
    };
    add("Łódź", 0, city.size());
    add("łódź", city.size(), boat.size());
    add("ściana", city.size() + boat.size(), wall.size());
    QByteArray synonym("ścianą");
    synonym += '\0';
    be32(synonym, 2);
    const auto metadata =
            "StarDict's dict ifo file\nversion=3.0.0\nbookname=Polish\nwordcount=3\nsynwordcount=1\nidxfilesize="
            + QByteArray::number(index.size()) + "\nsametypesequence=h\n";
    save(prefix + ".idx", index);
    save(prefix + ".syn", synonym);
    save(prefix + ".dict", body);
    save(prefix + ".ifo", metadata);
    FolderDictionaries::prepare(directory);
    {
        FolderDictionaries folders(directory);
        require(folders.choices().size() == 1, "StarDict 3 defaults to 32-bit offsets");
        const auto definition = [&](const QString &word) {
            return folders.lookup("book", word).html.toUtf8();
        };
        require(definition("Łódź") == city && definition("łódź") == boat,
                "Exact Unicode spellings remain distinct");
        require(definition("Ściana") == wall && definition("ŚCIANA") == wall,
                "Capitalized headwords resolve lowercase Unicode entries");
        require(definition("Ścianą") == wall && definition("ŚCIANĄ") == wall,
                "Capitalized inflections resolve through the synonym index");
        require(definition("sciana").isEmpty(), "Lookup must preserve accents");
    }
    save(prefix + ".dict", body.chopped(1));
    FolderDictionaries::prepare(directory);
    require(FolderDictionaries(directory).choices().isEmpty(),
            "A truncated plain body invalidates the ready marker");
    save(prefix + ".dict", body);
    QString error;
    for (const auto *bits : { "64", "16", "", "invalid" }) {
        save(prefix + ".ifo", metadata + "idxoffsetbits=" + bits + '\n');
        require(!StarDict::prepare(directory, "pl", &error), "Unsupported offset width accepted");
    }
    save(prefix + ".ifo", metadata + "idxoffsetbits=32\n");
    save(prefix + ".dict.dz", dictzip(city + boat + "<p>WALL</p>"));
    require(StarDict::prepare(directory, "pl", &error), qPrintable(error));
    StarDict dictionary;
    require(dictionary.open(directory, "pl", &error), qPrintable(error));
    require(dictionary.lookup("Ściana").html == "<p>WALL</p>",
            "Prefer the compressed body when both forms exist");
}

// Books and dictionaries can spell one word with different characters.
void checkBookSpellings(const QString &directory)
{
    const QByteArray definition("<p>definition</p>");
    const auto check = [&](const QString &id, const QString &headword,
                           const QStringList &spellings) {
        const auto folder = directory + '/' + id;
        test::dictionary::singleEntry(folder, id, headword.toUtf8(), definition);
        QString error;
        require(StarDict::prepare(folder, id, &error), qPrintable(error));
        StarDict dictionary;
        require(dictionary.open(folder, id, &error), qPrintable(error));
        for (const auto &spelling : spellings)
            require(dictionary.lookup(spelling).html.toUtf8() == definition,
                    qPrintable("No definition for " + spelling));
    };
    check("contraction", "don't",
          { "don't", QString("don") + QChar(0x2019) + "t", QString("Don") + QChar(0x2019) + "t",
            QString("don") + QChar(0x2018) + "t" });
    check("accent", QString("caf") + QChar(0xe9),
          { QString("cafe") + QChar(0x301), QString("Cafe") + QChar(0x301) });
    check("ligature", "finding", { QString(QChar(0xfb01)) + "nding" });
    check("joiner", "ordinary", { QString("ordi") + QChar(0x2060) + "nary" });
    // The dictionary's own spelling still comes first.
    check("curly", QString("don") + QChar(0x2019) + "t", { QString("don") + QChar(0x2019) + "t" });
}

// Dictionaries can list one word several times, for example once per part of speech.
void checkRepeatedHeadwords(const QString &directory)
{
    require(QDir().mkpath(directory), "make repeated headword folder");
    const auto prefix = directory + "/repeated";
    const QByteArray animal("<p>animal</p>"), command("<p>command</p>"), other("<p>other</p>");
    QByteArray index, synonyms;
    const auto add = [&](const char *word, int offset, int size) {
        index += word;
        index += '\0';
        be32(index, offset);
        be32(index, size);
    };
    add("cat", 0, animal.size());
    add("cat", animal.size(), command.size());
    add("cats", animal.size() + command.size(), other.size());
    for (const int entry : { 0, 1 }) {
        synonyms += "kitty";
        synonyms += '\0';
        be32(synonyms, entry);
    }
    save(prefix + ".idx", index);
    save(prefix + ".syn", synonyms);
    save(prefix + ".dict", animal + command + other);
    save(prefix + ".ifo",
         "StarDict's dict ifo file\nversion=2.4.2\nwordcount=3\nsynwordcount=2\nidxfilesize="
                 + QByteArray::number(index.size()) + "\nsametypesequence=h\n");
    QString error;
    require(StarDict::prepare(directory, "repeated", &error), qPrintable(error));
    StarDict dictionary;
    require(dictionary.open(directory, "repeated", &error), qPrintable(error));
    const auto both = QString::fromUtf8(animal + "<hr/>" + command);
    require(dictionary.lookup("cat").html == both && dictionary.lookup("Cat").html == both,
            "Only one of the entries for a repeated headword was shown");
    require(dictionary.lookup("kitty").html == both,
            "Only one of the entries for an inflection was shown");
    require(dictionary.lookup("cats").html.toUtf8() == other,
            "A longer headword joined the entries before it");
    require(QFile::resize(prefix + ".dict", animal.size()), "truncate repeated definitions");
    require(dictionary.lookup("cat").html.toUtf8() == animal,
            "A damaged later entry hid the first entry");
    require(!dictionary.lookup("cats").error.isEmpty(), "A damaged definition gave no error");
}

// An inflection with the spelling in the book comes before a headword in another case.
void checkInflectionBeforeCase(const QString &directory)
{
    require(QDir().mkpath(directory), "make inflection order folder");
    const auto prefix = directory + "/order";
    const QByteArray help("<p>help</p>"), illness("<p>illness</p>");
    QByteArray index("aid\0", 4), synonym("aids\0", 5);
    be32(index, 0);
    be32(index, help.size());
    index += QByteArray("AIDS\0", 5);
    be32(index, help.size());
    be32(index, illness.size());
    be32(synonym, 0);
    save(prefix + ".idx", index);
    save(prefix + ".syn", synonym);
    save(prefix + ".dict", help + illness);
    save(prefix + ".ifo",
         "StarDict's dict ifo file\nversion=2.4.2\nwordcount=2\nsynwordcount=1\nidxfilesize="
                 + QByteArray::number(index.size()) + "\nsametypesequence=h\n");
    QString error;
    require(StarDict::prepare(directory, "order", &error), qPrintable(error));
    StarDict dictionary;
    require(dictionary.open(directory, "order", &error), qPrintable(error));
    const auto finds = [&](const char *word, const QByteArray &html) {
        return dictionary.lookup(word).html.toUtf8() == html;
    };
    require(finds("aids", help), "A headword in another case hid the exact inflection");
    require(finds("AIDS", illness), "The exact headword did not come first");
    require(finds("Aid", help), "A headword in another case was not found");
    require(finds("Aids", illness),
            "A headword in another case did not come before an inflection in another case");
}

void checkDictzip(const QString &directory, const QByteArray &body)
{
    require(QDir().mkpath(directory), "make dictzip fixture directory");
    const auto prefix = directory + "/fixture";
    QByteArray index("word\0", 5);
    be32(index, 0);
    be32(index, body.size());
    save(prefix + ".ifo",
         "StarDict's dict ifo file\nversion=2.4.2\nwordcount=1\nidxfilesize="
                 + QByteArray::number(index.size()) + "\nsametypesequence=h\n");
    save(prefix + ".idx", index);
    const auto valid = dictzip(body);
    const int extraSize =
            qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(valid.constData() + 10));
    const int payload = 12 + extraSize;
    const auto rejected = [&](const QByteArray &bytes, const char *message) {
        save(prefix + ".dict.dz", bytes);
        QString error;
        require(!StarDict::prepare(directory, "fixture", &error), message);
        require(error == strings::get("dictionaries.invalid_dictzip_data"),
                "invalid compression metadata reports its own failure");
        require(!QFile::exists(prefix + ".idx.kobalt"),
                "invalid compression metadata creates no lookup index");
    };
    auto bytes = valid;
    bytes[0] = 0;
    rejected(bytes, "bad gzip signature rejected");
    bytes = valid;
    bytes[3] = 0;
    rejected(bytes, "dictzip requires the random-access extra field");
    bytes = valid;
    bytes[3] = char(4 | 32);
    rejected(bytes, "unsupported gzip flags rejected");
    rejected(valid.left(11), "truncated fixed header rejected");
    rejected(valid.left(payload - 1), "truncated extra field rejected");
    bytes = valid;
    bytes.replace(12, 2, "ZZ");
    rejected(bytes, "missing random-access record rejected");
    bytes = valid;
    bytes.insert(payload, valid.mid(12, extraSize));
    replace16(bytes, 10, extraSize * 2);
    rejected(bytes, "duplicate random-access records rejected");
    bytes = valid;
    replace16(bytes, 14, extraSize);
    rejected(bytes, "extra record cannot extend beyond the declared extra field");
    bytes = valid;
    replace16(bytes, 16, 2);
    rejected(bytes, "unsupported random-access version rejected");
    bytes = valid;
    replace16(bytes, 18, 0);
    rejected(bytes, "zero uncompressed chunk size rejected");
    bytes = valid;
    replace16(bytes, 20, 0);
    rejected(bytes, "zero chunk count rejected");
    bytes = valid;
    replace16(bytes, 20,
              qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(valid.constData() + 20))
                      + 1);
    rejected(bytes, "chunk count must agree with the size table");
    bytes = valid;
    replace16(bytes, 22, 0);
    rejected(bytes, "zero compressed chunk size rejected");
    bytes = valid;
    replace16(bytes, 22, 65535);
    rejected(bytes, "chunk table cannot overlap the gzip trailer");
    const int chunks =
            qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(valid.constData() + 20));
    bytes = valid;
    replace32(bytes, bytes.size() - 4, (chunks - 1) * 24);
    rejected(bytes, "trailer length must include the last chunk");
    bytes = valid;
    replace32(bytes, bytes.size() - 4, chunks * 24 + 1);
    rejected(bytes, "trailer length cannot exceed the chunk capacity");
    bytes = valid.left(payload) + "unterminated";
    bytes[3] = char(4 | 16);
    rejected(bytes, "truncated optional gzip comment rejected");
    bytes = valid;
    bytes[3] = char(4 | 8);
    bytes.insert(payload, QByteArray(4096, 'x'));
    rejected(bytes, "optional gzip name has a bounded scan");

    // Some writers count the final DEFLATE block in the last random-access chunk.
    const int lastSize = payload - 2;
    const int lastBytes = qFromLittleEndian<quint16>(valid.constData() + lastSize);
    require(valid.mid(valid.size() - 10, 2) == QByteArray::fromHex("0300"),
            "fixture has a separate empty final block");
    bytes = valid;
    replace16(bytes, lastSize, lastBytes + 3);
    rejected(bytes, "last chunk cannot include even one byte of the footer");
    bytes = valid;
    bytes.remove(bytes.size() - 10, 2);
    rejected(bytes, "a chunk ending at the footer must finish the stream");

    bytes = valid;
    replace16(bytes, lastSize, lastBytes + 2);
    save(prefix + ".dict.dz", bytes);
    QString error;
    require(StarDict::prepare(directory, "fixture", &error), qPrintable(error));
    {
        StarDict dictionary;
        require(dictionary.open(directory, "fixture", &error), qPrintable(error));
        require(dictionary.lookup("word").html.toUtf8() == body,
                "last chunk can finish the stream at the footer");
    }

    // An unrelated extra record and both optional strings must preserve the payload offset.
    bytes = valid;
    bytes[3] = char(4 | 8 | 16);
    bytes.insert(payload, QByteArray("fixture.dict\0fixture comment\0", 29));
    const QByteArray unrelated = QByteArray::fromHex("585902000102");
    bytes.insert(12, unrelated);
    replace16(bytes, 10, extraSize + unrelated.size());
    save(prefix + ".dict.dz", bytes);
    require(StarDict::prepare(directory, "fixture", &error), qPrintable(error));
    {
        StarDict dictionary;
        require(dictionary.open(directory, "fixture", &error), qPrintable(error));
        require(dictionary.lookup("word").html.toUtf8() == body,
                "optional gzip fields preserve dictionary lookup");
    }

    // The header is internally consistent, but each inflated chunk has the wrong length.
    bytes = valid;
    replace16(bytes, 18, 25);
    save(prefix + ".dict.dz", bytes);
    require(StarDict::prepare(directory, "fixture", &error), qPrintable(error));
    {
        StarDict dictionary;
        require(dictionary.open(directory, "fixture", &error), qPrintable(error));
        const auto result = dictionary.lookup("word");
        require(result.received && result.html.isEmpty()
                        && result.error
                                == strings::get("dictionaries.dictionary_definition_is_damaged"),
                "decompression length mismatch cannot return a partial definition");
    }

    save(prefix + ".dict.dz", valid);
    require(StarDict::prepare(directory, "fixture", &error), qPrintable(error));
    auto damagedIndex = index;
    qToBigEndian<quint32>(body.size(), reinterpret_cast<uchar *>(damagedIndex.data() + 5));
    save(prefix + ".idx", damagedIndex);
    {
        StarDict dictionary;
        require(dictionary.open(directory, "fixture", &error), qPrintable(error));
        const auto result = dictionary.lookup("word");
        require(result.html.isEmpty()
                        && result.error
                                == strings::get("dictionaries.dictionary_definition_is_damaged"),
                "an installed index changed to an invalid body offset cannot return data");
    }
    save(prefix + ".idx", index);
    save(prefix + ".ifo",
         "StarDict's dict ifo file\nversion=2.4.2\nwordcount=1\nsynwordcount=1\nidxfilesize="
                 + QByteArray::number(index.size()) + "\nsametypesequence=h\n");
    QByteArray synonym("alias\0", 6);
    be32(synonym, 0);
    save(prefix + ".syn", synonym);
    require(StarDict::prepare(directory, "fixture", &error), qPrintable(error));
    {
        StarDict dictionary;
        require(dictionary.open(directory, "fixture", &error), qPrintable(error));
        require(dictionary.lookup("alias").html.toUtf8() == body,
                "synonym resolves a prepared word number");
    }
    qToBigEndian<quint32>(1, reinterpret_cast<uchar *>(synonym.data() + 6));
    save(prefix + ".syn", synonym);
    {
        StarDict dictionary;
        require(dictionary.open(directory, "fixture", &error), qPrintable(error));
        const auto result = dictionary.lookup("alias");
        require(result.html.isEmpty()
                        && result.error == strings::get("dictionaries.dictionary_index_is_damaged"),
                "an installed synonym changed to an invalid word number cannot return data");
    }
}

QByteArray zip(const QMap<QByteArray, QByteArray> &files)
{
    QByteArray bytes, directory;
    for (auto it = files.begin(); it != files.end(); ++it) {
        const auto name = QByteArray("en-en/") + it.key();
        const auto body = it.value();
        const auto at = bytes.size();
        const auto crc = crc32(0, reinterpret_cast<const Bytef *>(body.constData()), body.size());
        le32(bytes, 0x04034b50);
        le16(bytes, 20);
        le16(bytes, 0);
        le16(bytes, 0);
        le32(bytes, 0);
        le32(bytes, crc);
        le32(bytes, body.size());
        le32(bytes, body.size());
        le16(bytes, name.size());
        le16(bytes, 0);
        bytes += name;
        bytes += body;
        le32(directory, 0x02014b50);
        le16(directory, 20);
        le16(directory, 20);
        le16(directory, 0);
        le16(directory, 0);
        le32(directory, 0);
        le32(directory, crc);
        le32(directory, body.size());
        le32(directory, body.size());
        le16(directory, name.size());
        le16(directory, 0);
        le16(directory, 0);
        le16(directory, 0);
        le16(directory, 0);
        le32(directory, 0);
        le32(directory, at);
        directory += name;
    }
    const auto offset = bytes.size();
    bytes += directory;
    le32(bytes, 0x06054b50);
    le16(bytes, 0);
    le16(bytes, 0);
    le16(bytes, files.size());
    le16(bytes, files.size());
    le32(bytes, directory.size());
    le32(bytes, offset);
    le16(bytes, 0);
    return bytes;
}

class Empty : public DictionaryService
{
public:
    QVector<DictionaryChoice> choices() const override { return {}; }

    bool select(const QString &, const QString &, QString *) override { return false; }

    DictionaryResult lookup(const QString &, const QString &word) override
    {
        DictionaryResult result;
        result.word = word;
        result.error = "Empty";
        return result;
    }
};
} // namespace

class NativeChoice final : public Empty
{
public:
    QString language;

    void setLanguage(const QString &value) override { language = value; }

    QString preferredDictionary(const QString &value) const override
    {
        return value == "pl" ? QStringLiteral("native") : QString();
    }

    QVector<DictionaryChoice> choices() const override { return { { "native", "Native" } }; }

    bool select(const QString &, const QString &id, QString *) override { return id == "native"; }

    DictionaryResult lookup(const QString &, const QString &word) override
    {
        DictionaryResult result;
        result.word = word;
        result.dictionaryId = "native";
        result.language = language;
        result.html = "Native definition";
        return result;
    }
};

class BufferedDownload final : public QNetworkReply
{
public:
    QFile archive;
    qint64 remaining = 0;
    int readsAfterAbort = 0, aborts = 0;

    explicit BufferedDownload(const QNetworkRequest &request, QObject *parent)
        : QNetworkReply(parent)
    {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        open(QIODevice::ReadOnly);
    }

    qint64 bytesAvailable() const override { return remaining + QNetworkReply::bytesAvailable(); }

    void abort() override
    {
        if (isFinished())
            return;
        ++aborts;
        setError(OperationCanceledError, "Operation canceled");
        setFinished(true);
        emit finished();
    }

    void deliver(qint64 size)
    {
        remaining = size;
        emit readyRead();
    }

    void complete(int status = 200, const QUrl &redirect = {}, NetworkError error = NoError)
    {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute,
                     status ? QVariant(status) : QVariant());
        if (!redirect.isEmpty())
            setAttribute(QNetworkRequest::RedirectionTargetAttribute, redirect);
        if (error != NoError)
            setError(error, "Fixture network failure");
        setFinished(true);
        emit finished();
    }

protected:
    qint64 readData(char *data, qint64 maximum) override
    {
        if (aborts)
            ++readsAfterAbort;
        const auto size = qMin(maximum, remaining);
        if (archive.isOpen()) {
            const auto count = archive.read(data, size);
            require(count == size, "Read dictionary download fixture");
        } else {
            std::memset(data, 0, size_t(size));
        }
        remaining -= size;
        return size;
    }
};

class DownloadNetwork final : public QNetworkAccessManager
{
public:
    explicit DownloadNetwork(std::function<void(BufferedDownload &)> respond)
        : respond(std::move(respond))
    {
    }

protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override
    {
        auto *reply = new BufferedDownload(request, this);
        qt::later(0, reply, [this, reply] { respond(*reply); });
        return reply;
    }

private:
    std::function<void(BufferedDownload &)> respond;
};

// Checks dictionary downloads, archive limits, source names, installation, lookup and removal, with controlled replies.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    require(temp.isValid(), "temporary directory");
    {
        const auto entries = DictionaryManager::catalog();
        require(!entries.isEmpty(), "download catalog has a test entry");
        const auto entry =
                *std::min_element(entries.begin(), entries.end(),
                                  [](const auto &a, const auto &b) { return a.size < b.size; });
        std::function<void(BufferedDownload &)> response;
        std::atomic_int requests{ 0 };
        DictionaryManager manager(temp.path() + "/downloads", std::make_unique<Empty>(), nullptr,
                                  [&] {
                                      return std::make_unique<DownloadNetwork>([&](auto &reply) {
                                          ++requests;
                                          response(reply);
                                      });
                                  });
        mainthread::Interaction reading([] { return true; });
        QStringList connectionFailures;
        QObject::connect(&manager, &DictionaryManager::downloadConnectionFailed, &manager,
                         [&](const QString &id) { connectionFailures.append(id); });
        auto waitForDownload = [&] {
            QEventLoop loop;
            QTimer deadline;
            deadline.setSingleShot(true);
            QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
            QObject::connect(&manager, &DictionaryManager::changed, &loop, [&] {
                if (!manager.busy())
                    loop.quit();
            });
            deadline.start(5000);
            if (manager.busy())
                loop.exec();
            require(!manager.busy(), "download finished before deadline");
            require(QDir(temp.path() + "/downloads")
                            .entryList(QDir::Files | QDir::Hidden)
                            .isEmpty(),
                    "failed download removes temporary data");
        };
        auto download = [&](std::function<void(BufferedDownload &)> respond) {
            response = std::move(respond);
            manager.download(entry.id);
            require(manager.busy(), "controlled download starts");
            waitForDownload();
        };
        download([&](auto &reply) {
            require(QThread::currentThread() != app.thread(),
                    "download runs off the reader thread");
            reply.deliver(entry.size + 3 * 65536);
            require(reply.aborts == 1 && reply.readsAfterAbort == 0,
                    "abort does not drain more buffered data");
        });
        require(manager.status() == strings::get("dictionaries.download_size_or_storage_error"),
                "abort preserves the local download failure");
        for (const int status : { 404, 200 }) {
            download([status](auto &reply) { reply.complete(status); });
            require(manager.status()
                            == strings::get("dictionaries.dictionary_checksum_or_size_differs"),
                    "failed HTTP or truncated download is rejected");
            require(!manager.installed(entry.id), "failed download cannot become installed");
        }
        download([&](auto &reply) {
            reply.deliver(entry.size);
            reply.complete();
        });
        require(!manager.installed(entry.id)
                        && manager.status()
                                == strings::get("dictionaries.dictionary_checksum_or_size_differs"),
                "digest is checked after exact-size download");
        download([](auto &reply) {
            reply.complete(503, {}, QNetworkReply::ServiceUnavailableError);
        });
        require(manager.status() == "Fixture network failure", "network error survives cleanup");
        require(connectionFailures.isEmpty(), "Server and storage failures must not offer Wi-Fi");
        download([](BufferedDownload &reply) {
            reply.deliver(10);
            auto *timer = reply.findChild<QTimer *>(QString(), Qt::FindDirectChildrenOnly);
            require(timer && timer->isActive(), "The request has no inactivity timer");
            require(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection)
                            && reply.aborts == 1,
                    "An inactivity timeout did not abort the pending network reply");
        });
        require(manager.status() == strings::get("dictionaries.download_timed_out")
                        && manager.transfer().result == DictionaryDownloadResult::Failed,
                "A download timeout was reported as user cancellation");
        download([](BufferedDownload &reply) { reply.abort(); });
        require(manager.status() == "Operation canceled"
                        && manager.transfer().result == DictionaryDownloadResult::Failed,
                "A network abort without a Stop request must report a failed download");
        require(connectionFailures == QStringList{ entry.id },
                "An interrupted transfer must offer Wi-Fi once, and cancellation must not");
        for (auto error :
             { QNetworkReply::HostNotFoundError, QNetworkReply::UnknownNetworkError,
               QNetworkReply::ConnectionRefusedError, QNetworkReply::ProxyConnectionRefusedError,
               QNetworkReply::ProxyTimeoutError }) {
            connectionFailures.clear();
            download([error](auto &reply) { reply.complete(0, {}, error); });
            require(connectionFailures == QStringList{ entry.id },
                    "A failed connection must identify the download to retry");
        }
        connectionFailures.clear();
        download([](auto &reply) {
            reply.deliver(10);
            reply.complete(200, {}, QNetworkReply::RemoteHostClosedError);
        });
        require(connectionFailures == QStringList{ entry.id },
                "A disconnected transfer must offer Wi-Fi after receiving data");
        connectionFailures.clear();
        download(
                [](auto &reply) { reply.complete(0, {}, QNetworkReply::SslHandshakeFailedError); });
        require(connectionFailures.isEmpty(), "A TLS error must not offer Wi-Fi");
        const int before = requests;
        download([](auto &reply) {
            reply.complete(302, QUrl("http://unsafe.example/dictionary.zip"));
        });
        require(requests == before + 1
                        && manager.status()
                                == strings::get("dictionaries.unsafe_download_redirect"),
                "HTTPS downgrade never starts a second request");
        download([](auto &reply) { reply.complete(302, QUrl("/dictionary.zip")); });
        require(requests == before + 7
                        && manager.status()
                                == strings::get("dictionaries.unsafe_download_redirect"),
                "redirect limit ends the transfer");
        const bool previousKeyDisplay = strings::keyDisplay().load();
        strings::showKeys(true);
        const int beforeCancel = requests;
        download([&](auto &) {
            qt::invoke(&manager, [&] {
                manager.download(entry.id);
                manager.cancel();
            });
        });
        require(manager.status() == "dictionaries.download_cancelled"
                        && manager.transfer().result == DictionaryDownloadResult::Cancelled,
                "A cancelled download bypassed the string catalog");
        StarDict missing;
        QString message;
        require(!missing.open(temp.path(), "missing", &message)
                        && message == "dictionaries.installed_dictionary_is_damaged",
                "An unreadable installed dictionary bypassed the string catalog");
        strings::showKeys(previousKeyDisplay);
        manager.download("../invalid");
        require(!manager.busy() && requests == beforeCancel + 1,
                "busy and invalid requests do not start another download");
    }
    {
        DictionaryManager native(temp.path() + "/new-root", std::make_unique<NativeChoice>());
        QString error;
        require(native.select("book", "native", &error),
                "native session choice works before any download");
    }
    const auto root = temp.path() + "/dictionaries";
    const auto archive = temp.path() + "/dictionary.zip";
    const QByteArray first(
            "<p>A domesticated animal with a definition crossing compressed chunks.</p>"),
            second("<p>\xd9\x83\xd8\xaa\xd8\xa7\xd8\xa8</p>");
    checkDictzip(temp.path() + "/dictzip-validation", first + second);
    checkFolderRetry(temp.path() + "/retry");
    checkStarDict3(temp.path() + "/stardict3");
    checkBookSpellings(temp.path() + "/spellings");
    checkRepeatedHeadwords(temp.path() + "/repeated");
    checkInflectionBeforeCase(temp.path() + "/inflection-order");
    {
        const auto folder = temp.path() + "/phrase";
        const QByteArray definition("<p>A frozen dessert.</p>");
        test::dictionary::singleEntry(folder, "phrase", "ice cream", definition);
        QString error;
        require(StarDict::prepare(folder, "phrase", &error), qPrintable(error));
        StarDict dictionary;
        require(dictionary.open(folder, "phrase", &error), qPrintable(error));
        require(dictionary.lookup("ice cream").html.toUtf8() == definition,
                "Dictionary lookup did not resolve a complete phrase entry");
        require(dictionary.lookup("ice").html.isEmpty(),
                "Phrase lookup silently used only its first word");
        FolderDictionaries::prepare(folder);
        FolderDictionaries sideloaded(folder);
        require(sideloaded.choices().size() == 1
                        && sideloaded.choices().first().id == "folder:phrase",
                "Selected folder dictionary not discovered");
        require(sideloaded.select("book", "folder:phrase", &error), qPrintable(error));
        require(sideloaded.lookup("book", "ice cream").html.toUtf8() == definition
                        && sideloaded.lookup("book", "ice cream").dictionaryId == "folder:phrase",
                "Selected folder dictionary lookup failed");
        require(!sideloaded.select("book", "folder:../phrase", &error),
                "Arbitrary dictionary path accepted");
        DictionaryManager combined(temp.path() + "/folder-downloads",
                                   std::make_unique<FolderDictionaries>(folder));
        require(combined.lookup("another-book", "ice cream").dictionaryId == "folder:phrase",
                "Folder dictionary not available beside downloads");
        FolderDictionaries mixed(folder, std::make_unique<NativeChoice>());
        require(mixed.preferredDictionary("pl") == "native"
                        && mixed.preferredDictionary("en").isEmpty(),
                "Folder dictionaries preserve the Kindle default for the requested language");
        mixed.setLanguage("en-GB");
        require(mixed.lookup("native-book", "ice cream").language == "en-GB",
                "Folder dictionaries forward the book language to Nickel");
        require(mixed.choices().size() == 2, "Folder and Nickel choices are both available");
        require(mixed.lookup("native-book", "ice cream").dictionaryId == "native",
                "Nickel remains the default before a folder dictionary is selected");
        require(mixed.select("folder-book", "folder:phrase", &error), qPrintable(error));
        require(mixed.lookup("folder-book", "ice cream").html.toUtf8() == definition,
                "Folder dictionary works beside Nickel");
        require(mixed.select("native-book", "native", &error), qPrintable(error));
        require(mixed.lookup("native-book", "ice cream").html == "Native definition"
                        && mixed.lookup("folder-book", "ice cream").html.toUtf8() == definition,
                "Native and folder selections remain independent per book");
        require(mixed.select("folder-book", "native", &error), qPrintable(error));
        require(mixed.lookup("folder-book", "ice cream").dictionaryId == "native",
                "Switching back to Nickel works");
        require(!mixed.select("folder-book", "folder:../phrase", &error),
                "Mixed provider rejects arbitrary paths");
        FolderDictionaries absent(folder + "/missing", std::make_unique<NativeChoice>());
        require(absent.choices().size() == 1
                        && absent.lookup("book", "word").dictionaryId == "native",
                "Missing StarDict folder preserves Nickel lookup");
        const auto ready = folder + "/phrase.ifo.kobalt-ready";
        require(QFile::remove(ready), "Remove readiness marker");
        FolderDictionaries::prepare(folder, [] { return true; });
        require(!QFile::exists(ready), "Cancelled preparation does not publish dictionaries");
        FolderDictionaries::prepare(folder);
        require(QFile::exists(ready), "Preparation publishes the dictionary again");
        require(QFile::remove(folder + "/phrase.idx.kobalt"), "Remove derived index");
        FolderDictionaries::prepare(folder);
        require(QFile::exists(folder + "/phrase.idx.kobalt"), "Missing index is rebuilt");
        QByteArray replacementIndex("ice creams\0", 11);
        be32(replacementIndex, 0);
        be32(replacementIndex, definition.size());
        save(folder + "/phrase.idx", replacementIndex);
        save(folder + "/phrase.ifo",
             "StarDict's dict ifo file\nversion=2.4.2\nwordcount=1\nidxfilesize="
                     + QByteArray::number(replacementIndex.size()) + "\nsametypesequence=h\n");
        FolderDictionaries::prepare(folder);
        FolderDictionaries replaced(folder);
        require(replaced.lookup("book", "ice cream").html.isEmpty()
                        && replaced.lookup("book", "ice creams").html.toUtf8() == definition,
                "Valid replacement rebuilds the index for the new words");
        save(folder + "/phrase.ifo", "Invalid replacement dictionary");
        FolderDictionaries::prepare(folder);
        FolderDictionaries damaged(folder, std::make_unique<NativeChoice>());
        require(!QFile::exists(ready) && damaged.choices().size() == 1,
                "Invalid replacement is omitted instead of using a stale index");
        require(QFile::remove(folder + "/phrase.ifo"), "Remove selected dictionary fixture");
        FolderDictionaries removed(folder);
        require(removed.choices().isEmpty(), "Removed dictionary remained selectable");
        require(removed.lookup("book", "ice cream").error
                        == strings::get("dictionaries.no_dictionary_installed"),
                "A lookup without dictionaries does not say that none is installed");
    }
    QByteArray idx("CAT\0", 4);
    be32(idx, first.size());
    be32(idx, second.size());
    idx += QByteArray("cat\0", 4);
    be32(idx, 0);
    be32(idx, first.size());
    idx += QByteArray("word\0", 5);
    be32(idx, first.size());
    be32(idx, second.size());
    QByteArray syn("cats\0", 5);
    be32(syn, 1);
    QMap<QByteArray, QByteArray> files;
    files["en-en.ifo"] =
            "StarDict's dict ifo file\nversion=2.4.2\nwordcount=3\nsynwordcount=1\nidxfilesize="
            + QByteArray::number(idx.size()) + "\nsametypesequence=h\n";
    files["en-en.idx"] = idx;
    files["en-en.syn"] = syn;
    files["en-en.dict.dz"] = dictzip(first + second);
    files["README.txt"] = "Installation instructions";
    files["notes.txt"] = "Extra notes";
    files["LICENSE"] = QByteArray(20000, 'L');
    files["ATTRIBUTION"] =
            "This dictionary is distributed under CC-BY-SA-4.0.\nhttps://license.example\n\n"
            "It is built from the following sources:\n\n"
            "  * pwn30: Princeton University WordNet 3.0\n"
            "  * wikt-en: English Wiktionary via kaikki.org (wiktextract)\n"
            "  * wikt-en-extra: English Wiktionary via kaikki.org (wiktextract)\n\n"
            "-- WordNet notice --\nFull license notice stays in this file.\n";
    DownloadDictionary entry;
    entry.id = "en-en";
    entry.name = "Fixture";
    const auto write = [&] {
        const auto bytes = zip(files);
        save(archive, bytes);
        entry.size = bytes.size();
        entry.sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    };
    write();
    QString error;
    auto wrong = entry;
    wrong.sha256[0] = char(wrong.sha256.at(0) ^ 1);
    require(!DictionaryManager::installArchive(root, wrong, archive, &error), "checksum rejected");
    require(!DictionaryManager::installArchive(root, entry, archive, &error, [] { return true; }),
            "cancel rejected");
    require(!QFile::exists(root + "/en-en"), "failed install invisible");
    const auto staging = [&] {
        return QDir(root).entryList({ ".install-*" }, QDir::Hidden | QDir::Dirs);
    };
    require(!DictionaryManager::installArchive(root, entry, archive, &error,
                                               [&] { return !staging().isEmpty(); })
                    && error == strings::get("dictionaries.installation_cancelled")
                    && staging().isEmpty(),
            "Cancellation during extraction must discard the staging directory");
    require(!DictionaryManager::installArchive(
                    root, entry, archive, &error,
                    [&] {
                        const auto dirs = staging();
                        return !dirs.isEmpty()
                                && QFile::exists(root + "/" + dirs.first() + "/en-en.idx.kobalt");
                    })
                    && error == strings::get("dictionaries.installation_cancelled")
                    && staging().isEmpty() && !QFile::exists(root + "/en-en"),
            "Cancellation during inflection indexing must discard the staged dictionary");
    DictionaryManager otherReader(root, std::make_unique<Empty>());
    require(!otherReader.installed(entry.id), "Fresh directory already has the dictionary");
    require(DictionaryManager::installArchive(root, entry, archive, &error), qPrintable(error));
    require(otherReader.installed(entry.id), "An open reader missed the installed dictionary");
    StarDict dictionary;
    require(dictionary.open(root + "/en-en", "en-en", &error), qPrintable(error));
    require(dictionary.lookup("cat").html.toUtf8() == first, "cross-chunk definition");
    require(dictionary.lookup("cat").source
                    == QString::fromUtf8("WordNet 3.0 · English Wiktionary"),
            "Lookup source summary must name projects once and omit license and import details");
    require(dictionary.lookup("absent").source == dictionary.lookup("cat").source,
            "Missing definitions retain their dictionary source summary");
    const QDir installed(root + "/en-en");
    for (const auto *name : { "README.txt", "notes.txt", "LICENSE", "ATTRIBUTION" })
        require(!installed.exists(name), "Dictionary notices must not appear as documents");
    QFile notices(installed.filePath("notices.json"));
    require(notices.open(QIODevice::ReadOnly), "Open dictionary notices");
    const auto metadata = QJsonDocument::fromJson(notices.readAll()).object();
    notices.close();
    require(metadata.value("license").toString().toUtf8() == files["LICENSE"]
                    && metadata.value("attribution").toString().toUtf8() == files["ATTRIBUTION"],
            "Preserve the complete license and attribution in dictionary metadata");
    require(notices.remove(), "Simulate an older installation with separate credits");
    save(root + "/en-en/ATTRIBUTION",
         "It is built from the following sources:\n  * custom: A <credit> & partner\n");
    StarDict escaped;
    require(escaped.open(root + "/en-en", "en-en", &error)
                    && escaped.lookup("cat").source == "A &lt;credit&gt; &amp; partner",
            "Source summaries must preserve unknown project names and escape markup");
    save(root + "/en-en/ATTRIBUTION", files["ATTRIBUTION"]);
    require(dictionary.lookup("CAT").html.toUtf8() == second,
            "exact spelling beats folded acronym");
    require(dictionary.lookup("Cat").html.toUtf8() == second, "ASCII fold fallback");
    require(dictionary.lookup("cats").html.toUtf8() == first, "inflection index");
    require(dictionary.lookup("word").html.toUtf8() == second, "Unicode definition");
    require(dictionary.lookup("absent").html.isEmpty(), "missing word");
    {
        DictionaryManager manager(root, std::make_unique<Empty>());
        require(manager.installed("en-en") && manager.choices().size() == 1, "installed catalog");
        qint64 installedBytes = 0;
        for (const auto &file :
             QDir(root + "/en-en").entryInfoList(QDir::Files | QDir::NoDotAndDotDot))
            installedBytes += file.size();
        require(manager.installedSizes().value("en-en") == installedBytes && installedBytes > 0
                        && installedBytes != entry.size,
                "installed storage includes extracted files and generated indexes, not ZIP bytes");
        require(manager.availableBytes() >= 0,
                "free storage is available on the dictionary filesystem");
        require(manager.selectedDictionary("book").isEmpty(), "no session choice before selection");
        manager.setLanguage("en-US");
        require(manager.lookup("book", "cat").dictionaryId == "downloaded:en-en",
                "automatic book-language dictionary");
        require(manager.selectedDictionary("book").isEmpty(),
                "automatic choice is not a session override");
        int updates = 0;
        QObject::connect(&manager, &DictionaryManager::changed, [&] { ++updates; });
        require(manager.select("book", "downloaded:en-en", &error), "selection");
        require(manager.selectedDictionary("book") == "en-en" && updates == 1,
                "explicit session choice emits a change");
        require(manager.transfer().id.isEmpty(), "idle manager reports no active transfer");
        require(manager.lookup("book", "cats").html.toUtf8() == first, "manager lookup");
    }
    {
        DictionaryManager manager(root, std::make_unique<Empty>());
        require(manager.lookup("book", "cat").html.toUtf8() == first,
                "new manager chooses automatically without a saved selection");
        require(!manager.remove("../elsewhere", &error), "unsafe remove");
        // Removing deletes files on a worker thread. A screen that takes input
        // on the main thread does not wait for the deletion.
        QStringList violations;
        mainthread::setViolationHandler(
                [&](const char *operation) { violations.append(QString::fromLatin1(operation)); });
        {
            mainthread::Interaction screen([] { return true; });
            require(manager.remove("en-en", &error), "remove");
        }
        mainthread::setViolationHandler({});
        require(violations.isEmpty(),
                qPrintable("Removing a dictionary blocked the main thread: "
                           + violations.join(", ")));
        // The result is queued back to the main thread, so it cannot arrive
        // before remove() returns.
        require(manager.status() != strings::get("dictionaries.dictionary_removed"),
                "The dictionary was removed on the main thread");
        require(!manager.installed("en-en") && !manager.remove("en-en", &error),
                "A dictionary being removed still counted as installed");
        require(otherReader.removingIds().contains(entry.id) && !otherReader.installed(entry.id),
                "Another reader offered a dictionary during removal");
        QElapsedTimer timer;
        timer.start();
        while (manager.removingIds().contains(entry.id) && timer.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        require(!QFileInfo::exists(root + "/en-en") && !otherReader.installed(entry.id)
                        && otherReader.removingIds().isEmpty()
                        && manager.status() == strings::get("dictionaries.dictionary_removed"),
                "The removal did not finish and report back");
        require(manager.choices().isEmpty() && !manager.installed("en-en"), "removed catalog");
        require(manager.installedSizes().isEmpty() && manager.selectedDictionary("book").isEmpty(),
                "removed dictionary has no storage or default badge");
    }
    {
        // A removal can stop halfway, here at a folder that cannot be changed.
        // The files that are left must not block a new installation.
        require(DictionaryManager::installArchive(root, entry, archive, &error), qPrintable(error));
        const auto locked = [&](const QString &directory, QFile::Permissions extra) {
            return QFile::setPermissions(root + '/' + directory + "/locked",
                                         QFile::ReadOwner | QFile::ExeOwner | extra);
        };
        QFile left(root + "/en-en/locked/left");
        require(QDir(root + "/en-en").mkdir("locked") && left.open(QIODevice::WriteOnly)
                        && locked("en-en", {}),
                "Create a folder that stops the removal");
        left.close();
        DictionaryManager manager(root, std::make_unique<Empty>());
        require(manager.remove("en-en", &error), qPrintable(error));
        QElapsedTimer timer;
        timer.start();
        while (manager.removingIds().contains(entry.id) && timer.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        require(!manager.installed("en-en"), "A partly removed dictionary counted as installed");
        if (!locked(".remove-en-en/kobalt-dictionary", QFile::WriteOwner))
            locked("en-en", QFile::WriteOwner);
        require(DictionaryManager::installArchive(root, entry, archive, &error)
                        && manager.installed("en-en"),
                "An interrupted removal blocked a new installation");
        require(!QFileInfo::exists(root + "/.remove-en-en"),
                "The installation kept the files of the interrupted removal");
        require(QDir(root + "/en-en").removeRecursively(), "Remove the dictionary fixture");
    }
    {
        QFile backup(root + "/.remove-en-en/kobalt-dictionary/own.ifo");
        require(QDir(root).mkpath(".remove-en-en/kobalt-dictionary")
                        && backup.open(QIODevice::WriteOnly),
                "Create a hidden backup");
        backup.close();
        require(DictionaryManager::installArchive(root, entry, archive, &error) && backup.exists(),
                "Installing a dictionary deleted a backup");
        DictionaryManager manager(root, std::make_unique<Empty>());
        require(manager.remove(entry.id, &error), qPrintable(error));
        QElapsedTimer timer;
        timer.start();
        while (manager.removingIds().contains(entry.id) && timer.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        require(!QFileInfo::exists(root + "/en-en") && backup.exists(),
                "Removing a dictionary failed or deleted a backup");
    }
    {
        // Readers can put their own dictionaries in the same folder, under any name.
        QFile own(root + "/en-en/own.ifo");
        require(QDir(root).mkdir("en-en") && own.open(QIODevice::WriteOnly),
                "Create a custom dictionary");
        own.close();
        require(!DictionaryManager::installArchive(root, entry, archive, &error) && own.exists(),
                "An installation replaced a custom dictionary");
        require(QDir(root + "/en-en").removeRecursively(), "Remove the custom dictionary");
    }
    {
        const auto orderedRoot = temp.path() + "/ordered";
        const QStringList ids{ "en-en", "en-fr", "en-ar", "ar-en", "ar-ar" };
        for (const auto &id : ids) {
            require(QDir().mkpath(orderedRoot + "/" + id), "make installed marker directory");
            save(orderedRoot + "/" + id + "/installed.json", "{\"id\":\"" + id.toUtf8() + "\"}");
        }
        DictionaryManager manager(orderedRoot, std::make_unique<NativeChoice>());
        manager.setLanguage(" EN_us ");
        const auto choices = manager.choices();
        const QStringList expected{ "downloaded:en-en", "downloaded:en-ar", "downloaded:en-fr",
                                    "native",           "downloaded:ar-ar", "downloaded:ar-en" };
        require(choices.size() == expected.size(), "all installed choices included once");
        for (int i = 0; i < choices.size(); ++i)
            require(choices[i].id == expected[i],
                    "book mono, translations, fallback, other languages");
        require(choices[0].language == "en" && !choices[0].fallback && choices[3].fallback,
                "lookup grouping metadata");
        manager.setLanguage("zz");
        require(manager.choices().first().id == "native",
                "unknown language prefers platform dictionary");
        manager.setLanguage(QString());
        require(manager.choices().first().id == "native",
                "empty language prefers platform dictionary");
        require(DictionaryManager::languageName("cs-CZ") == "Czech", "English language names");
        require(DictionaryManager::languageName("zz") == "zz",
                "unknown language names keep their code");
    }
    require(DictionaryManager::installArchive(root, entry, archive, &error),
            "reinstall session fixture");
    {
        const QByteArray oldSelection("{\"book\":\"native\"}");
        save(root + "/selection.json", oldSelection);
        DictionaryManager manager(root, std::make_unique<NativeChoice>());
        manager.setLanguage("en");
        require(manager.lookup("book", "cat").dictionaryId == "downloaded:en-en",
                "ignore legacy selection file");
        require(manager.select("book", "native", &error), "select native session dictionary");
        require(manager.lookup("book", "cat").dictionaryId == "native",
                "session selection overrides automatic rule");
        require(manager.lookup("book", "cat").dictionaryId == "native",
                "session selection holds on later lookup");
        require(manager.lookup("another-book", "cat").dictionaryId == "downloaded:en-en",
                "other book has no session override");
        QFile oldFile(root + "/selection.json");
        require(oldFile.open(QIODevice::ReadOnly) && oldFile.readAll() == oldSelection,
                "legacy selection file never written");
        require(manager.select("book", "downloaded:en-en", &error),
                "select downloaded session dictionary");
        require(manager.remove("en-en", &error), "remove session dictionary");
        require(manager.lookup("book", "cat").dictionaryId == "native",
                "removing session choice restores preference rule");
    }
    require(DictionaryManager::installArchive(root, entry, archive, &error),
            "reinstall fresh-manager fixture");
    {
        DictionaryManager manager(root, std::make_unique<NativeChoice>());
        manager.setLanguage("en");
        require(manager.lookup("book", "cat").dictionaryId == "downloaded:en-en",
                "fresh manager discards session choice");
        require(manager.remove("en-en", &error), "remove fresh-manager fixture");
    }
    require(!QFile::exists(temp.path() + "/new-root/selection.json"),
            "no selection file created for native choice");
    files.remove("en-en.syn");
    write();
    require(!DictionaryManager::installArchive(root, entry, archive, &error),
            "missing declared inflections rejected");
    files["en-en.syn"] = syn;
    files["en-en.idx"] = idx;
    files["en-en.idx"][7] = char(0xff);
    write();
    require(!DictionaryManager::installArchive(root, entry, archive, &error),
            "out of bounds index rejected");
    require(!QFile::exists(root + "/en-en") && staging().isEmpty(),
            "Invalid dictionary left installation files behind");
    if (argc == 2) {
        const auto path = QString::fromLocal8Bit(argv[1]);
        const auto id = QFileInfo(path).completeBaseName();
        const auto directory = temp.path() + "/catalog";
        DictionaryManager manager(directory, std::make_unique<Empty>(), nullptr, [&] {
            return std::make_unique<DownloadNetwork>([&](BufferedDownload &reply) {
                reply.archive.setFileName(path);
                require(reply.archive.open(QIODevice::ReadOnly), "Open catalog ZIP");
                reply.deliver(reply.archive.size());
                reply.complete();
            });
        });
        QEventLoop loop;
        QElapsedTimer installation;
        QObject::connect(&manager, &DictionaryManager::changed, &loop, [&] {
            if (!manager.busy())
                loop.quit();
        });
        DictionaryTransfer previous;
        QSet<DictionaryTransfer::Phase> partial;
        QObject::connect(&manager, &DictionaryManager::progressChanged, &loop, [&] {
            const auto transfer = manager.transfer();
            require(transfer.completed >= 0 && transfer.completed <= transfer.total
                            && transfer.total > 0,
                    "Progress outside current phase");
            if (previous.phase == transfer.phase) {
                require(transfer.completed > previous.completed,
                        "Progress did not advance within the phase");
            } else {
                require(transfer.phase == previous.phase + 1 && transfer.completed == 0,
                        "Each installation step must start with an empty progress circle");
            }
            if (transfer.phase == DictionaryTransfer::Extracting && !installation.isValid())
                installation.start();
            if (transfer.completed > 0 && transfer.completed < transfer.total)
                partial.insert(transfer.phase);
            previous = transfer;
        });
        manager.download(id);
        require(manager.busy(), "Use a catalog ZIP named after its dictionary ID");
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        loop.exec();
        require(manager.transfer().result == DictionaryDownloadResult::Installed,
                qPrintable(manager.status()));
        require(installation.isValid() && previous.phase == DictionaryTransfer::Indexing
                        && manager.installed(id),
                "Missing install transition");
        if (id == "en-en")
            require(partial.contains(DictionaryTransfer::Extracting)
                            && partial.contains(DictionaryTransfer::Indexing),
                    "The English dictionary must show progress during both installation steps");
        require(QDir(directory).entryList(QDir::Hidden | QDir::AllEntries | QDir::NoDotAndDotDot)
                        == QStringList{ id },
                "Successful installation left temporary files behind");
        qInfo() << id << "installation took" << installation.elapsed() << "ms";
        const auto installed = directory + "/" + id;
        StarDict real;
        require(real.open(installed, id, &error), qPrintable(error));
        QFile index(installed + "/" + id + ".idx");
        require(index.open(QIODevice::ReadOnly), "Catalog index");
        const auto head = index.read(264).split('\0').first();
        require(!real.lookup(QString::fromUtf8(head)).html.isEmpty(), "Catalog lookup");
        if (id == "pl-pl") {
            const auto wall = real.lookup("ściana").html;
            require(!wall.isEmpty() && real.lookup("Ściana").html == wall
                            && real.lookup("Ścianą").html == wall,
                    "Polish catalogue headword and inflection must match after capitalization");
        }
    }
    qInfo("PASS: checksums, cancellation, atomic install, compressed lookup, inflections, Unicode, selection, removal, malformed indexes");
}
