#include "plain_archive.h"
#include "publication/publication.h"
#include "hosts/kobo/common/local_book_path.h"
#include "check.h"
#include "zip_fixture.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QTemporaryDir>
using namespace kobalt;
using test::zipFixture::zip;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const auto path = dir.path() + "/12345678-1234-1234-1234-123456789abc";
    QMap<QString, QByteArray> files = {
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container><rootfiles><rootfile full-path='book.opf'/></rootfiles></container>" },
        { "book.opf",
          "<package><manifest><item id='first' href='first.xhtml' media-type='application/xhtml+xml'/><item id='later' href='later.xhtml' media-type='application/xhtml+xml'/></manifest><spine><itemref idref='first'/><itemref idref='later'/></spine></package>" },
        { "first.xhtml", "<html><body><p>Plain first chapter.</p></body></html>" },
        { "later.xhtml", "<html><body><p>Plain later chapter.</p></body></html>" }
    };
    for (const auto &relative : { QStringLiteral(".sync/.books/.hidden.epub"),
                                  QStringLiteral(".kobo/dropbox/.nested/book.epub"),
                                  QStringLiteral(".kobo/google_drive/book.epub"),
                                  QStringLiteral(".adds/kobocloud/books/book.epub"),
                                  QStringLiteral("third-party-sync/books/book#part?%20.epub"),
                                  QStringLiteral("third-party-sync/books/extensionless") }) {
        const auto bookPath = dir.path() + '/' + relative;
        require(QDir().mkpath(QFileInfo(bookPath).absolutePath()), "create sync folder");
        QFile book(bookPath);
        const auto bytes = zip(files);
        require(book.open(QIODevice::WriteOnly) && book.write(bytes) == bytes.size(),
                "write sync EPUB");
        book.close();
        QFile source(localReaderBookPath("file://" + bookPath));
        Publication publication;
        QString error;
        require(source.open(QIODevice::ReadOnly) && publication.inspect(source, &error),
                "EPUB in a hidden or sync folder failed inspection");
        require(!publication.protectedBook(), "Unprotected sync EPUB was treated as protected");
        source.close();
        const auto linkedPath = bookPath + ".link";
        require(QFile::link(bookPath, linkedPath), "create EPUB symlink");
        QFile linked(localReaderBookPath("file://" + linkedPath));
        require(linked.open(QIODevice::ReadOnly) && publication.inspect(linked, &error),
                "Local EPUB symlink failed inspection");
        linked.close();

        auto protectedFiles = files;
        protectedFiles["META-INF/license.lcpl"] = "{}";
        const auto protectedBytes = zip(protectedFiles);
        require(book.open(QIODevice::WriteOnly | QIODevice::Truncate)
                        && book.write(protectedBytes) == protectedBytes.size(),
                "write protected sync EPUB");
        book.close();
        require(source.open(QIODevice::ReadOnly) && !publication.inspect(source, &error)
                        && publication.protectedBook(),
                "Protected EPUB in a hidden or sync folder escaped protection checks");
    }
    std::unique_ptr<native::ResourceArchive> archive;
    auto save = [&](bool badCrc = false) {
        archive.reset();
        QFile file(path);
        const auto bytes = zip(files, badCrc ? QStringLiteral("later.xhtml") : QString());
        require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
                "write fixture");
        file.close();
        // No Nickel objects or keys are needed by the default implementation.
        archive = native::openPlainArchive(path);
        require(bool(archive), "open plain archive");
    };
    save();
    std::unique_ptr<QNetworkReply> chapter(archive->request("later.xhtml"));
    require(chapter && chapter->error() == QNetworkReply::NoError
                    && chapter->readAll() == files["later.xhtml"],
            "Extensionless store book must return the original chapter bytes without Nickel");
    chapter.reset();
    require(!archive->request("../first.xhtml") && !archive->request("missing.xhtml"),
            "unlisted paths rejected");
    save(true);
    std::unique_ptr<QNetworkReply> corrupt(archive->request("later.xhtml"));
    require(corrupt && corrupt->error() != QNetworkReply::NoError && corrupt->readAll().isEmpty(),
            "CRC failure exposes no partial bytes");
    corrupt.reset();
    archive.reset();
    require(!native::openPlainArchive(dir.path() + "/missing.epub"), "missing archive rejected");
    qInfo("PASS: direct ZIP reading, CRC failure, paths and provider lifetime");
}
