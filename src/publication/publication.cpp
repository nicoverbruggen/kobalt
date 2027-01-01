#include "zip_directory.h"
#include "support/strings.h"
#include "support/diagnostics.h"
#include "publication.h"
#include "zip_resource.h"
#include <QXmlStreamReader>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QSet>
#include <QBuffer>
#include <QUrl>
#include <QtEndian>
#include "font_limits.h"
#include <zlib.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <algorithm>

namespace kobalt {
namespace {
bool fail(QString *error, const QString &message)
{
    *error = message;
    return false;
}

bool inspectionFailure(QString *error, OpeningResult *result, OpeningFailureKind kind,
                       const char *reason)
{
    if (result)
        *result = OpeningResult::failed(kind, reason);
    if (error)
        *error = strings::get(reason); // Compatibility for existing archive callers.
    return false;
}

void u16(QByteArray &out, quint16 n)
{
    const auto v = qToLittleEndian(n);
    out.append(reinterpret_cast<const char *>(&v), 2);
}

void u32(QByteArray &out, quint32 n)
{
    const auto v = qToLittleEndian(n);
    out.append(reinterpret_cast<const char *>(&v), 4);
}

bool safeName(const QString &name)
{
    if (name.isEmpty() || name.size() > 4096 || name.contains(QChar(0)) || name.contains('\\')
        || name.startsWith('/') || name.contains(':'))
        return false;
    for (const auto &part : name.split('/'))
        if (part.isEmpty() || part == "." || part == "..")
            return false;
    // These prefixes belong to Nickel's other HTTP handlers.
    return !name.startsWith("TENG/") && !name.startsWith("FONT_ROUTE/")
            && !name.startsWith("EPUBPATH");
}

bool readableFont(QByteArray bytes, const QByteArray &key, int prefixBytes)
{
    if (bytes.isEmpty() || key.isEmpty())
        return false;
    for (int i = 0; i < qMin(prefixBytes, int(bytes.size())); ++i)
        bytes[i] = char(uchar(bytes[i]) ^ uchar(key[i % key.size()]));
    FT_Library library = nullptr;
    if (FT_Init_FreeType(&library))
        return false;
    FT_Face face = nullptr;
    const bool opened = !FT_New_Memory_Face(
            library, reinterpret_cast<const FT_Byte *>(bytes.constData()), bytes.size(), 0, &face);
    if (face)
        FT_Done_Face(face);
    FT_Done_FreeType(library);
    return opened;
}

bool declaredFontType(const QString &type)
{
    return type == "font/ttf" || type == "font/otf" || type == "font/sfnt" || type == "font/woff"
            || type == "font/woff2" || type == "font/collection" || type == "application/x-font-ttf"
            || type == "application/x-font-truetype" || type == "application/x-font-opentype"
            || type == "application/x-font-otf" || type == "application/x-font-woff"
            || type == "application/x-font-woff2" || type == "application/font-sfnt"
            || type == "application/vnd.ms-opentype" || type == "application/font-woff"
            || type == "application/vnd.ms-fontobject";
}

// Match Blaze's first OPF rendition. The font check additionally validates
// the entire descriptor and its namespace before trusting any package paths.
QString containerPackage(const QByteArray &bytes, bool strict)
{
    QXmlStreamReader xml(bytes);
    int depth = 0;
    bool rootfiles = false, selected = false;
    QString path;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.tokenType() == QXmlStreamReader::DTD
            || xml.tokenType() == QXmlStreamReader::EntityReference)
            return {};
        if (xml.isEndElement()) {
            --depth;
            continue;
        }
        if (!xml.isStartElement())
            continue;
        ++depth;
        if (strict
            && xml.namespaceUri()
                    != QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:container"))
            return {};
        if (depth == 1 && xml.name() != QStringLiteral("container"))
            return {};
        if (depth == 2) {
            rootfiles = xml.name() == QStringLiteral("rootfiles");
            if (strict && !rootfiles)
                return {};
        }
        if (depth == 3 && rootfiles && !selected && xml.name() == QStringLiteral("rootfile")
            && xml.attributes().value("media-type")
                    == QStringLiteral("application/oebps-package+xml")) {
            path = xml.attributes().value("full-path").toString();
            if (!strict)
                return path;
            selected = true;
        }
    }
    return xml.hasError() ? QString() : path;
}

// Font obfuscation is an EPUB embedding convention, not content encryption.
// CREngine decodes IDPF and Adobe fonts. Admit only metadata for those paths.
bool supportedFontMetadata(QIODevice &source, const QMap<QString, qint64> &sizes,
                           QSet<QString> &skippedFonts, ZipResourceIndex &index)
{
    auto read = [&](const QString &name, qint64 maximum = 2 * 1024 * 1024) -> QByteArray {
        ZipResource stream;
        if (sizes.value(name, -1) < 0 || sizes.value(name) > maximum
            || !stream.open(source, name, index, maximum))
            return {};
        QByteArray bytes;
        while (stream.valid() && !stream.finished())
            bytes += stream.next();
        return stream.valid() && stream.finished() ? bytes : QByteArray();
    };
    auto cleanXml = [](QXmlStreamReader &xml) {
        return xml.tokenType() != QXmlStreamReader::DTD
                && xml.tokenType() != QXmlStreamReader::EntityReference;
    };
    const auto packagePath = containerPackage(read("META-INF/container.xml"), true);
    if (!safeName(packagePath))
        return false;
    QXmlStreamReader package(read(packagePath));
    QString identifierId, identifier;
    QByteArray adobeKey;
    const QRegularExpression adobeIdentifier(
            "^(?:urn:uuid:)?(?:[0-9a-fA-F]{32}|[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$");
    const QRegularExpression propertySeparator("\\s+");
    int matchingIdentifiers = 0, depth = 0, metadataDepth = -1, manifestDepth = -1, spineDepth = -1;
    bool dcMetadata = false;
    QSet<QString> ids, paths, contentIds;
    QMap<QString, QString> declaredFonts;
    while (!package.atEnd()) {
        package.readNext();
        if (!cleanXml(package))
            return false;
        if (package.isEndElement()) {
            if (depth == 3)
                dcMetadata = false;
            if (depth == metadataDepth)
                metadataDepth = -1;
            if (depth == manifestDepth)
                manifestDepth = -1;
            if (depth == spineDepth)
                spineDepth = -1;
            --depth;
            continue;
        }
        if (!package.isStartElement())
            continue;
        ++depth;
        if (depth == 1) {
            if (package.name() != QStringLiteral("package")
                || package.namespaceUri() != QStringLiteral("http://www.idpf.org/2007/opf"))
                return false;
            identifierId = package.attributes().value("unique-identifier").toString();
        } else if (depth == 2
                   && package.namespaceUri() == QStringLiteral("http://www.idpf.org/2007/opf")
                   && package.name() == QStringLiteral("metadata"))
            metadataDepth = depth;
        else if (depth == 2
                 && package.namespaceUri() == QStringLiteral("http://www.idpf.org/2007/opf")
                 && package.name() == QStringLiteral("manifest"))
            manifestDepth = depth;
        else if (depth == 2 && package.name() == QStringLiteral("spine")) {
            spineDepth = depth;
            contentIds.insert(package.attributes().value("toc").toString());
            contentIds.insert(package.attributes().value("page-map").toString());
        } else if (depth == spineDepth + 1 && spineDepth == 2
                   && package.name() == QStringLiteral("itemref"))
            contentIds.insert(package.attributes().value("idref").toString());
        else if (metadataDepth == 2 && depth == 3 && package.name() == QStringLiteral("dc-metadata")
                 && package.namespaceUri() == QStringLiteral("http://www.idpf.org/2007/opf"))
            dcMetadata = true;
        else if (metadataDepth == 2 && depth == (dcMetadata ? 4 : 3)
                 && package.name() == QStringLiteral("identifier")
                 && package.namespaceUri() == QStringLiteral("http://purl.org/dc/elements/1.1/")) {
            const bool unique =
                    package.attributes().value("id") == identifierId && !identifierId.isEmpty();
            const auto text = package.readElementText();
            if (unique) {
                ++matchingIdentifiers;
                identifier = text;
            }
            // Adobe uses a UUID identifier, which can differ from the IDPF
            // unique identifier. CREngine checks every metadata identifier.
            if (adobeKey.isEmpty() && adobeIdentifier.match(text.trimmed()).hasMatch()) {
                auto uuid = text.trimmed();
                uuid.remove(QStringLiteral("urn:uuid:"));
                uuid.remove('-');
                adobeKey = QByteArray::fromHex(uuid.toLatin1());
            }
            --depth;
        } else if (depth == manifestDepth + 1 && manifestDepth == 2
                   && package.namespaceUri() == QStringLiteral("http://www.idpf.org/2007/opf")
                   && package.name() == QStringLiteral("item")) {
            const auto attributes = package.attributes();
            const auto id = attributes.value("id").toString();
            const auto link = attributes.value("href").toString();
            const QUrl url(link);
            const auto href = QUrl::fromPercentEncoding(link.toUtf8());
            if (id.isEmpty() || ids.contains(id) || href.isEmpty() || !url.isValid()
                || !url.scheme().isEmpty() || !url.authority().isEmpty() || url.hasQuery()
                || url.hasFragment() || href.contains('\\') || href.startsWith('/'))
                return false;
            const auto path = QDir::cleanPath(QFileInfo(packagePath).path() + '/' + href);
            if (!safeName(path) || paths.contains(path))
                return false;
            ids.insert(id);
            paths.insert(path);
            contentIds.insert(attributes.value("fallback").toString());
            if (declaredFontType(attributes.value("media-type").toString().trimmed().toLower())
                && !attributes.value("properties")
                            .toString()
                            .split(propertySeparator)
                            .contains(QStringLiteral("nav")))
                declaredFonts.insert(path, id);
        }
    }
    identifier.remove(QRegularExpression("[ \t\r\n]"));
    if (package.hasError() || matchingIdentifiers != 1 || identifier.isEmpty())
        return false;
    const auto idpfKey = QCryptographicHash::hash(identifier.toUtf8(), QCryptographicHash::Sha1);
    const auto metadata = read("META-INF/encryption.xml");
    QXmlStreamReader check(metadata);
    while (!check.atEnd()) {
        check.readNext();
        if (!cleanXml(check))
            return false;
    }
    if (check.hasError())
        return false;
    QXmlStreamReader xml(metadata);
    if (!xml.readNextStartElement() || xml.name() != QStringLiteral("encryption")
        || xml.namespaceUri() != QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:container"))
        return false;

    struct Font
    {
        QString path;
        qint64 size;
        bool idpf;
    };

    QSet<QString> targets;
    QVector<Font> fonts;
    while (xml.readNextStartElement()) {
        if (xml.name() != QStringLiteral("EncryptedData")
            || xml.namespaceUri() != QStringLiteral("http://www.w3.org/2001/04/xmlenc#"))
            return false;
        QString algorithm, target;
        int methods = 0, cipherData = 0, references = 0;
        while (xml.readNextStartElement()) {
            if (xml.namespaceUri() != QStringLiteral("http://www.w3.org/2001/04/xmlenc#"))
                return false;
            if (xml.name() == QStringLiteral("EncryptionMethod")) {
                if (++methods != 1)
                    return false;
                algorithm = xml.attributes().value("Algorithm").toString();
                if (xml.readNextStartElement())
                    return false;
            } else if (xml.name() == QStringLiteral("CipherData")) {
                if (++cipherData != 1)
                    return false;
                while (xml.readNextStartElement()) {
                    if (xml.name() != QStringLiteral("CipherReference")
                        || xml.namespaceUri() != QStringLiteral("http://www.w3.org/2001/04/xmlenc#")
                        || ++references != 1)
                        return false;
                    target = QUrl::fromPercentEncoding(
                            xml.attributes().value("URI").toString().toUtf8());
                    if (xml.readNextStartElement())
                        return false;
                }
            } else
                return false;
        }
        const bool idpf = algorithm == QStringLiteral("http://www.idpf.org/2008/embedding");
        const bool adobe = algorithm == QStringLiteral("http://ns.adobe.com/pdf/enc#RC")
                && !adobeKey.isEmpty();
        if (methods != 1 || cipherData != 1 || references != 1 || (!idpf && !adobe)
            || !safeName(target) || !paths.contains(target) || targets.contains(target))
            return false;
        targets.insert(target);
        // The book uses its fallback for a font that the archive does not have.
        if (!sizes.contains(target))
            continue;
        const auto size = sizes.value(target);
        if (size <= 0)
            return false;
        fonts.append(Font{ target, size, idpf });
    }
    while (!xml.atEnd()) {
        xml.readNext();
        if (!cleanXml(xml))
            return false;
    }
    if (xml.hasError() || targets.isEmpty())
        return false;

    // Spend the validation budget on the smallest fonts first. This does not
    // change the manifest or the publisher's CSS font order.
    std::stable_sort(fonts.begin(), fonts.end(),
                     [](const Font &a, const Font &b) { return a.size < b.size; });
    qint64 remainingFontBytes = Publication::maxBytes;
    for (const auto &font : fonts) {
        if (font.size <= maxEmbeddedFontBytes && font.size <= remainingFontBytes) {
            // Validate the entire ZIP entry before deciding whether the font is optional.
            auto bytes = read(font.path, maxEmbeddedFontBytes);
            if (bytes.size() != font.size)
                return false;
            remainingFontBytes -= font.size;
            if (readableFont(std::move(bytes), font.idpf ? idpfKey : adobeKey,
                             font.idpf ? 1040 : 1024))
                continue;
        }
        // Omit only a declared font that is outside the reading order and
        // navigation. Never expose unverified obfuscated bytes to CREngine.
        const auto id = declaredFonts.value(font.path);
        if (id.isEmpty() || contentIds.contains(id) || font.path == packagePath
            || font.path == "mimetype" || font.path.startsWith("META-INF/"))
            return false;
        skippedFonts.insert(font.path);
    }
    return true;
}
} // namespace

QString Publication::packagePath(const QByteArray &container)
{
    return containerPackage(container, false);
}

QByteArray Publication::documentPrefix(const QString &name)
{
    const auto suffix = QFileInfo(name).suffix().toLower();
    if (suffix == "md" || suffix == "markdown")
        return QByteArray("markdown\0", 9);
    if (suffix == "txt")
        return QByteArray("txt\0", 4);
    if (suffix == "fb2" || name.endsWith(".fb2.zip", Qt::CaseInsensitive))
        return QByteArray("fb2\0", 4);
    return QByteArray("document\0", 9) + name.toUtf8() + QByteArray(1, char(0));
}

Publication Publication::chapters(QMap<QString, qint64> sizes, QByteArray fingerprint)
{
    Publication publication;
    publication.names_ = sizes.keys();
    publication.sizes_ = std::move(sizes);
    publication.fingerprint_ = std::move(fingerprint);
    return publication;
}

Publication Publication::document(const QString &name, const QByteArray &bytes)
{
    Publication publication;
    publication.names_ << name;
    publication.sizes_.insert(name, bytes.size());
    QCryptographicHash digest(QCryptographicHash::Sha256);
    digest.addData(documentPrefix(name));
    digest.addData(bytes);
    publication.fingerprint_ = digest.result().toHex();
    return publication;
}

bool Publication::inspect(const QByteArray &source, QString *error, OpeningResult *result)
{
    if (result)
        *result = {};
    if (source.size() > maxBytes) {
        *this = {};
        return inspectionFailure(error, result, OpeningFailureKind::Unsupported,
                                 strings::key("error.unsupported_publication_size"));
    }
    QBuffer buffer;
    buffer.setData(source);
    buffer.open(QIODevice::ReadOnly);
    return inspect(buffer, error, result);
}

bool Publication::inspect(QIODevice &source, QString *error, OpeningResult *result,
                          ZipResourceIndex *index)
{
    if (index)
        *index = {};
    if (diagnosticsActive())
        diagnostic("publication-inspect");
    if (result)
        *result = {};
    names_.clear();
    sizes_.clear();
    skippedFonts_.clear();
    archive_.clear();
    directory_.clear();
    fingerprint_.clear();
    received_ = 0;
    protected_ = false;
    zip64_ = false;
    const qint64 length = source.size();
    if (source.isSequential() || length < 22)
        return inspectionFailure(error, result, OpeningFailureKind::Unsupported,
                                 strings::key("error.unsupported_publication_size"));
    zip::Directory contents;
    if (!zip::readDirectory(source, contents))
        return inspectionFailure(error, result, OpeningFailureKind::Unsupported,
                                 strings::key("error.unsupported_publication_directory"));
    zip64_ = contents.zip64;
    const auto &directory = contents.entries;
    const int directorySize = directory.size(), count = contents.count;
    auto read16 = [&](int p) {
        return qFromLittleEndian<quint16>(
                reinterpret_cast<const uchar *>(directory.constData() + p));
    };
    auto read32 = [&](int p) {
        return qFromLittleEndian<quint32>(
                reinterpret_cast<const uchar *>(directory.constData() + p));
    };
    int at = 0;
    QSet<QString> seen;
    quint64 expanded = 0;
    std::vector<int> offsets;
    offsets.reserve(count);
    bool unsupportedMetadata = false;
    for (int i = 0; i < count; ++i) {
        if (at > int(directorySize) - 46 || read32(at) != 0x02014b50)
            return inspectionFailure(error, result, OpeningFailureKind::InvalidContent,
                                     strings::key("error.invalid_publication_directory"));
        const int nameLength = read16(at + 28);
        const quint64 next = quint64(at) + 46 + nameLength + read16(at + 30) + read16(at + 32);
        zip::Member member;
        if (next > quint64(directorySize) || !zip::member(directory, at, member)
            || member.local >= contents.offset || member.packed > contents.offset - member.local)
            return inspectionFailure(error, result, OpeningFailureKind::InvalidContent,
                                     strings::key("error.unsupported_publication_member"));
        zip64_ |= read32(at + 20) == 0xffffffff || read32(at + 24) == 0xffffffff
                || read32(at + 42) == 0xffffffff || read16(at + 34) == 0xffff;
        if (read16(at + 8) & 0x41) {
            protected_ = true;
            return inspectionFailure(error, result, OpeningFailureKind::Protected,
                                     strings::key("error.unsupported_publication_member"));
        }
        const auto encoded = directory.mid(at + 46, nameLength);
        auto name = QString::fromUtf8(encoded);
        // A book can only refer to members by their UTF-8 names.
        if (name.toUtf8() != encoded) {
            at = int(next);
            continue;
        }
        const bool isDirectory = name.endsWith('/');
        if (isDirectory)
            name.chop(1);
        if (!safeName(name) || seen.contains(name))
            return inspectionFailure(error, result, OpeningFailureKind::InvalidContent,
                                     strings::key("error.ambiguous_publication_member_path"));
        seen.insert(name);
        if (member.size > 4ULL * 1024 * 1024 * 1024 - expanded)
            return inspectionFailure(error, result, OpeningFailureKind::Unsupported,
                                     strings::key("error.expanded_publication_is_too_large"));
        expanded += member.size;
        // Kobalt does not open LCP-protected books. Their encryption metadata
        // would reject them below, but that check is about fonts and may change.
        if (name == "META-INF/license.lcpl") {
            protected_ = true;
            return inspectionFailure(error, result, OpeningFailureKind::Protected,
                                     strings::key("error.this_publication_is_lcp_protected"));
        }
        // Native content records remain Nickel's responsibility. Font and EPUB
        // encryption metadata need a separate, explicitly supported path.
        if (name == "META-INF/encryption.xml")
            unsupportedMetadata = true;
        if (!isDirectory) {
            names_.append(name);
            sizes_[name] = member.size;
        }
        offsets.push_back(at);
        at = int(next);
    }
    if (!zip64_ && length > 1024LL * 1024 * 1024)
        return inspectionFailure(error, result, OpeningFailureKind::Unsupported,
                                 strings::key("error.unsupported_publication_size"));
    if (at != int(directorySize) || !names_.contains("META-INF/container.xml"))
        return inspectionFailure(error, result, OpeningFailureKind::InvalidContent,
                                 strings::key("error.missing_publication_container"));
    // Scan the whole directory before admitting supported font metadata, so an
    // LCP license or encrypted member is rejected regardless of entry order.
    QSet<QString> skippedFonts;
    ZipResourceIndex checked;
    if ((index || unsupportedMetadata)
        && !checked.assign(source, contents, std::move(offsets), true))
        return inspectionFailure(error, result, OpeningFailureKind::Io,
                                 strings::key("error.cannot_read_the_publication"));
    if (unsupportedMetadata && !supportedFontMetadata(source, sizes_, skippedFonts, checked))
        return inspectionFailure(
                error, result, OpeningFailureKind::Unsupported,
                strings::key("error.this_publication_needs_unsupported_font_or_resource_handling"));
    skippedFonts_ = std::move(skippedFonts);
    for (const auto &font : skippedFonts_) {
        names_.removeOne(font);
        sizes_.remove(font);
    }
    // Some tools leave out the mimetype file.
    if (names_.removeOne("mimetype"))
        names_.prepend("mimetype");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray size;
    u32(size, quint32(length));
    u32(size, quint32(quint64(length) >> 32));
    hash.addData(size);
    hash.addData(directory);
    hash.addData(contents.endRecord);
    fingerprint_ = hash.result().toHex();
    if (index)
        *index = std::move(checked);
    return true;
}

bool Publication::append(const QString &name, const QByteArray &data, QString *error)
{
    if (received_ >= names_.size() || name != names_[received_])
        return fail(error, strings::get("error.publication_session_resource_mismatch"));
    if (data.size() > maxResource || (name == "mimetype" && data != "application/epub+zip"))
        return fail(error, strings::get("error.invalid_publication_resource_response"));
    const auto encoded = name.toUtf8();
    if (quint64(archive_.size()) + directory_.size() + data.size() + encoded.size() * 2 + 98
        > maxBytes)
        return fail(error, strings::get("error.publication_exceeds_the_memory_limit"));
    const quint32 offset = archive_.size(),
                  crc = crc32(0, reinterpret_cast<const Bytef *>(data.constData()), data.size());
    u32(archive_, 0x04034b50);
    u16(archive_, 20);
    u16(archive_, 0x800);
    u16(archive_, 0);
    u16(archive_, 0);
    u16(archive_, 0);
    u32(archive_, crc);
    u32(archive_, data.size());
    u32(archive_, data.size());
    u16(archive_, encoded.size());
    u16(archive_, 0);
    archive_.append(encoded);
    archive_.append(data);
    u32(directory_, 0x02014b50);
    u16(directory_, 20);
    u16(directory_, 20);
    u16(directory_, 0x800);
    u16(directory_, 0);
    u16(directory_, 0);
    u16(directory_, 0);
    u32(directory_, crc);
    u32(directory_, data.size());
    u32(directory_, data.size());
    u16(directory_, encoded.size());
    u16(directory_, 0);
    u16(directory_, 0);
    u16(directory_, 0);
    u16(directory_, 0);
    u32(directory_, 0);
    u32(directory_, offset);
    directory_.append(encoded);
    ++received_;
    return true;
}

QByteArray Publication::finish(QString *error)
{
    if (names_.isEmpty() || received_ != names_.size()) {
        fail(error, strings::get("error.publication_transfer_is_incomplete"));
        return {};
    }
    const quint32 offset = archive_.size(), length = directory_.size();
    archive_.append(directory_);
    directory_.clear();
    u32(archive_, 0x06054b50);
    u16(archive_, 0);
    u16(archive_, 0);
    u16(archive_, received_);
    u16(archive_, received_);
    u32(archive_, length);
    u32(archive_, offset);
    u16(archive_, 0);
    names_.clear();
    received_ = 0;
    return std::move(archive_);
}
} // namespace kobalt
