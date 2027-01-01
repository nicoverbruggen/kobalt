#include "stardict.h"
#include "support/main_thread.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "storage/reader_storage.h"
#include "support/strings.h"
#include <QFile>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QtEndian>
#include <QMap>
#include <QStringList>
#include <QSaveFile>
#include <zlib.h>
#include <cstring>
#include <algorithm>

namespace kobalt {
namespace {
QString sourceSummary(const QString &attribution)
{
    QStringList sources;
    bool inSources = false;
    for (auto line : attribution.split('\n')) {
        line = line.trimmed();
        if (line == "It is built from the following sources:") {
            inSources = true;
            continue;
        }
        if (inSources && line.startsWith("-- "))
            break;
        if (!inSources || !line.startsWith("* "))
            continue;
        const int colon = line.indexOf(':', 2);
        if (colon < 0)
            continue;
        const auto id = line.mid(2, colon - 2).trimmed();
        auto name = line.mid(colon + 1).simplified();
        // Keep the originating project, rather than the archive's import path.
        name = name.section(", via ", 0, 0).section(" via ", 0, 0).trimmed();
        if (id == "pwn30")
            name = "WordNet 3.0";
        if (!name.isEmpty() && !sources.contains(name))
            sources.append(name);
    }
    return sources.join(QString::fromUtf8(" · "));
}

quint32 be32(const char *p)
{
    return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(p));
}

quint16 le16(const char *p)
{
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(p));
}

quint32 le32(const char *p)
{
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(p));
}

QByteArray fold(QByteArray text)
{
    for (auto &c : text)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return text;
}

int compare(const QByteArray &a, const QByteArray &b)
{
    const int primary = std::strcmp(fold(a).constData(), fold(b).constData());
    return primary ? primary : std::strcmp(a.constData(), b.constData());
}

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}

struct Mapped
{
    QFile file;
    uchar *bytes = nullptr;

    explicit Mapped(const QString &path) : file(path)
    {
        if (file.open(QIODevice::ReadOnly) && file.size() > 0)
            bytes = file.map(0, file.size());
    }

    ~Mapped()
    {
        if (bytes)
            file.unmap(bytes);
    }
};

QString bodyPath(const QString &prefix)
{
    const auto compressed = prefix + ".dict.dz";
    return QFile::exists(compressed) ? compressed : prefix + ".dict";
}

constexpr int maxDefinitionBytes = 4 * 1024 * 1024;

struct Body
{
    QFile file;
    QVector<quint32> chunks;
    int chunkBytes = 0;
    quint32 length = 0;

    bool open(const QString &path)
    {
        file.setFileName(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        if (!path.endsWith(".dz")) {
            if (file.size() <= 0 || file.size() > 0xffffffffLL)
                return false;
            length = file.size();
            return true;
        }
        const auto header = file.read(12);
        if (header.size() != 12 || uchar(header[0]) != 31 || uchar(header[1]) != 139
            || header[2] != 8 || (uchar(header[3]) & ~quint8(4 | 8 | 16)) || !(header[3] & 4))
            return false;
        const auto extra = file.read(le16(header.constData() + 10));
        if (extra.size() != le16(header.constData() + 10))
            return false;
        QVector<quint16> sizes;
        for (int at = 0; at + 4 <= extra.size();) {
            const int size = le16(extra.constData() + at + 2);
            if (at + 4 + size > extra.size())
                return false;
            if (extra.mid(at, 2) == "RA") {
                if (!sizes.isEmpty() || size < 6 || le16(extra.constData() + at + 4) != 1)
                    return false;
                chunkBytes = le16(extra.constData() + at + 6);
                const int count = le16(extra.constData() + at + 8);
                if (!chunkBytes || !count || size != 6 + count * 2)
                    return false;
                for (int i = 0; i < count; ++i)
                    sizes.append(le16(extra.constData() + at + 10 + i * 2));
            }
            at += 4 + size;
        }
        for (int flag : { 8, 16 })
            if (header[3] & flag) {
                bool ended = false;
                for (int i = 0; i < 4096; ++i) {
                    char c;
                    if (!file.getChar(&c))
                        return false;
                    if (!c) {
                        ended = true;
                        break;
                    }
                }
                if (!ended)
                    return false;
            }
        quint64 offset = file.pos();
        for (int size : sizes) {
            if (!size || offset > 0xffffffffULL)
                return false;
            chunks.append(offset);
            offset += size;
        }
        const auto footerOffset = quint64(file.size() - 8);
        if (chunks.isEmpty() || offset > footerOffset)
            return false;
        chunks.append(offset);
        if (!file.seek(file.size() - 4))
            return false;
        const auto footer = file.read(4);
        if (footer.size() != 4)
            return false;
        length = le32(footer.constData());
        if (length <= quint64(sizes.size() - 1) * chunkBytes
            || length > quint64(sizes.size()) * chunkBytes)
            return false;
        // Without a separate final block, the last indexed chunk must end the stream.
        return offset < footerOffset || !read(length - 1, 1, true).isEmpty();
    }

    QByteArray read(quint32 offset, quint32 size, bool requireStreamEnd = false)
    {
        if (!size || size > quint32(maxDefinitionBytes) || quint64(offset) + size > length)
            return {};
        if (chunks.isEmpty()) {
            if (!file.seek(offset))
                return {};
            const auto bytes = file.read(size);
            return bytes.size() == int(size) ? bytes : QByteArray();
        }
        QByteArray result;
        const quint32 end = offset + size;
        for (quint32 index = offset / chunkBytes; index <= (end - 1) / chunkBytes; ++index) {
            if (!file.seek(chunks[index]))
                return {};
            auto input = file.read(chunks[index + 1] - chunks[index]);
            QByteArray output(chunkBytes + 1, '\0');
            z_stream stream{};
            if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
                return {};
            stream.next_in = reinterpret_cast<Bytef *>(input.data());
            stream.avail_in = input.size();
            stream.next_out = reinterpret_cast<Bytef *>(output.data());
            stream.avail_out = output.size();
            const int status = inflate(&stream, Z_SYNC_FLUSH);
            const auto count = stream.total_out;
            const auto left = stream.avail_in;
            inflateEnd(&stream);
            const quint32 expected = qMin<quint32>(chunkBytes, length - index * chunkBytes);
            if ((status != Z_STREAM_END
                 && (requireStreamEnd || (status != Z_OK && status != Z_BUF_ERROR)))
                || left || count != expected)
                return {};
            const quint32 start = qMax(offset, index * chunkBytes) - index * chunkBytes;
            const quint32 take =
                    qMin(end, index * chunkBytes + expected) - index * chunkBytes - start;
            result.append(output.constData() + start, take);
        }
        return result;
    }
};

// Cache only content errors. Failed reads, writes and cancellation must remain retryable.
bool invalid(bool &malformed, const QFile &source, QString *error, const QString &reason)
{
    malformed = source.error() == QFile::NoError;
    return fail(error, reason);
}

bool index(const QString &path, int suffix, quint32 bodyLength, quint32 wordCount, QString *error,
           const std::function<bool()> &cancelled, quint32 expectedCount, bool &malformed,
           const std::function<void(quint32)> &progress, quint64 expectedSize = 0)
{
    QFile file(path);
    mainthread::BlockingOperation blockingOperation("dictionary-index-write");
    QSaveFile positions(path + ".kobalt");
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, strings::get("dictionaries.cannot_read_dictionary_index"));
    if (suffix == 8) {
        const auto size = file.size();
        if (size <= 0 || file.error() != QFile::NoError)
            return fail(error, strings::get("dictionaries.cannot_read_dictionary_index"));
        if (quint64(size) != expectedSize)
            return invalid(malformed, file, error,
                           strings::get("dictionaries.stardict_index_size_differs"));
    }
    if (!positions.open(QIODevice::WriteOnly))
        return fail(error, strings::get("dictionaries.cannot_read_dictionary_index"));
    QByteArray previous;
    quint32 count = 0;
    while (!file.atEnd()) {
        if (cancelled && cancelled())
            return fail(error, strings::get("dictionaries.installation_cancelled"));
        if (progress && count % 4096 == 0)
            progress(count);
        const qint64 position = file.pos();
        if (position > 0xffffffffLL)
            return invalid(malformed, file, error,
                           strings::get("dictionaries.dictionary_index_is_too_large"));
        QByteArray word;
        bool ended = false;
        for (int i = 0; i < 256; ++i) {
            char c;
            if (!file.getChar(&c))
                return invalid(malformed, file, error,
                               strings::get("dictionaries.invalid_stardict_index"));
            if (!c) {
                ended = true;
                break;
            }
            word.append(c);
        }
        const auto value = file.read(suffix);
        if (!ended || word.isEmpty() || QString::fromUtf8(word).toUtf8() != word
            || value.size() != suffix || (!previous.isEmpty() && compare(previous, word) > 0))
            return invalid(malformed, file, error,
                           strings::get("dictionaries.invalid_stardict_index"));
        if (suffix == 8
                    ? quint64(be32(value.constData())) + be32(value.constData() + 4) > bodyLength
                    : be32(value.constData()) >= wordCount)
            return invalid(malformed, file, error,
                           strings::get("dictionaries.dictionary_index_points_outside_its_data"));
        char bytes[4];
        qToBigEndian<quint32>(position, reinterpret_cast<uchar *>(bytes));
        if (positions.write(bytes, 4) != 4)
            return fail(error, strings::get("dictionaries.cannot_save_dictionary_index"));
        previous = word;
        ++count;
    }
    if (file.error() != QFile::NoError)
        return fail(error, strings::get("dictionaries.cannot_read_dictionary_index"));
    if (count != expectedCount)
        return invalid(malformed, file, error,
                       strings::get("dictionaries.stardict_word_count_differs_from_its_index"));
    if (!positions.commit())
        return fail(error, strings::get("dictionaries.cannot_save_dictionary_index"));
    return true;
}

// Books can use curly apostrophes, split accents, ligatures or invisible
// characters in a word that a dictionary lists in its plain form.
QString plainSpelling(const QString &word)
{
    auto plain = word.normalized(QString::NormalizationForm_KC);
    plain.replace(QChar(0x2018), QLatin1Char('\'')).replace(QChar(0x2019), QLatin1Char('\''));
    for (const ushort invisible : { 0x00ad, 0x200b, 0x2060, 0xfeff })
        plain.remove(QChar(invisible));
    return plain;
}

// The first entry with this spelling, or the first one that differs only in ASCII case.
enum class Case { Exact, Folded };

qint64 find(Mapped &offsets, QFile &indexFile, const QByteArray &word, Case match)
{
    const bool exact = match == Case::Exact;
    const auto wanted = fold(word);
    qint64 low = 0, high = offsets.file.size() / 4;
    while (low < high) {
        const auto middle = low + (high - low) / 2;
        if (!indexFile.seek(be32(reinterpret_cast<char *>(offsets.bytes) + middle * 4)))
            return -1;
        const auto line = indexFile.read(264);
        const int zero = line.indexOf('\0');
        if (zero <= 0)
            return -1;
        const auto candidate = line.left(zero);
        const int order = exact ? compare(candidate, word)
                                : std::strcmp(fold(candidate).constData(), wanted.constData());
        if (order < 0)
            low = middle + 1;
        else
            high = middle;
    }
    if (low >= offsets.file.size() / 4
        || !indexFile.seek(be32(reinterpret_cast<char *>(offsets.bytes) + low * 4)))
        return -1;
    const auto line = indexFile.read(264);
    const int zero = line.indexOf('\0');
    return zero > 0 && (exact ? line.left(zero) == word : fold(line.left(zero)) == wanted) ? low
                                                                                           : -1;
}

// The line of entry `number`: its word, a null byte and its numbers.
QByteArray readEntry(Mapped &offsets, QFile &indexFile, qint64 number)
{
    if (number < 0 || number >= offsets.file.size() / 4
        || !indexFile.seek(be32(reinterpret_cast<char *>(offsets.bytes) + number * 4)))
        return {};
    return indexFile.read(264);
}

// Every entry with the spelling that find() chooses. The index is sorted, so
// they follow each other.
QVector<qint64> findAll(Mapped &offsets, QFile &indexFile, const QByteArray &word, Case match)
{
    constexpr int maxEntries = 32;
    QVector<qint64> entries;
    const auto first = find(offsets, indexFile, word, match);
    if (first < 0)
        return entries;
    const auto spelling = [&](qint64 number) {
        const auto line = readEntry(offsets, indexFile, number);
        return line.left(qMax(0, line.indexOf('\0')));
    };
    const auto chosen = spelling(first);
    do {
        entries.append(first + entries.size());
    } while (entries.size() < maxEntries && !chosen.isEmpty()
             && spelling(first + entries.size()) == chosen);
    return entries;
}
} // namespace

struct StarDict::Data
{
    QString id, name, source;
    Body body;
    QFile idx, syn;
    std::unique_ptr<Mapped> words, synonyms;
};

StarDict::StarDict() = default;
StarDict::~StarDict() = default;

static bool prepareFiles(const QString &directory, const QString &id, QString *error,
                         bool &malformed, const std::function<bool()> &cancelled,
                         const std::function<void(qint64, qint64)> &progress)
{
    const auto prefix = QDir(directory).filePath(id);
    QFile ifo(prefix + ".ifo");
    if (!ifo.open(QIODevice::ReadOnly) || ifo.size() > 65536)
        return fail(error, strings::get("dictionaries.missing_stardict_metadata"));
    const auto text = ifo.readAll();
    if (ifo.error() != QFile::NoError)
        return fail(error, strings::get("dictionaries.missing_stardict_metadata"));
    if (!text.startsWith("StarDict's dict ifo file\n"))
        return invalid(malformed, ifo, error,
                       strings::get("dictionaries.invalid_stardict_metadata"));
    QMap<QByteArray, QByteArray> values;
    for (const auto &line : text.split('\n')) {
        int at = line.indexOf('=');
        if (at > 0)
            values[line.left(at)] = line.mid(at + 1).trimmed();
    }
    bool valid = false;
    const quint32 words = values["wordcount"].toUInt(&valid);
    const auto version = values.value("version");
    if (!valid || !words || (version != "2.4.2" && version != "3.0.0")
        || values.value("idxoffsetbits", "32") != "32" || values["sametypesequence"] != "h")
        return invalid(malformed, ifo, error,
                       strings::get("dictionaries.unsupported_stardict_format"));
    const auto indexSize = values["idxfilesize"].toULongLong(&valid);
    if (!valid)
        return invalid(malformed, ifo, error,
                       strings::get("dictionaries.stardict_index_size_differs"));
    Body body;
    const auto path = bodyPath(prefix);
    if (!body.open(path)) {
        malformed = body.file.isOpen() && body.file.error() == QFile::NoError;
        return fail(error,
                    path.endsWith(".dz")
                            ? strings::get("dictionaries.invalid_dictzip_data")
                            : strings::get("dictionaries.dictionary_definition_is_damaged"));
    }
    const quint32 synonyms = values.value("synwordcount", "0").toUInt(&valid);
    const bool hasSynonyms = QFile::exists(prefix + ".syn");
    if (synonyms && !hasSynonyms)
        return fail(error, strings::get("dictionaries.missing_stardict_inflection_index"));
    if (!valid)
        return invalid(malformed, ifo, error,
                       strings::get("dictionaries.missing_stardict_inflection_index"));
    const qint64 total = qint64(words) + synonyms;
    if (!index(
                prefix + ".idx", 8, body.length, words, error, cancelled, words, malformed,
                [&](quint32 count) {
                    if (progress)
                        progress(count, total);
                },
                indexSize))
        return false;
    if (hasSynonyms
        && !index(prefix + ".syn", 4, body.length, words, error, cancelled, synonyms, malformed,
                  [&](quint32 count) {
                      if (progress)
                          progress(qint64(words) + count, total);
                  }))
        return false;
    return true;
}

bool StarDict::prepare(const QString &directory, const QString &id, QString *error,
                       const std::function<bool()> &cancelled,
                       const std::function<void(qint64, qint64)> &progress)
{
    bool malformed = false;
    return prepareFiles(directory, id, error, malformed, cancelled, progress);
}

bool StarDict::open(const QString &directory, const QString &id, QString *error)
{
    data.reset();
    auto next = std::make_unique<Data>();
    next->id = id;
    next->name = id;
    const auto prefix = QDir(directory).filePath(id);
    next->idx.setFileName(prefix + ".idx");
    next->syn.setFileName(prefix + ".syn");
    next->words = std::make_unique<Mapped>(prefix + ".idx.kobalt");
    if (!next->words->bytes || next->words->file.size() % 4 || !next->idx.open(QIODevice::ReadOnly)
        || !next->body.open(bodyPath(prefix)))
        return fail(error, strings::get("dictionaries.installed_dictionary_is_damaged"));
    if (next->syn.exists() && next->syn.size() > 0) {
        next->synonyms = std::make_unique<Mapped>(prefix + ".syn.kobalt");
        if (!next->synonyms->bytes || next->synonyms->file.size() % 4
            || !next->syn.open(QIODevice::ReadOnly))
            return fail(error, strings::get("dictionaries.installed_inflection_index_is_damaged"));
    }
    // Two 1 MiB notices can expand to six bytes per character when JSON escapes them.
    const auto notices = storage::readJsonFile(QDir(directory).filePath("notices.json"),
                                               12 * 1024 * 1024 + 1024);
    auto attribution = notices.object.value("attribution").toString().left(65536);
    if (notices.status == storage::ReadStatus::Missing) {
        QFile credits(QDir(directory).filePath("ATTRIBUTION"));
        if (credits.open(QIODevice::ReadOnly))
            attribution = QString::fromUtf8(credits.read(65536));
    }
    next->source = sourceSummary(attribution).toHtmlEscaped();
    data = std::move(next);
    return true;
}

DictionaryResult StarDict::lookup(const QString &word)
{
    DictionaryResult result;
    result.word = word;
    if (!data) {
        result.error = strings::get("dictionaries.no_dictionary_installed");
        return result;
    }
    result.received = true;
    result.dictionary = data->name;
    result.dictionaryId = dictionaryIds::downloaded + data->id;
    result.source = data->source;
    // The entries for a word, or for the headwords an inflection points to. The
    // spelling in the book comes first in both, so “set” does not resolve to
    // “SET”, and the inflection “aids” of “aid” does not resolve to “AIDS”.
    const auto matching = [&](const QByteArray &query, Case match) {
        auto entries = findAll(*data->words, data->idx, query, match);
        if (!entries.isEmpty() || !data->synonyms)
            return entries;
        for (const auto synonym : findAll(*data->synonyms, data->syn, query, match)) {
            const auto line = readEntry(*data->synonyms, data->syn, synonym);
            const int zero = line.indexOf('\0');
            if (zero <= 0 || zero + 5 > line.size())
                break;
            const qint64 entry = be32(line.constData() + zero + 1);
            if (!entries.contains(entry))
                entries.append(entry);
        }
        return entries;
    };
    const auto resolve = [&](const QByteArray &query) {
        const auto entries = matching(query, Case::Exact);
        return entries.isEmpty() ? matching(query, Case::Folded) : entries;
    };
    const auto query = word.toUtf8();
    auto entries = resolve(query);
    if (entries.isEmpty()) {
        // StarDict sorts with ASCII folding. Retry the query without changing the index order.
        const auto lower = word.toLower().toUtf8();
        if (lower != fold(query))
            entries = resolve(lower);
    }
    if (entries.isEmpty()) {
        const auto plain = plainSpelling(word);
        if (plain != word) {
            entries = resolve(plain.toUtf8());
            if (entries.isEmpty())
                entries = resolve(plain.toLower().toUtf8());
        }
    }
    QByteArray html;
    for (const auto number : entries) {
        const auto entry = readEntry(*data->words, data->idx, number);
        const int zero = entry.indexOf('\0');
        if (zero <= 0 || zero + 9 > entry.size()) {
            result.error = strings::get("dictionaries.dictionary_index_is_damaged");
            return result;
        }
        const auto body = data->body.read(be32(entry.constData() + zero + 1),
                                          be32(entry.constData() + zero + 5));
        if (html.isEmpty() && body.isEmpty()) {
            result.error = strings::get("dictionaries.dictionary_definition_is_damaged");
            return result;
        }
        if (!html.isEmpty()) {
            // Keep the entries before a damaged one. Together they can take as
            // much space as one definition.
            if (body.isEmpty() || html.size() + body.size() > maxDefinitionBytes)
                break;
            html += "<hr/>";
        }
        html += body;
    }
    result.html = QString::fromUtf8(html);
    return result;
}

namespace {
struct PendingIndex
{
    QString file;
    QByteArray fingerprint;
};

QByteArray fingerprint(const QString &file)
{
    const auto prefix = file.left(file.size() - 4);
    const auto body = bodyPath(prefix);
    QByteArray result;
    if (body.endsWith(".dict"))
        result = "plain\n";
    for (const auto &path : { file, prefix + ".idx", body, prefix + ".syn" }) {
        const QFileInfo source(path);
        result += QByteArray::number(source.size()) + ':'
                + QByteArray::number(source.lastModified().toMSecsSinceEpoch()) + '\n';
    }
    return result;
}

bool matches(const QString &path, const QByteArray &expected)
{
    QFile record(path);
    return record.open(QIODevice::ReadOnly) && record.size() == expected.size()
            && record.readAll() == expected;
}

void prepareFolder(const QString &directory, const std::function<bool()> &cancelled,
                   const std::function<void(const QStringList &)> &publish)
{
    DiagnosticOperation scan("dictionary-scan");
    mainthread::BlockingOperation operation("dictionary-index-write");
    QDirIterator files(directory, { "*.ifo" }, QDir::Files | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    QVector<PendingIndex> pending;
    QStringList ready;
    int checked = 0;
    while (files.hasNext() && checked < 2048) {
        ++checked;
        const auto file = files.next();
        if (cancelled && cancelled())
            return;
        const auto marker = file + ".kobalt-ready";
        const auto prefix = file.left(file.size() - 4);
        const auto stamp = fingerprint(file);
        if (matches(marker, stamp) && QFile::exists(prefix + ".idx.kobalt")
            && (!QFile::exists(prefix + ".syn") || QFile::exists(prefix + ".syn.kobalt"))) {
            ready.append(file);
            continue;
        }
        QFile::remove(marker);
        if (!matches(file + ".kobalt-invalid", "1\n" + stamp))
            pending.append({ file, stamp });
    }
    // Existing choices need not wait for an unrelated dictionary to be indexed.
    if (publish && !ready.isEmpty())
        publish(ready);
    QStringList added;
    for (const auto &item : pending) {
        if (cancelled && cancelled())
            return;
        const QFileInfo info(item.file);
        const auto invalidPath = item.file + ".kobalt-invalid";
        bool malformed = false;
        QString error;
        const bool ok = prepareFiles(info.path(), info.completeBaseName(), &error, malformed,
                                     cancelled, {});
        if (cancelled && cancelled())
            return;
        if (fingerprint(item.file) != item.fingerprint)
            continue;
        if (!ok) {
            diagnostic("dictionary-index-failed", { { "reason", error }, { "invalid", malformed } },
                       DiagnosticSeverity::Warning);
            if (malformed)
                storage::writeFileAtomically(invalidPath, "1\n" + item.fingerprint,
                                             "dictionary-invalid-write");
            continue;
        }
        QFile::remove(invalidPath);
        if (storage::writeFileAtomically(item.file + ".kobalt-ready", item.fingerprint,
                                         "dictionary-ready-write"))
            added.append(item.file);
    }
    if (publish && !added.isEmpty())
        publish(added);
    if (diagnosticsActive())
        diagnostic("dictionary-scan-counts",
                   { { "cached", int(ready.size()) },
                     { "attempted", int(pending.size()) },
                     { "added", int(added.size()) },
                     { "skipped_invalid", int(checked - ready.size() - pending.size()) } },
                   false);
}

bool choiceLess(const DictionaryChoice &a, const DictionaryChoice &b)
{
    const int order = QString::compare(a.name, b.name, Qt::CaseInsensitive);
    return order ? order < 0 : a.id < b.id;
}

QVector<DictionaryChoice> readChoices(const QString &directory, const QStringList &paths,
                                      const std::function<bool()> &cancelled = {})
{
    QVector<DictionaryChoice> entries;
    for (const auto &path : paths) {
        if (cancelled && cancelled())
            return {};
        QFile metadata(path);
        if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > 65536)
            continue;
        QString name, language;
        for (const auto &line : QString::fromUtf8(metadata.readAll()).split('\n')) {
            if (line.startsWith("bookname="))
                name = line.mid(9).trimmed();
            if (line.startsWith("lang="))
                language = line.mid(5).trimmed();
        }
        const auto relative = QDir(directory).relativeFilePath(path.left(path.size() - 4));
        entries.append({ dictionaryIds::folder + relative,
                         name.isEmpty() ? QFileInfo(path).completeBaseName() : name, language,
                         false });
    }
    std::sort(entries.begin(), entries.end(), choiceLess);
    return entries;
}

} // namespace

void FolderDictionaries::prepare(const QString &directory, const std::function<bool()> &cancelled)
{
    prepareFolder(directory, cancelled, {});
}

FolderDictionaries::FolderDictionaries(QString directory,
                                       std::unique_ptr<DictionaryService> fallback)
    : directory(std::move(directory)), fallback(std::move(fallback))
{
    QDirIterator files(this->directory, { "*.ifo.kobalt-ready" }, QDir::Files | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    QStringList paths;
    while (files.hasNext() && paths.size() < 2048) {
        auto path = files.next();
        path.chop(int(QStringLiteral(".kobalt-ready").size()));
        paths.append(path);
    }
    entries = readChoices(this->directory, paths);
}

FolderDictionaryScan::FolderDictionaryScan(QString directory) : directory(std::move(directory)) { }

FolderDictionaryScan::~FolderDictionaryScan()
{
    cancel();
    wait();
}

void FolderDictionaryScan::startOnce()
{
    if (started || isRunning())
        return;
    started = true;
    request = generation.load();
    start(QThread::LowPriority);
}

void FolderDictionaryScan::cancel()
{
    ++generation;
    started = false;
    entries.clear();
}

void FolderDictionaryScan::run()
{
    const auto stopped = [this] { return request != generation.load(); };
    prepareFolder(directory, stopped, [this, stopped, ticket = request](const QStringList &paths) {
        const auto choices = readChoices(directory, paths, stopped);
        if (stopped() || choices.isEmpty())
            return;
        qt::invoke(
                this,
                [this, ticket, choices] {
                    if (generation.load() != ticket)
                        return;
                    const auto previous = entries.size();
                    entries += choices;
                    if (previous)
                        std::inplace_merge(entries.begin(), entries.begin() + previous,
                                           entries.end(), choiceLess);
                    emit choicesChanged();
                },
                Qt::QueuedConnection);
    });
}

FolderDictionaries::FolderDictionaries(FolderDictionaryScan &scan,
                                       std::unique_ptr<DictionaryService> fallback)
    : directory(scan.directory), entries(scan.entries), fallback(std::move(fallback))
{
    connect(&scan, &FolderDictionaryScan::choicesChanged, this, [this, &scan] {
        entries = scan.entries;
        if (choicesChanged)
            choicesChanged();
    });
}

QVector<DictionaryChoice> FolderDictionaries::choices() const
{
    auto available = fallback ? fallback->choices() : QVector<DictionaryChoice>();
    available += entries;
    return available;
}

bool FolderDictionaries::select(const QString &book, const QString &id, QString *error)
{
    for (const auto &entry : entries) {
        if (entry.id != id)
            continue;
        if (activeId != id) {
            const QFileInfo file(QDir(directory).filePath(
                    dictionaryIds::withoutPrefix(id, dictionaryIds::folder)));
            auto dictionary = std::make_unique<StarDict>();
            if (!dictionary->open(file.path(), file.fileName(), error))
                return false;
            active = std::move(dictionary);
            activeId = id;
        }
        selected.insert(book, id);
        return true;
    }
    if (fallback && fallback->select(book, id, error)) {
        selected.insert(book, id);
        return true;
    }
    return fail(error, strings::get("dictionaries.this_dictionary_is_not_available"));
}

DictionaryResult FolderDictionaries::lookup(const QString &book, const QString &word)
{
    DictionaryResult result;
    result.word = word;
    QString error;
    const auto available = choices();
    const auto id = selected.value(book, available.isEmpty() ? QString() : available.first().id);
    if (fallback && !dictionaryIds::has(id, dictionaryIds::folder))
        return fallback->lookup(book, word);
    if (available.isEmpty()) {
        result.error = strings::get("dictionaries.no_dictionary_installed");
        return result;
    }
    if (!select(book, id, &error)) {
        result.error = error;
        return result;
    }
    result = active->lookup(word);
    result.dictionaryId = id;
    for (const auto &entry : entries)
        if (entry.id == id) {
            result.dictionary = entry.name;
            result.language = entry.language;
            break;
        }
    return result;
}

} // namespace kobalt
