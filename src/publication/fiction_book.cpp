#include "fiction_book.h"
#include "fiction_chapters.h"
#include "local_resources.h"
#include "whole_book_memory.h"
#include "support/document_title.h"
#include "support/strings.h"
#include <QFileInfo>
#include <QCryptographicHash>
#include <cstring>
#include "book_cover.h"
#include <utility>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace kobalt {
namespace {
// Qt 6 does not provide legacy XML codecs on every target. Normalize a declared
// Windows-1251 document once so the shelf and Blaze see identical Unicode.
QByteArray normalizeXml(QByteArray bytes, bool &legacy)
{
    if (bytes.startsWith("\xef\xbb\xbf"))
        bytes.remove(0, 3);
    if (!bytes.startsWith("<?xml"))
        return bytes;
    const auto end = bytes.indexOf("?>");
    if (end < 0 || end > 1024)
        return {};
    static const QRegularExpression encoding(R"(encoding\s*=\s*['"]([^'"]+)['"])",
                                             QRegularExpression::CaseInsensitiveOption);
    const auto match = encoding.match(QString::fromLatin1(bytes.left(end)));
    if (!match.hasMatch())
        return bytes;
    const auto codec = match.captured(1).toLower();
    if (codec == "utf-8" || codec == "utf8") {
        bytes.replace(match.capturedStart(1), match.capturedLength(1), "UTF-8");
        return bytes;
    }
    if (codec != "windows-1251" && codec != "cp1251")
        return {};
    bytes.replace(match.capturedStart(1), match.capturedLength(1), "UTF-8");
    legacy = true;
    return bytes;
}

QByteArray decode1251(const QByteArray &bytes)
{
    static constexpr char16_t special[] = u"ЂЃ‚ѓ„…†‡€‰Љ‹ЊЌЋЏђ‘’“”•–—\ufffd™љ›њќћџ"
                                          u"\u00a0ЎўЈ¤Ґ¦§Ё©Є«¬\u00ad®Ї°±Ііґµ¶·ё№є»јЅѕї";
    static_assert(sizeof(special) / sizeof(char16_t) == 65, "Windows-1251 mapping");
    QString decoded;
    decoded.reserve(bytes.size());
    for (uchar c : bytes) {
        if (c == 0x98)
            return {};
        decoded += QChar(ushort(c < 128 ? c : c < 192 ? special[c - 128] : 0x410 + c - 192));
    }
    return decoded.toUtf8();
}

// Feed Qt in blocks. Hash the exact normalized source, before adding token
// boundaries for Qt (which otherwise collects an entire binary as one string).
class Input final : public QIODevice
{
public:
    Input(QIODevice &file, const QString &name, const BookRequest &request,
          const std::atomic_bool *stop, const QString &legacyName = {})
        : file(file),
          lease(request.lease),
          cancelled(stop),
          zipped(name.endsWith(".fb2.zip", Qt::CaseInsensitive))
    {
        digest.addData(Publication::documentPrefix(name));
        if (!legacyName.isEmpty()) {
            previous = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
            previous->addData(QByteArray("document\0", 9) + legacyName.toUtf8() + '\0');
        }
        if (zipped && !zip.openUnique(file, ".fb2", maxInput))
            return;
        expected = zipped ? zip.size() : file.isSequential() ? -1 : file.size();
        if (expected > maxInput)
            return;
        open(ReadOnly);
    }

    bool isSequential() const override { return true; }

    bool complete() const { return done && !failed && (expected < 0 || count == expected); }

    QByteArray fingerprint() const { return digest.result().toHex(); }

    std::unique_ptr<QCryptographicHash> previous;

    bool prime() { return fill(); }

    // Validate the entire source, including the ZIP CRC, without constructing
    // XML tokens or decoding embedded images on a cache hit.
    bool finishFingerprint()
    {
        while (!done)
            if (!fill(false))
                return false;
        return complete();
    }

    bool windows() const { return legacy; }

    // Qt decodes entities and normalizes CRLF before returning text. Keep
    // serialized widths only for the text that the streaming reader has
    // buffered, so standalone DOM offsets still refer to the original XML.
    const char *textWidths(const QXmlStreamReader &xml)
    {
        if (!xml.isCharacters() || xml.isCDATA())
            return nullptr;
        const int start = consumed;
        const auto text = xml.text();
        for (int i = 0; i < text.size(); ++i)
            consumed += !text.at(i).isLowSurrogate();
        return consumed <= widths.size() ? widths.constData() + start : nullptr;
    }

    QByteArray small;
    qint64 expected = -1;
    qint64 retain = 0;
    int sinceToken = 0;

private:
    // Cap expansion even on systems without a memory sample. This is a
    // sequential input limit, independent of the size of the active layout.
    static constexpr qint64 maxInput = 512 * 1024 * 1024;
    QIODevice &file;
    std::shared_ptr<SourceLease> lease;
    const std::atomic_bool *cancelled;
    bool zipped, legacy = false, done = false, failed = false;
    ZipResource zip;
    QCryptographicHash digest{ QCryptographicHash::Sha256 };
    qint64 count = 0;
    QByteArray pending, tail;
    int offset = 0;

    bool fill(bool tokenize = true)
    {
        QByteArray bytes;
        const bool first = count == 0;
        do {
            if ((lease && lease->revoked()) || (cancelled && cancelled->load()))
                return false;
            const auto part = zipped ? zip.next() : file.read(ResourceCache::blockBytes);
            if ((zipped && !zip.valid()) || (!zipped && part.isEmpty() && !file.atEnd()))
                return false;
            count += part.size();
            if (count > maxInput)
                return false;
            bytes += part;
            done = zipped ? zip.finished() : file.atEnd();
        } while (!done && bytes.size() < (first ? 1030 : 1));
        if (bytes.contains('\0'))
            return false;
        if (first) {
            bytes = normalizeXml(std::move(bytes), legacy);
            if (bytes.isEmpty())
                return false;
        }
        if (legacy) {
            bytes = decode1251(bytes);
            if (bytes.isEmpty())
                return false;
        }
        bytes.prepend(tail);
        tail.clear();
        if (!done && !bytes.isEmpty()) {
            int i = int(bytes.size()) - 1;
            while (i > 0 && (uchar(bytes[i]) & 0xc0) == 0x80 && i > bytes.size() - 4)
                --i;
            if (uchar(bytes[i]) >= 0xc0) {
                tail = bytes.mid(i);
                bytes.truncate(i);
            }
        }
        if (QString::fromUtf8(bytes).toUtf8() != bytes)
            return false;
        digest.addData(bytes);
        if (previous)
            previous->addData(bytes);
        if (retain && bytes.size() <= retain - small.size())
            small += bytes;
        else {
            retain = 0;
            small = {};
        }
        pending.clear();
        offset = 0;
        if (tokenize)
            splitTokens(bytes);
        return true;
    }

    enum State { Text, Tag, Comment, CData, Instruction } state = Text;

    char quote = 0;
    int run = 0;
    QByteArray prefix;
    bool entity = false;
    bool inside = false, cr = false;
    int consumed = 0, entityWidth = 0;
    QByteArray widths;

    void splitTokens(const QByteArray &bytes)
    {
        widths.remove(0, consumed);
        consumed = 0;
        for (char c : bytes) {
            if (inside && state == Text && c != '<') {
                if (entity) {
                    ++entityWidth;
                    if (c == ';')
                        widths += char(qMin(entityWidth, 255));
                } else if (c == '&')
                    entityWidth = 1;
                else if (cr && c == '\n' && !widths.isEmpty())
                    widths[widths.size() - 1] = char(2);
                else if ((uchar(c) & 0xc0) != 0x80)
                    widths += char(1);
            }
            cr = c == '\r';
            if (state == Text && !entity && run >= 16384 && uchar(c) >= 0xc0) {
                pending += "<!---->";
                run = 0;
            }
            if (state == CData && run >= 16384 && c != ']' && c != '>' && c != '\n'
                && (uchar(c) < 128 || uchar(c) >= 0xc0)) {
                pending += "]]><![CDATA[";
                prefix.clear();
                run = 0;
            }
            pending += c;
            ++run;
            if (state == Text) {
                if (c == '<') {
                    state = Tag;
                    prefix = "<";
                    run = 0;
                } else if (c == '&')
                    entity = true;
                else if (c == ';')
                    entity = false;
                else if (run >= 16384 && !entity && c >= ' ' && uchar(c) < 128 && c != ']') {
                    pending += "<!---->";
                    run = 0;
                }
            } else if (state == Tag) {
                if (prefix.size() < 9)
                    prefix += c;
                if (quote) {
                    if (quote == c)
                        quote = 0;
                } else if (c == '"' || c == '\'')
                    quote = c;
                else if (prefix == "<!--")
                    state = Comment;
                else if (prefix == "<?")
                    state = Instruction;
                else if (prefix == "<![CDATA[")
                    state = CData;
                else if (c == '>') {
                    inside = true;
                    state = Text;
                }
            } else {
                if (prefix.size() >= 3)
                    prefix.remove(0, prefix.size() - 2);
                prefix += c;
                if ((state == Comment && prefix.endsWith("-->"))
                    || (state == CData && prefix.endsWith("]]>"))
                    || (state == Instruction && prefix.endsWith("?>"))) {
                    state = Text;
                    run = 0;
                } else if (state == Comment && run >= 16384 && c >= ' ' && uchar(c) < 128
                           && c != '-') {
                    pending += "--><!--";
                    run = 0;
                }
            }
        }
    }

    qint64 readData(char *data, qint64 size) override
    {
        while (offset == pending.size() && !done && !failed)
            failed = sinceToken > 256 * 1024 || !fill();
        if (failed)
            return -1;
        const auto n = qMin<qint64>(size, pending.size() - offset);
        if (n)
            std::memcpy(data, pending.constData() + offset, size_t(n));
        offset += n;
        sinceToken += n;
        return n;
    }

    qint64 writeData(const char *, qint64) override { return -1; }
};

bool inspect(Input &input, BookPreview &metadata, QSize maxCover, FictionChapters *chapters,
             QString &coverId, bool validateOnly)
{
    QXmlStreamReader xml(&input);
    QStringList path, authors, parts;
    QString nickname, field, binary, binaryType;
    QByteArray encoded, cover;
    bool content = false;
    int metadataSize = 0;
    const auto coverBudget = maxCover.isEmpty() ? 0 : documentByteBudget();
    while (!xml.atEnd()) {
        input.sinceToken = 0;
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference)
            return false;
        const auto widths = input.textWidths(xml);
        const auto tag = xml.name().toString();
        if (xml.isStartElement()) {
            if (path.size() >= 128 || (path.isEmpty() && tag != "FictionBook") || !binary.isEmpty()
                || tag.size() > 256)
                return false;
            path.append(tag);
            if (path.size() == 2 && tag == "binary") {
                binary = xml.attributes().value("id").toString();
                binaryType = xml.attributes().value("content-type").toString().left(64);
            }
        }
        if (path.size() >= 2 && path[1] == "body") {
            if ((xml.isCharacters() && !xml.isWhitespace())
                || (xml.isStartElement() && tag == "image"))
                content = true;
            if (chapters && !chapters->body(xml, path, widths))
                return false;
        } else if (path.size() >= 3 && path[1] == "description" && path[2] == "title-info") {
            if (!validateOnly && xml.isStartElement()) {
                field.clear();
                if (path.size() == 4 && tag == "sequence" && metadata.series.isEmpty()) {
                    metadata.series = xml.attributes().value("name").toString().simplified();
                    metadata.seriesIndex = xml.attributes().value("number").toString().toDouble();
                }
                if (path.size() == 5 && path[3] == "coverpage" && tag == "image"
                    && coverId.isEmpty())
                    for (const auto &attr : xml.attributes())
                        if (attr.name() == QStringLiteral("href") && attr.value().startsWith('#'))
                            coverId = attr.value().toString().mid(1);
            }
            if (xml.isCharacters()
                && (path.size() == 4 || (path.size() == 5 && path[3] == "author"))) {
                metadataSize += xml.text().size();
                if (metadataSize > 65536)
                    return false;
                if (!validateOnly)
                    field += xml.text().toString();
            }
            if (!validateOnly && xml.isEndElement()) {
                const auto value = field.simplified();
                field.clear();
                if (path.size() == 4 && tag == "book-title")
                    metadata.title = value;
                if (path.size() == 4 && tag == "lang" && chapters)
                    chapters->setLanguage(value);
                if (path.size() == 5 && path[3] == "author" && !value.isEmpty()) {
                    if (tag == "nickname")
                        nickname = value;
                    if (tag == "first-name" || tag == "middle-name" || tag == "last-name")
                        parts.append(value);
                }
                if (path.size() == 4 && tag == "author") {
                    const auto author = parts.isEmpty() ? nickname : parts.join(" ");
                    if (!author.isEmpty())
                        authors.append(author);
                    parts.clear();
                    nickname.clear();
                }
            }
        } else if (!binary.isEmpty()) {
            const bool last = xml.isEndElement();
            const bool wantCover = binary == coverId && !maxCover.isEmpty();
            if ((chapters || wantCover) && (xml.isCharacters() || last)) {
                for (auto c : xml.text().toString())
                    if (!c.isSpace())
                        encoded += c.toLatin1();
                const int n = int(encoded.size()) / 4 * 4;
                const auto data = QByteArray::fromBase64(encoded.left(n));
                encoded.remove(0, n);
                if (chapters && !chapters->image(binary, binaryType, data, last))
                    return false;
                if (wantCover) {
                    if (cover.size() + data.size() <= qMin<qint64>(8 * 1024 * 1024, coverBudget))
                        cover += data;
                    else
                        coverId.clear();
                    if (last)
                        metadata.cover = decodeCover(cover, maxCover, coverBudget);
                }
            }
            if (last) {
                binary.clear();
                encoded.clear();
                cover.clear();
            }
        }
        if (xml.isEndElement())
            path.removeLast();
    }
    metadata.author = authors.join(", ");
    return content && !xml.hasError() && input.complete();
}

enum class ReadMode { Normal, SkipCache, ValidateOnly };

BookPreview read(QIODevice &file, const QString &name, QSize maxCover, const BookRequest &request,
                 BookInspection *inspection, QByteArray *small,
                 std::unique_ptr<native::PublicationEndpoint> *endpoint,
                 const std::atomic_bool *cancelled = nullptr, ReadMode mode = ReadMode::Normal)
{
    BookPreview metadata;
    const auto basename = request.documentInspected ? QFileInfo(name).fileName() : QString();
    Input input(file, name, request, cancelled, basename);
    if (!input.isOpen())
        return {};
    const auto identify = [&] {
        if (!request.documentInspected)
            return;
        const auto current = input.previous->result().toHex();
        if (inspection)
            inspection->filenameFingerprint = current;
        request.documentInspected(metadata.fingerprint, [&](const QString &legacyName) {
            if (legacyName == basename)
                return current;
            if (!input.small.isEmpty()) {
                QCryptographicHash hash(QCryptographicHash::Sha256);
                hash.addData(QByteArray("document\0", 9) + legacyName.toUtf8() + '\0');
                hash.addData(input.small);
                return hash.result().toHex();
            }
            if (!file.seek(0))
                return QByteArray();
            Input prior(file, name, request, cancelled, legacyName);
            if (!prior.isOpen() || !prior.finishFingerprint()
                || prior.fingerprint() != metadata.fingerprint)
                return QByteArray();
            return prior.previous->result().toHex();
        });
    };
    const auto budget = documentByteBudget();
    // Bound the standalone path even on a large desktop. Reserve room for
    // the worst-case expansion of a legacy byte before choosing the parser.
    const auto saved = request.savedPosition ? request.savedPosition({}) : QString();
    const auto cap = saved.isEmpty()         ? 2 * 1024 * 1024
            : saved.contains("/DocFragment") ? 0
                                             : ResourceCache::budgetBytes;
    const auto standalone = request.chapterPassage ? 0 : qMin<qint64>(cap, budget);
    if (budget < 128 * 1024 && (input.expected < 0 || input.expected > standalone)) {
        metadata.result = BookPreview::Result::Deferred;
        return metadata;
    }
    input.retain = small ? standalone : 0;
    if (!input.prime())
        return {};
    const bool simple =
            input.expected >= 0 && input.expected <= standalone / (input.windows() ? 3 : 1);
    if (!simple && budget < 128 * 1024) {
        metadata.result = BookPreview::Result::Deferred;
        return metadata;
    }
    if (!simple) {
        input.retain = 0;
        input.small.clear();
        if (mode == ReadMode::Normal && endpoint && inspection && request.chapterCache
            && !file.isSequential()
            && QFileInfo::exists(request.cacheDirectory + "/cr3cache.inx")) {
            if (!input.finishFingerprint())
                return {};
            metadata.fingerprint = input.fingerprint();
            *endpoint = FictionChapters::restore(request, metadata.fingerprint, inspection);
            if (request.lease && request.lease->revoked()) {
                endpoint->reset();
                return {};
            }
            if (!*endpoint) {
                if (!file.seek(0))
                    return {};
                return read(file, name, maxCover, request, inspection, small, endpoint, cancelled,
                            ReadMode::SkipCache);
            }
            identify();
            if (saved.isEmpty() && request.savedPosition)
                request.savedPosition(metadata.fingerprint);
            metadata.result = BookPreview::Result::Ok;
            return metadata;
        }
    }
    std::unique_ptr<FictionChapters> chapters;
    if (!simple && endpoint)
        chapters = std::make_unique<FictionChapters>(request);
    QString cover;
    const bool validateOnly = mode == ReadMode::ValidateOnly;
    if (!inspect(input, metadata, maxCover, chapters.get(), cover, validateOnly))
        return {};
    if (validateOnly) {
        metadata.result = BookPreview::Result::Ok;
        return metadata;
    }
    if (!endpoint && metadata.title.isEmpty())
        metadata.title = documentTitle(name);
    metadata.fingerprint = input.fingerprint();
    metadata.result = BookPreview::Result::Ok;
    // A moved book has no local state until we know the fingerprint. Only a
    // small book about to switch back to standalone needs another pass.
    if (request.lease && request.lease->revoked())
        return {};
    identify();
    if (endpoint && saved.isEmpty() && request.savedPosition) {
        const auto recovered = request.savedPosition(metadata.fingerprint);
        if (simple && recovered.contains("/DocFragment")) {
            input.small.clear();
            if (!file.seek(0))
                return {};
            auto retry = request;
            retry.documentInspected = {};
            retry.savedPosition = [recovered](const QByteArray &) { return recovered; };
            return read(file, name, maxCover, retry, inspection, small, endpoint);
        }
    }
    if (chapters)
        *endpoint = chapters->finish(metadata, cover, inspection);
    else if (small)
        *small = std::move(input.small);
    return metadata;
}
} // namespace

bool validateFictionBook(QIODevice &file, const QString &name, const std::atomic_bool *cancelled)
{
    return read(file, name, {}, {}, nullptr, nullptr, nullptr, cancelled, ReadMode::ValidateOnly)
                   .result
            == BookPreview::Result::Ok;
}

BookPreview previewFictionBook(QIODevice &file, const QString &name, QSize maxCover,
                               const std::atomic_bool *cancelled)
{
    return read(file, name, maxCover, {}, nullptr, nullptr, nullptr, cancelled);
}

std::unique_ptr<native::PublicationEndpoint> openFictionBook(QIODevice &file,
                                                             const BookRequest &request,
                                                             BookInspection *inspection,
                                                             QByteArray &small)
{
    std::unique_ptr<native::PublicationEndpoint> endpoint;
    read(file, request.path, {}, request, inspection, &small, &endpoint);
    return endpoint;
}
} // namespace kobalt
