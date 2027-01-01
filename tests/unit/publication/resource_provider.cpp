#include "publication/resource_server.h"
#include "publication/publication.h"
#include "publication/native_resources.h"
#include "publication/resource_cache.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "check.h"
#include "zip_fixture.h"
#include "reader_inputs.h"
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QBuffer>
#include <QEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <cstring>
#include <vector>
#include <thread>
using namespace kobalt;
using test::zipFixture::zip;

namespace {
struct Counters
{
    int opened = 0, requested = 0, aborted = 0, replies = 0, destroyed = 0;
};

struct ImageState
{
    QSize size{ 3, 2 };
    QImage pixels{ 3, 2, QImage::Format_ARGB32 };
    bool plain = true;
    int sizes = 0, reads = 0, destroyed = 0;
};

class TestNativeImage final : public NativeImage
{
public:
    TestNativeImage(ImageState &state, QNetworkReply *reply) : state(state), reply(reply) { }

    ~TestNativeImage() override
    {
        require(bool(reply), "The native reply must outlive its image decoder");
        ++state.destroyed;
    }

    QSize size() override
    {
        require(bool(reply), "Native dimensions require a live reply");
        ++state.sizes;
        return state.size;
    }

    QImage read() override
    {
        require(bool(reply), "Native pixel conversion requires a live reply");
        ++state.reads;
        return state.pixels;
    }

    bool canUsePlainRaster() const override { return state.plain; }

private:
    ImageState &state;
    QPointer<QNetworkReply> reply;
};

class PendingReply final : public QNetworkReply
{
public:
    explicit PendingReply(Counters &counts) : counts(counts)
    {
        ++counts.replies;
        open(QIODevice::ReadOnly);
    }

    ~PendingReply() override { --counts.replies; }

    void abort() override
    {
        ++counts.aborted;
        close();
    }

protected:
    qint64 readData(char *, qint64) override { return 0; }

private:
    Counters &counts;
};

class Archive final : public native::ResourceArchive
{
public:
    explicit Archive(Counters &counts, bool streamImages = false)
        : counts(counts), streamImages(streamImages)
    {
        ++counts.opened;
    }

    ~Archive() override
    {
        require(counts.replies == 0, "replies destroyed before provider");
        ++counts.destroyed;
    }

    QNetworkReply *request(const QString &) override
    {
        ++counts.requested;
        return new PendingReply(counts);
    }

    bool canStreamPlainImage(const QString &) const override { return streamImages; }

private:
    Counters &counts;
    bool streamImages;
};

class ControlledReply final : public QNetworkReply
{
public:
    explicit ControlledReply(Counters &counts) : counts(counts)
    {
        ++counts.replies;
        open(QIODevice::ReadOnly);
    }

    ~ControlledReply() override { --counts.replies; }

    void abort() override
    {
        ++counts.aborted;
        close();
    }

    bool isSequential() const override { return true; }

    qint64 bytesAvailable() const override
    {
        return bytes.size() - consumed + QNetworkReply::bytesAvailable();
    }

    void append(const QByteArray &chunk)
    {
        bytes += chunk;
        emit readyRead();
    }

    void complete(const QVariant &length, NetworkError error = NoError, const QByteArray &type = {})
    {
        if (length.isValid())
            setHeader(QNetworkRequest::ContentLengthHeader, length);
        if (!type.isEmpty())
            setHeader(QNetworkRequest::ContentTypeHeader, type);
        if (error != NoError)
            setError(error, "controlled provider failure");
        // The native Qt5 reply emits finished without setting isFinished().
        emit finished();
    }

protected:
    qint64 readData(char *destination, qint64 maximum) override
    {
        const auto count = qMin<qint64>(maximum, bytes.size() - consumed);
        if (count <= 0)
            return 0;
        std::memcpy(destination, bytes.constData() + consumed, size_t(count));
        consumed += count;
        return count;
    }

private:
    Counters &counts;
    QByteArray bytes;
    qint64 consumed = 0;
};

class ProtocolArchive final : public native::ResourceArchive
{
public:
    explicit ProtocolArchive(Counters &counts) : counts(counts) { ++counts.opened; }

    ~ProtocolArchive() override
    {
        require(counts.replies == 0, "protocol replies destroyed before provider");
        ++counts.destroyed;
    }

    QNetworkReply *request(const QString &name) override
    {
        ++counts.requested;
        lastName = name;
        if (refuse)
            return nullptr;
        latest = new ControlledReply(counts);
        return latest;
    }

    bool canStreamPlainImage(const QString &) const override { return false; }

    QPointer<ControlledReply> latest;
    QString lastName;
    bool refuse = false;

private:
    Counters &counts;
};

void waitFor(const std::function<bool()> &done, const char *message)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (!done() && elapsed.elapsed() < 2000) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(1);
    }
    require(done(), message);
}

void connectRequest(QTcpSocket &socket, const native::ResourceServer &server,
                    const QByteArray &request)
{
    socket.connectToHost(QHostAddress::LocalHost, server.port());
    require(socket.waitForConnected(), "connect protocol request");
    require(socket.write(request) == request.size(), "send protocol request");
    socket.flush();
}

QByteArray response(QTcpSocket &socket)
{
    QByteArray bytes;
    waitFor(
            [&] {
                bytes += socket.readAll();
                return socket.state() == QAbstractSocket::UnconnectedState;
            },
            "resource response closes connection");
    bytes += socket.readAll();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return bytes;
}

QByteArray body(const QByteArray &response)
{
    const int end = response.indexOf("\r\n\r\n");
    require(end >= 0, "HTTP response has complete headers");
    return response.mid(end + 4);
}
} // namespace

// Checks the resource provider: font identification from bytes, font obfuscation, ZIP CRCs, byte limits and local HTTP serving.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    initializeDiagnostics(dir.path());
    const auto logPath = dir.path() + "/events.jsonl";
    const auto path = dir.path() + "/book#part?name%20.kepub.epub";
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "create malformed fixture");
    file.write("not a ZIP");
    file.close();
    Counters counts;
    auto factory = [&]() -> std::unique_ptr<native::ResourceArchive> {
        return std::make_unique<Archive>(counts);
    };
    auto server = std::make_unique<native::ResourceServer>();
    require(!server->open(path, factory), "reject malformed publication");
    require(counts.opened == 0, "inspect before invoking provider factory");
    auto inspectionError = [&] {
        flushDiagnostics();
        QFile log(logPath);
        require(log.open(QIODevice::ReadOnly), "read archive inspection log");
        const auto bytes = log.readAll();
        require(!bytes.contains(path.toUtf8()), "archive inspection log disclosed book path");
        QJsonObject result;
        for (const auto &line : bytes.split('\n')) {
            const auto record = QJsonDocument::fromJson(line).object();
            if (record.value("event").toString() == "native-resource-failed"
                && record.value("stage").toString() == "publication-inspection") {
                result = record;
            }
        }
        return result.value("error_code").toString();
    };
    require(inspectionError() == "error.unsupported_publication_size",
            "malformed archive lost inspection reason");
    const auto encrypted = zip({ { "mimetype", "application/epub+zip" },
                                 { "META-INF/container.xml", "<container/>" },
                                 { "META-INF/encryption.xml", "<encryption/>" } });
    require(file.open(QIODevice::WriteOnly) && file.write(encrypted) == encrypted.size(),
            "write encryption metadata fixture");
    file.close();
    require(!server->open(path, factory) && counts.opened == 0,
            "encryption metadata reached resource provider");
    require(inspectionError()
                    == "error.this_publication_needs_unsupported_font_or_resource_handling",
            "encryption metadata lost inspection reason");
    const auto fontBytes = test::readerAssets().fontData("InstrumentSerif-Regular.ttf");
    require(!fontBytes.isEmpty(), "read real embedded font fixture");
    const auto obfuscate = [](QByteArray bytes, const QByteArray &key, int prefix) {
        for (int i = 0; i < qMin(prefix, int(bytes.size())); ++i)
            bytes[i] = char(uchar(bytes[i]) ^ uchar(key[i % key.size()]));
        return bytes;
    };
    const auto idpfKey = QCryptographicHash::hash("testidentifier", QCryptographicHash::Sha1);
    const auto adobeKey = QByteArray::fromHex("0123456789abcdef0123456789abcdef");
    const auto idpfFont = obfuscate(fontBytes, idpfKey, 1040);
    const auto adobeFont = obfuscate(fontBytes, adobeKey, 1024);
    QMap<QString, QByteArray> obfuscatedFiles = {
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          "<package xmlns='http://www.idpf.org/2007/opf' unique-identifier='book-id'><metadata xmlns:dc='http://purl.org/dc/elements/1.1/'><dc:identifier id='book-id'> test identifier </dc:identifier></metadata><manifest><item id='font' href='font.otf' media-type='application/vnd.ms-opentype'/></manifest></package>" },
        { "font.otf", idpfFont },
        { "META-INF/encryption.xml",
          "<encryption xmlns='urn:oasis:names:tc:opendocument:xmlns:container' xmlns:enc='http://www.w3.org/2001/04/xmlenc#'><enc:EncryptedData><enc:EncryptionMethod Algorithm='http://www.idpf.org/2008/embedding'/><enc:CipherData><enc:CipherReference URI='font.otf'/></enc:CipherData></enc:EncryptedData></encryption>" }
    };
    Publication inspection;
    QString reason;
    require(inspection.inspect(zip(obfuscatedFiles), &reason),
            "accept standard IDPF font metadata");
    auto legacy = obfuscatedFiles;
    legacy["META-INF/container.xml"].replace(
            "<rootfiles>",
            "<rootfiles><rootfile full-path='book.pdf' media-type='application/pdf'/>");
    legacy["book.opf"].replace("<dc:identifier ", "<dc-metadata><dc:identifier ");
    legacy["book.opf"].replace("</metadata>", "</dc-metadata></metadata>");
    require(inspection.inspect(zip(legacy), &reason),
            "Use the first OPF rendition and wrapped identifier for embedded fonts");
    const auto validMetadata = obfuscatedFiles.value("META-INF/encryption.xml");
    const auto validPackage = obfuscatedFiles.value("book.opf");
    auto adobeMetadata = validMetadata;
    adobeMetadata.replace("http://www.idpf.org/2008/embedding", "http://ns.adobe.com/pdf/enc#RC");
    auto adobePackage = validPackage;
    adobePackage.replace(
            "</metadata>",
            "<dc:identifier id='font-id'>urn:uuid:01234567-89ab-cdef-0123-456789abcdef</dc:identifier></metadata>");
    for (const auto &metadata : { validMetadata, adobeMetadata }) {
        obfuscatedFiles["META-INF/encryption.xml"] = metadata;
        obfuscatedFiles["font.otf"] = metadata == validMetadata ? idpfFont : adobeFont;
        for (const auto *mediaType :
             { "application/vnd.ms-opentype", "application/x-font-ttf",
               "application/x-font-truetype", "application/x-font-opentype",
               "application/font-sfnt", "font/sfnt", "font/otf", "font/ttf",
               "application/octet-stream", "application/xhtml+xml", "vendor/unknown", "" }) {
            obfuscatedFiles["book.opf"] = adobePackage;
            obfuscatedFiles["book.opf"].replace("application/vnd.ms-opentype", mediaType);
            require(inspection.inspect(zip(obfuscatedFiles), &reason), mediaType);
        }
        obfuscatedFiles["book.opf"].replace(" media-type=''", "");
        require(inspection.inspect(zip(obfuscatedFiles), &reason),
                "accept a font with no media type");
        obfuscatedFiles["book.opf"].replace("font.otf", "resource.bin");
        obfuscatedFiles["META-INF/encryption.xml"].replace("font.otf", "resource.bin");
        obfuscatedFiles["resource.bin"] = obfuscatedFiles.take("font.otf");
        require(inspection.inspect(zip(obfuscatedFiles), &reason),
                "identify a font without its extension");
        obfuscatedFiles["font.otf"] = obfuscatedFiles.take("resource.bin");
        obfuscatedFiles["book.opf"] = adobePackage;
        obfuscatedFiles["META-INF/encryption.xml"] = metadata;
        const bool idpf = metadata == validMetadata;
        for (const auto &bytes : { QByteArray(), QByteArray("<html><body>Not a font</body></html>"),
                                   QByteArray("OTTO"), fontBytes.left(100) }) {
            obfuscatedFiles["font.otf"] =
                    obfuscate(bytes, idpf ? idpfKey : adobeKey, idpf ? 1040 : 1024);
            if (bytes.isEmpty())
                require(!inspection.inspect(zip(obfuscatedFiles), &reason),
                        "Empty ZIP entry accepted");
            else
                require(inspection.inspect(zip(obfuscatedFiles), &reason)
                                && inspection.skippedFonts().contains("font.otf")
                                && !inspection.names().contains("font.otf"),
                        "Invalid optional font was exposed to the renderer");
        }
        obfuscatedFiles["font.otf"] = fontBytes;
        require(inspection.inspect(zip(obfuscatedFiles), &reason)
                        && inspection.skippedFonts().contains("font.otf"),
                "A mismatched optional font blocked the book");
        for (const auto &use : { "<spine toc='font'/>", "<spine><itemref idref='font'/></spine>",
                                 "<spine page-map='font'/>" }) {
            auto files = obfuscatedFiles;
            files["book.opf"].replace("</package>", QByteArray(use) + "</package>");
            require(!inspection.inspect(zip(files), &reason), "Skipped required content");
        }
        for (const auto &type : { "application/octet-stream", "font/unknown",
                                  "application/x-font-unknown", "font/ttf' properties='nav" }) {
            auto files = obfuscatedFiles;
            files["book.opf"].replace("application/vnd.ms-opentype", type);
            require(!inspection.inspect(zip(files), &reason), "Skipped navigation or unknown data");
        }
    }
    obfuscatedFiles["META-INF/encryption.xml"] = adobeMetadata;
    obfuscatedFiles["font.otf"] = adobeFont;
    obfuscatedFiles["book.opf"] = adobePackage;
    require(inspection.inspect(zip(obfuscatedFiles), &reason),
            "accept Adobe font metadata with a separate UUID");
    {
        auto corrupted = zip(obfuscatedFiles);
        const int at = corrupted.indexOf(adobeFont);
        require(at >= 0, "locate obfuscated font payload");
        corrupted[at + adobeFont.size() - 1] ^= 1;
        require(!inspection.inspect(corrupted, &reason), "reject a font with a bad ZIP CRC");
        auto files = obfuscatedFiles;
        auto padded = fontBytes + QByteArray(Publication::maxResource - fontBytes.size(), '\0');
        files["font.otf"] = obfuscate(padded, adobeKey, 1024);
        require(inspection.inspect(zip(files), &reason), "accept a font at the resource limit");
        files["font.otf"].append('\0');
        require(inspection.inspect(zip(files), &reason)
                        && inspection.skippedFonts().contains("font.otf")
                        && !inspection.sizes().contains("font.otf")
                        && !inspection.names().contains("font.otf"),
                "omit an oversized font from the available resources");
        const auto optionalFontPackage = files.value("book.opf");
        files["book.opf"].replace("</package>", "<spine><itemref idref='font'/></spine></package>");
        require(!inspection.inspect(zip(files), &reason),
                "do not skip an obfuscated spine item labeled as a font");
        files["book.opf"] = optionalFontPackage;
        files["book.opf"].replace("application/vnd.ms-opentype", "application/xhtml+xml");
        require(!inspection.inspect(zip(files), &reason),
                "do not skip an unverified oversized item declared as XHTML");
        files["book.opf"] = optionalFontPackage;
        files["font.otf"].chop(1);
        const auto declaration =
                adobeMetadata.mid(adobeMetadata.indexOf("<enc:EncryptedData>"),
                                  adobeMetadata.indexOf("</encryption>")
                                          - adobeMetadata.indexOf("<enc:EncryptedData>"));
        const auto addFont = [&](const QByteArray &name, const QByteArray &bytes) {
            files[QString::fromLatin1(name)] = bytes;
            files["book.opf"].replace("</manifest>",
                                      "<item id='" + name + "' href='" + name
                                              + "' media-type='font/otf'/></manifest>");
            auto entry = declaration;
            entry.replace("font.otf", name);
            files["META-INF/encryption.xml"].replace("</encryption>", entry + "</encryption>");
        };
        for (int i = 1; i < Publication::maxBytes / Publication::maxResource; ++i)
            addFont("font" + QByteArray::number(i) + ".bin", files.value("font.otf"));
        QBuffer source;
        source.setData(zip(files));
        require(source.open(QIODevice::ReadOnly) && inspection.inspect(source, &reason),
                "accept fonts at the total inspection budget");
        require(inspection.skippedFonts().isEmpty() && inspection.names().contains("font.otf"),
                "a new inspection clears skipped fonts");
        source.close();
        addFont("extra.bin", adobeFont);
        source.setData(zip(files));
        require(source.open(QIODevice::ReadOnly) && inspection.inspect(source, &reason),
                "open a book whose fonts exceed the total inspection budget");
        require(inspection.sizes().contains("extra.bin")
                        && !inspection.sizes().contains("font3.bin")
                        && inspection.skippedFonts() == QSet<QString>{ "font3.bin" },
                "prefer the smallest font even when its declaration comes last");
        source.close();
        files["book.opf"].replace("</package>",
                                  "<spine><itemref idref='font3.bin'/></spine></package>");
        source.setData(zip(files));
        require(source.open(QIODevice::ReadOnly) && !inspection.inspect(source, &reason),
                "do not skip a spine item when the total font budget is exhausted");
    }
    obfuscatedFiles["book.opf"] = validPackage;
    require(!inspection.inspect(zip(obfuscatedFiles), &reason),
            "reject Adobe font metadata without a UUID");
    for (const auto &replacement :
         { QPair<QByteArray, QByteArray>{ "font.otf", "book.opf" },
           { "font.otf", "missing.otf" },
           { "http://ns.adobe.com/pdf/enc#RC", "http://www.w3.org/2001/04/xmlenc#aes128-cbc" } }) {
        obfuscatedFiles["book.opf"] = adobePackage;
        obfuscatedFiles["META-INF/encryption.xml"] = adobeMetadata;
        obfuscatedFiles["META-INF/encryption.xml"].replace(replacement.first, replacement.second);
        require(!inspection.inspect(zip(obfuscatedFiles), &reason),
                "reject unsupported Adobe resource handling");
    }
    obfuscatedFiles["book.opf"] = validPackage;
    obfuscatedFiles["font.otf"] = idpfFont;
    for (const auto &replacement :
         { QPair<QByteArray, QByteArray>{ "http://www.idpf.org/2008/embedding", "urn:unknown" },
           { "font.otf", "book.opf" },
           { "font.otf", "missing.otf" },
           { "font.otf", "../font.otf" },
           { "font.otf", "font%2Fotf" },
           { "font.otf", "%2e%2e/font.otf" },
           { "font.otf", "https://invalid.test/font.otf" },
           { "http://www.w3.org/2001/04/xmlenc#", "urn:wrong-namespace" },
           { "enc:CipherReference", "enc:CipherValue" } }) {
        obfuscatedFiles["META-INF/encryption.xml"] = validMetadata;
        obfuscatedFiles["META-INF/encryption.xml"].replace(replacement.first, replacement.second);
        require(!inspection.inspect(zip(obfuscatedFiles), &reason),
                "reject unsupported or ambiguous encryption metadata");
    }
    {
        // Links are percent-encoded. The archive has the decoded names.
        auto files = obfuscatedFiles;
        files["my f.otf"] = files.take("font.otf");
        files["chapter 1.xhtml"] = "<html/>";
        files["book.opf"].replace("font.otf", "my%20f.otf");
        files["book.opf"].replace("</manifest>",
                                  "<item id='c' href='chapter%201.xhtml' "
                                  "media-type='application/xhtml+xml'/></manifest>");
        files["META-INF/encryption.xml"] = validMetadata;
        files["META-INF/encryption.xml"].replace("font.otf", "my%20f.otf");
        require(inspection.inspect(zip(files), &reason),
                "accept percent-encoded links next to an obfuscated font");
        files["book.opf"].replace("chapter%201.xhtml", "%2e%2e/chapter.xhtml");
        require(!inspection.inspect(zip(files), &reason),
                "reject an encoded link that leaves the publication");
        files = obfuscatedFiles;
        files["META-INF/encryption.xml"] = validMetadata;
        files.remove("font.otf");
        require(inspection.inspect(zip(files), &reason),
                "accept a listed font that the archive does not have");
    }
    obfuscatedFiles["META-INF/encryption.xml"] =
            "<!DOCTYPE encryption [<!ENTITY target 'font.otf'>]>" + validMetadata;
    require(!inspection.inspect(zip(obfuscatedFiles), &reason), "reject encryption metadata DTD");
    auto repeated = validMetadata;
    const auto declaration = validMetadata.mid(
            validMetadata.indexOf("<enc:EncryptedData>"),
            validMetadata.indexOf("</encryption>") - validMetadata.indexOf("<enc:EncryptedData>"));
    repeated.replace("</encryption>", declaration + "</encryption>");
    obfuscatedFiles["META-INF/encryption.xml"] = repeated;
    require(!inspection.inspect(zip(obfuscatedFiles), &reason),
            "reject repeated obfuscated font target");
    obfuscatedFiles["META-INF/encryption.xml"] = validMetadata;
    for (const auto &replacement :
         { QPair<QByteArray, QByteArray>{ "http://www.idpf.org/2007/opf", "urn:wrong" },
           { "<manifest>", "<manifest xmlns='urn:wrong'>" },
           { "<metadata ", "<outside><metadata " } }) {
        obfuscatedFiles["book.opf"] = validPackage;
        obfuscatedFiles["book.opf"].replace(replacement.first, replacement.second);
        if (replacement.first == "<metadata ")
            obfuscatedFiles["book.opf"].replace("</metadata>", "</metadata></outside>");
        require(!inspection.inspect(zip(obfuscatedFiles), &reason),
                "reject invalid package font declarations");
    }
    obfuscatedFiles["book.opf"] = validPackage;
    obfuscatedFiles["META-INF/encryption.xml"] = validMetadata;
    obfuscatedFiles["book.opf"].replace("id='book-id'", "id='other'");
    require(!inspection.inspect(zip(obfuscatedFiles), &reason), "reject missing unique identifier");
    obfuscatedFiles["META-INF/license.lcpl"] = "{}";
    OpeningResult protectedResult;
    require(!inspection.inspect(zip(obfuscatedFiles), &reason, &protectedResult)
                    && inspection.protectedBook() && protectedResult.failure()
                    && protectedResult.failure()->kind == OpeningFailureKind::Protected,
            "font metadata must not bypass LCP detection");
    {
        const QMap<QString, QByteArray> plain{ { "mimetype", "application/epub+zip" },
                                               { "META-INF/container.xml", "<container/>" },
                                               { "chapter.xhtml", "<html/>" },
                                               { "images/caf?.jpg", "image" } };
        auto files = plain;
        files.remove("mimetype");
        require(inspection.inspect(zip(files), &reason) && !inspection.names().contains("mimetype"),
                "accept a publication without a mimetype file");
        auto latin1 = zip(plain);
        latin1.replace("images/caf?.jpg", "images/caf\xe9.jpg");
        require(inspection.inspect(latin1, &reason) && inspection.names().size() == 3
                        && inspection.sizes().size() == 3,
                "leave out a file whose name is not UTF-8");
        require(inspection.inspect(zip(plain) + QByteArray(8192, '\0'), &reason),
                "accept extra bytes after the archive");
        // The end record of a stored archive inside a cut off file is not the end of that file.
        const auto inner = zip(plain);
        require(!inspection.inspect(QByteArray(100, 'x') + inner + QByteArray(100, 'x'), &reason),
                "reject an archive that is only part of the file");
    }
    QImage image(3, 2, QImage::Format_ARGB32);
    image.fill(Qt::black);
    QByteArray png;
    QBuffer imageOutput(&png);
    require(imageOutput.open(QIODevice::WriteOnly) && image.save(&imageOutput, "PNG"),
            "create public image fixture");
    const auto largePng = png + QByteArray(ResourceCache::blockBytes * 2, 'x');
    const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' width='3' height='2'></svg>";
    const auto bytes = zip(
            { { "mimetype", "application/epub+zip" },
              { "META-INF/container.xml",
                "<container><rootfiles><rootfile full-path='book.opf'/></rootfiles></container>" },
              { "book.opf",
                "<package><manifest><item id='chapter' href='chapter.xhtml' media-type='application/xhtml+xml'/></manifest><spine><itemref idref='chapter'/></spine></package>" },
              { "chapter.xhtml", "<html><body>Test</body></html>" },
              { QString::fromUtf8("notes/caf\xc3\xa9.xhtml"), "encoded filename" },
              { "image.png", largePng },
              { "image.svg", svg } });
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
            "write publication fixture");
    file.close();
    int refused = 0;
    require(!server->open(path,
                          [&]() -> std::unique_ptr<native::ResourceArchive> {
                              ++refused;
                              return {};
                          }),
            "provider refusal stops opening");
    require(refused == 1 && !server->active() && server->port() == 0,
            "refused provider exposes no endpoint");
    auto token = std::make_shared<int>(1);
    std::weak_ptr<int> borrowed = token;
    require(server->open(path, [&, token] { return factory(); }), "open accepted provider");
    token.reset();
    require(borrowed.expired(), "factory callback is not retained");
    require(counts.opened == 1 && server->active(), "one provider owns active endpoint");
    require(!server->open(path, factory) && counts.opened == 1,
            "duplicate open does not create provider");
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, server->port());
    require(socket.waitForConnected(), "connect pending request");
    QUrl route;
    route.setPath("/EPUBPATH" + path, QUrl::DecodedMode);
    socket.write("GET " + route.toEncoded()
                 + " HTTP/1.1\r\nfilename: chapter.xhtml\r\nX-Kobalt-Secret: " + resourceSecret()
                 + "\r\n\r\n");
    socket.flush();
    QElapsedTimer elapsed;
    elapsed.start();
    while (!counts.requested && elapsed.elapsed() < 2000) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    require(counts.requested == 1 && counts.replies == 1, "request remains pending during release");
    server.reset();
    require(counts.destroyed == 1 && counts.replies == 0 && counts.aborted == 1,
            "cancel reply before releasing provider");

    Counters streamedCounts;
    native::ResourceServer streamed;
    require(streamed.open(path, [&] { return std::make_unique<Archive>(streamedCounts, true); }),
            "open provider that permits plaintext image streaming");
    for (bool dimensions : { false, true }) {
        QTcpSocket client;
        connectRequest(client, streamed,
                       "GET " + route.toEncoded()
                               + " HTTP/1.1\r\nfilename: image.png\r\nX-Kobalt-Secret: "
                               + resourceSecret() + "\r\n"
                               + (dimensions ? QByteArray("X-Kobalt-Image-Dimensions: 1\r\n")
                                             : QByteArray())
                               + "\r\n");
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 206 "), "plaintext image request succeeds");
        require(streamedCounts.requested == 0,
                "plaintext image stream bypasses whole-file provider replies");
        if (dimensions) {
            require(body(reply).isEmpty() && reply.contains("X-Kobalt-Image-Dimensions: 1 3 2\r\n"),
                    "plaintext image dimensions do not transfer the body");
        } else {
            require(body(reply) == largePng,
                    "plaintext image stream preserves every byte across blocks");
        }
    }

    // The path can be replaced while the original archive is still open.
    // Only the provider can supply a reply for the original book now.
    require(QFile::rename(path, path + ".old") && file.open(QIODevice::WriteOnly)
                    && file.write(bytes) == bytes.size(),
            "replace the publication with an identical copy");
    file.close();
    {
        QTcpSocket client;
        connectRequest(client, streamed,
                       "GET " + route.toEncoded()
                               + " HTTP/1.1\r\nfilename: image.png\r\nX-Kobalt-Secret: "
                               + resourceSecret() + "\r\n\r\n");
        waitFor([&] { return streamedCounts.requested || client.bytesAvailable(); },
                "process the image request after replacement");
        require(streamedCounts.requested == 1,
                "do not stream images from a replacement archive under the original provider");
        client.abort();
        waitFor([&] { return !streamedCounts.replies; }, "release the fallback request");
    }

    Counters protocolCounts;
    ProtocolArchive *provider = nullptr;
    ImageState nativeImage;
    nativeImage.pixels.fill(Qt::red);
    native::ResourceServer protocol(
            nullptr,
            [&](const QByteArray &type,
                const QByteArray &reference) -> std::unique_ptr<NativeImage> {
                if (type != "image/x-test-native")
                    return {};
                require(reference == "native-image-reference",
                        "Pass the complete native reference to the host");
                return std::make_unique<TestNativeImage>(nativeImage, provider->latest);
            });
    require(protocol.open(path,
                          [&] {
                              auto archive = std::make_unique<ProtocolArchive>(protocolCounts);
                              provider = archive.get();
                              return archive;
                          }),
            "open controlled protocol provider");
    const QByteArray firstLine = "GET " + route.toEncoded() + " HTTP/1.1\r\n";
    const QByteArray auth = "X-Kobalt-Secret: " + resourceSecret() + "\r\n";
    const QByteArray filename = "filename: chapter.xhtml\r\n";
    const QList<QByteArray> rejected = {
        firstLine + filename + "\r\n",
        firstLine + filename + "X-Kobalt-Secret: wrong\r\n\r\n",
        firstLine + filename + auth + auth + "\r\n",
        "POST " + route.toEncoded() + " HTTP/1.1\r\n" + filename + auth + "\r\n",
        "GET /other HTTP/1.1\r\n" + filename + auth + "\r\n",
        firstLine + auth + "\r\n",
        firstLine + "filename: missing.xhtml\r\n" + auth + "\r\n",
        firstLine + filename + filename + auth + "\r\n",
        firstLine + filename + auth + "\r\ntrailing-body",
        firstLine + filename + auth + "X-Kobalt-Image-Dimensions: 2\r\n\r\n",
        firstLine + filename + auth
                + "X-Kobalt-Image-Dimensions: 1\r\nX-Kobalt-Image-Dimensions: 1\r\n\r\n",
        firstLine + filename + auth + "X-Kobalt-Image-Dimensions: 1\r\n\r\n",
        QByteArray(16 * 1024, 'x')
    };
    for (const auto &request : rejected) {
        QTcpSocket client;
        connectRequest(client, protocol, request);
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 404 ") && body(reply).isEmpty(),
                "invalid or unauthenticated request rejected without content");
        require(protocolCounts.requested == 0, "rejected request does not reach provider");
    }

    const QByteArray validRequest = firstLine + filename + auth + "\r\n";
    {
        QTcpSocket client;
        connectRequest(client, protocol, validRequest.left(validRequest.size() - 2));
        QCoreApplication::processEvents();
        require(protocolCounts.requested == 0, "incomplete headers do not reach provider");
        client.write("\r\n");
        client.flush();
        waitFor([&] { return bool(provider->latest); },
                "fragmented request reaches provider after terminator");
        const QByteArray payload(ResourceCache::blockBytes * 2 + 17, 'p');
        provider->latest->append(payload.left(51));
        provider->latest->append(payload.mid(51));
        provider->latest->complete(payload.size());
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 206 ") && body(reply) == payload,
                "stream provider chunks into exact multi-block response");
        require(reply.contains("Content-Length: " + QByteArray::number(payload.size()) + "\r\n"),
                "response declares exact payload length");
        require(protocolCounts.replies == 0, "completed transfer releases native reply");
    }
    {
        QTcpSocket client;
        const QString name = QString::fromUtf8("notes/caf\xc3\xa9.xhtml");
        connectRequest(client, protocol,
                       firstLine + "FiLeNaMe: " + QUrl::toPercentEncoding(name) + "\r\n"
                               + auth.toLower() + "\r\n");
        waitFor([&] { return bool(provider->latest); }, "encoded filename reaches provider");
        require(provider->lastName == name, "provider receives decoded Unicode filename");
        provider->latest->complete(0);
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 206 ") && body(reply).isEmpty(),
                "empty successful resource is distinct from failure");
    }
    for (int failure = 0; failure < 3; ++failure) {
        QTcpSocket client;
        connectRequest(client, protocol, validRequest);
        waitFor([&] { return bool(provider->latest); }, "failure request reaches provider");
        provider->latest->append("partial");
        if (failure == 0)
            provider->latest->complete({}, QNetworkReply::ContentNotFoundError);
        else
            provider->latest->complete(failure == 1 ? QVariant() : QVariant(99));
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 404 ") && body(reply).isEmpty(),
                "provider error or invalid length never exposes partial bytes");
    }
    {
        provider->refuse = true;
        QTcpSocket client;
        connectRequest(client, protocol, validRequest);
        require(response(client).startsWith("HTTP/1.1 404 "), "missing native reply rejected");
        provider->refuse = false;
    }
    {
        QTcpSocket client;
        connectRequest(client, protocol,
                       firstLine + "filename: image.png\r\n" + auth
                               + "X-Kobalt-Image-Dimensions: 1\r\n\r\n");
        waitFor([&] { return bool(provider->latest); }, "image dimension request reaches provider");
        provider->latest->append(png);
        provider->latest->complete(png.size());
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 206 ")
                        && reply.contains("X-Kobalt-Image-Dimensions: 1 3 2\r\n")
                        && body(reply).isEmpty(),
                "dimension probe returns dimensions without image body");
    }
    {
        QTcpSocket client;
        connectRequest(client, protocol, firstLine + "filename: image.svg\r\n" + auth + "\r\n");
        waitFor([&] { return bool(provider->latest); }, "SVG request reaches provider");
        provider->latest->append("native-image-reference");
        provider->latest->complete(22, QNetworkReply::NoError, "image/x-test-native");
        require(body(response(client)) == svg,
                "native SVG reference uses validated plaintext vector source");
    }
    require(nativeImage.sizes == 0 && nativeImage.reads == 0 && nativeImage.destroyed == 1,
            "A validated vector source needs no native raster conversion");
    {
        // A turn interrupts a pending native image without blacklisting it.
        // The retry must deliver the host pixels, not a PNG or the ZIP image.
        auto lease = std::make_shared<SourceLease>();
        auto factory = protocol.resources(lease);
        require(bool(factory), "Cannot create native resource factory");
        nativeImage.plain = false;
        const int start = protocolCounts.requested;
        std::atomic_bool current{ true }, done{ false };
        std::thread worker([&] {
            auto cache = factory({ { "image.png", 512 * 1024 } }, {}, {});
            const auto name = QStringLiteral("image.png");
            require(cache->deferredImageSize(name) == QSize(3, 2) && !cache->imageReady(name),
                    "A native probe failed to defer its pixels");
            require(!cache->loadNextImage([&] { return current.load(); })
                            && cache->error().isEmpty()
                            && cache->statistics()["image_error"].toString().isEmpty()
                            && cache->statistics()["pending_images"].toInt() == 1,
                    "A superseded transfer lost its retry or raised an image error");
            require(cache->loadNextImage()
                            && cache->nativeRaster(name).pixel(0, 0) == qRgb(255, 0, 0)
                            && cache->statistics()["allocated_bytes"].toDouble() == 0,
                    "Native raster transfer encoded or lost the host pixels");
            lease->revoke();
            require(cache->nativeRaster(name).isNull(), "Revocation exposed native pixels");
            done = true;
        });
        for (int i = 1; i <= 3; ++i) {
            waitFor([&] { return protocolCounts.requested == start + i; },
                    "Native image request did not reach the provider");
            if (i == 2) {
                current = false;
            } else {
                provider->latest->append("native-image-reference");
                provider->latest->complete(22, QNetworkReply::NoError, "image/x-test-native");
            }
        }
        waitFor([&] { return done.load() && protocolCounts.replies == 0; },
                "Deferred request did not release its native reply");
        worker.join();
    }
    for (int mode = 0; mode < 5; ++mode) {
        nativeImage.plain = mode != 1;
        nativeImage.size = mode == 2 ? QSize(4, 2) : QSize(3, 2);
        const bool dimensions = mode == 3;
        if (mode == 4)
            nativeImage.pixels = {};
        const int reads = nativeImage.reads;
        const int destroyed = nativeImage.destroyed;
        QTcpSocket client;
        connectRequest(client, protocol,
                       firstLine + "filename: image.png\r\n" + auth
                               + (dimensions ? "X-Kobalt-Image-Dimensions: 1\r\n" : "") + "\r\n");
        waitFor([&] { return bool(provider->latest); }, "native image request reaches provider");
        provider->latest->append("native-image-reference");
        // A failed decoder must be used rather than bypassed by plaintext.
        if (mode == 4)
            nativeImage.plain = false;
        provider->latest->complete(22, QNetworkReply::NoError, "image/x-test-native");
        const auto reply = response(client);
        if (dimensions) {
            require(reply.startsWith("HTTP/1.1 206 ")
                            && reply.contains("X-Kobalt-Image-Dimensions: 1 3 2\r\n")
                            && body(reply).isEmpty() && nativeImage.reads == reads,
                    "Native dimension probes must not decode or transfer pixels");
        } else if (mode == 0) {
            require(body(reply) == largePng && nativeImage.reads == reads,
                    "Matching plaintext can bypass native decoding when the host allows it");
        } else if (mode == 4) {
            require(reply.startsWith("HTTP/1.1 404 ") && body(reply).isEmpty(),
                    "A failed native decode must not expose reference bytes");
        } else {
            const auto decoded = QImage::fromData(body(reply));
            require(!decoded.isNull() && decoded.pixel(0, 0) == qRgb(255, 0, 0)
                            && nativeImage.reads == reads + 1,
                    "Native effects or mismatched dimensions must keep the host decode path");
        }
        require(nativeImage.destroyed == destroyed + 1,
                "Each native decoder is released before its reply");
    }
    {
        const int aborted = protocolCounts.aborted;
        QTcpSocket client;
        connectRequest(client, protocol, validRequest);
        waitFor([&] { return bool(provider->latest); },
                "pending request reaches provider before disconnect");
        client.abort();
        waitFor([&] { return protocolCounts.replies == 0; },
                "client disconnect releases provider reply");
        require(protocolCounts.aborted == aborted + 1,
                "client disconnect aborts pending reply once");
    }
    {
        QTcpSocket client;
        connectRequest(client, protocol, validRequest);
        waitFor([&] { return bool(provider->latest); }, "bounded transfer reaches provider");
        provider->latest->append(QByteArray(ResourceCache::budgetBytes + 1, 'x'));
        const auto reply = response(client);
        require(reply.startsWith("HTTP/1.1 404 ") && body(reply).isEmpty(),
                "over-budget native reply rejected without partial content");
        require(protocolCounts.replies == 0, "over-budget transfer releases its reply");
    }
    {
        const int requests = protocolCounts.requested;
        std::vector<std::unique_ptr<QTcpSocket>> clients;
        for (int i = 0; i < 4; ++i) {
            auto client = std::make_unique<QTcpSocket>();
            connectRequest(*client, protocol, validRequest);
            waitFor([&] { return protocolCounts.requested == requests + i + 1; },
                    "allowed concurrent transfer reaches provider");
            clients.push_back(std::move(client));
        }
        require(protocolCounts.replies == 4, "four transfers can remain pending together");
        QTcpSocket excess;
        connectRequest(excess, protocol, validRequest);
        require(response(excess).isEmpty(), "excess connection closed before resource transfer");
        require(protocolCounts.requested == requests + 4,
                "excess connection does not invoke provider");
        for (const auto &client : clients)
            client->abort();
        waitFor([&] { return protocolCounts.replies == 0; },
                "disconnected concurrent transfers release all replies");
        QTcpSocket recovered;
        connectRequest(recovered, protocol, validRequest);
        waitFor([&] { return bool(provider->latest); },
                "released transfer slots accept another request");
        provider->latest->append("recovered");
        provider->latest->complete(9);
        require(body(response(recovered)) == "recovered",
                "server remains usable after limits and cancellation");
    }
    // Let the resource network stop through the normal application shutdown.
    qt::later(0, &app, &QCoreApplication::quit);
    app.exec();
    qInfo("PASS: provider lifetime, authentication, request validation, streamed replies, failures, image probes and cancellation");
}
