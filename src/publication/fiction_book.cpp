#include "fiction_book.h"
#include "book_cover.h"
#include <utility>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace kobalt {
namespace {
// Qt 6 does not provide legacy XML codecs on every target. Normalize a declared
// Windows-1251 document once so the shelf and Blaze see identical Unicode.
QByteArray normalizeXml(QByteArray bytes, qint64 limit, BookPreview *preview)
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
    static constexpr char16_t special[] = u"ЂЃ‚ѓ„…†‡€‰Љ‹ЊЌЋЏђ‘’“”•–—\ufffd™љ›њќћџ"
                                          u"\u00a0ЎўЈ¤Ґ¦§Ё©Є«¬\u00ad®Ї°±Ііґµ¶·ё№є»јЅѕї";
    static_assert(sizeof(special) / sizeof(char16_t) == 65, "Windows-1251 mapping");
    QString decoded;
    QByteArray utf8;
    // Convert in chunks so an expanding book cannot allocate the complete
    // UTF-16 and UTF-8 versions before we discover it is too large.
    constexpr int chunk = 16384;
    decoded.reserve(chunk);
    for (int i = 0; i < bytes.size(); ++i) {
        const uchar c = bytes.at(i);
        if (c == 0x98)
            return {};
        decoded += QChar(ushort(c < 128 ? c : c < 192 ? special[c - 128] : 0x410 + c - 192));
        if (decoded.size() == chunk || i + 1 == bytes.size()) {
            const auto part = decoded.toUtf8();
            if (part.size() > limit - utf8.size()) {
                if (preview)
                    preview->result = BookPreview::Result::Deferred;
                return {};
            }
            utf8 += part;
            decoded.resize(0);
        }
    }
    return utf8;
}

bool inspectXml(const QByteArray &bytes, BookPreview *preview, QSize maxCover)
{
    QXmlStreamReader xml(bytes);
    QStringList path, authors, parts;
    QString nickname, coverId;
    bool content = false;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference)
            return false;
        if (xml.isEndElement()) {
            if (preview && path.size() == 4 && path.last() == "author" && path[2] == "title-info") {
                const auto author = parts.isEmpty() ? nickname : parts.join(" ");
                if (!author.isEmpty())
                    authors.append(author);
                parts.clear();
                nickname.clear();
            }
            path.removeLast();
            continue;
        }
        if (token == QXmlStreamReader::Characters && path.size() >= 2 && path[1] == "body"
            && !xml.isWhitespace())
            content = true;
        if (!xml.isStartElement())
            continue;
        const auto tag = xml.name().toString();
        if (path.size() >= 128 || (path.isEmpty() && tag != "FictionBook"))
            return false;
        if (path.size() >= 2 && path[1] == "body" && tag == "image")
            content = true;
        if (preview && path.size() >= 3 && path[1] == "description" && path[2] == "title-info") {
            if (path.size() == 3 && tag == "book-title") {
                preview->title = xml.readElementText().simplified();
                continue;
            }
            if (path.size() == 3 && tag == "sequence" && preview->series.isEmpty()) {
                preview->series = xml.attributes().value("name").toString().simplified();
                if (!preview->series.isEmpty())
                    preview->seriesIndex = xml.attributes().value("number").toString().toDouble();
            }
            if (path.size() == 4 && path.last() == "author") {
                if (tag == "first-name" || tag == "middle-name" || tag == "last-name") {
                    const auto part = xml.readElementText().simplified();
                    if (!part.isEmpty())
                        parts.append(part);
                    continue;
                }
                if (tag == "nickname") {
                    nickname = xml.readElementText().simplified();
                    continue;
                }
            }
            if (coverId.isEmpty() && path.size() == 4 && path.last() == "coverpage"
                && tag == "image")
                for (const auto &attribute : xml.attributes())
                    if (attribute.name() == QStringLiteral("href")
                        && attribute.value().startsWith('#'))
                        coverId = attribute.value().toString().mid(1);
        }
        if (preview && path.size() == 1 && tag == "binary" && !coverId.isEmpty()
            && xml.attributes().value("id").toString() == coverId && !maxCover.isEmpty()) {
            const auto data = QByteArray::fromBase64(xml.readElementText().toLatin1());
            preview->cover = decodeCover(data, maxCover);
            coverId.clear();
            continue;
        }
        path.append(tag);
    }
    if (preview)
        preview->author = authors.join(", ");
    return content && !xml.hasError();
}
} // namespace

QByteArray inspectFictionBook(QByteArray bytes, qint64 limit, BookPreview *preview, QSize maxCover)
{
    if (bytes.contains('\0'))
        return {};
    bytes = normalizeXml(std::move(bytes), limit, preview);
    if (bytes.size() > limit) {
        if (preview)
            preview->result = BookPreview::Result::Deferred;
        return {};
    }
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    // Older XML codecs may replace malformed input before tokenization.
    if (QString::fromUtf8(bytes).toUtf8() != bytes)
        return {};
#endif
    return inspectXml(bytes, preview, maxCover) ? bytes : QByteArray();
}
} // namespace kobalt
