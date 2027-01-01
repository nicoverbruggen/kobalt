#include "epub_images.h"
#include "hosts/android/library_open.h"
#include "library/arrangement.h"
#include "library/book_metadata.h"
#include "library/library_index.h"
#include "library/library_store.h"
#include "library/scanner.h"
#include "publication/whole_book_memory.h"
#include "storage/record_writer.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/document_title.h"
#include "support/main_thread.h"
#include <QSqlQuery>
#include <QSemaphore>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtEndian>
#include <algorithm>
#include <zlib.h>
#include "check.h"

using namespace kobalt::library;

namespace {
void u16(QByteArray &out, quint16 value)
{
    const auto little = qToLittleEndian(value);
    out.append(reinterpret_cast<const char *>(&little), 2);
}

void u32(QByteArray &out, quint32 value)
{
    const auto little = qToLittleEndian(value);
    out.append(reinterpret_cast<const char *>(&little), 4);
}

// A stored ZIP archive, enough for the publication reader.
QByteArray zip(const QVector<QPair<QString, QByteArray>> &members)
{
    QByteArray archive, directory;
    for (const auto &member : members) {
        const auto name = member.first.toUtf8();
        const auto &data = member.second;
        const quint32 offset = archive.size(),
                      crc = crc32(0, reinterpret_cast<const Bytef *>(data.constData()),
                                  data.size());
        u32(archive, 0x04034b50);
        u16(archive, 20);
        u16(archive, 0x800);
        u16(archive, 0);
        u32(archive, 0);
        u32(archive, crc);
        u32(archive, data.size());
        u32(archive, data.size());
        u16(archive, name.size());
        u16(archive, 0);
        archive += name + data;
        u32(directory, 0x02014b50);
        u16(directory, 20);
        u16(directory, 20);
        u16(directory, 0x800);
        u16(directory, 0);
        u32(directory, 0);
        u32(directory, crc);
        u32(directory, data.size());
        u32(directory, data.size());
        u16(directory, name.size());
        u16(directory, 0);
        u16(directory, 0);
        u16(directory, 0);
        u16(directory, 0);
        u32(directory, 0);
        u32(directory, offset);
        directory += name;
    }
    const quint32 offset = archive.size();
    archive += directory;
    u32(archive, 0x06054b50);
    u16(archive, 0);
    u16(archive, 0);
    u16(archive, members.size());
    u16(archive, members.size());
    u32(archive, directory.size());
    u32(archive, offset);
    u16(archive, 0);
    return archive;
}

QByteArray png(QSize size)
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(Qt::darkBlue);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

const QByteArray container =
        "<?xml version=\"1.0\"?><container version=\"1.0\" "
        "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles>"
        "<rootfile full-path=\"OEBPS/content.opf\" "
        "media-type=\"application/oebps-package+xml\"/></rootfiles></container>";

QByteArray epub(const QString &title, const QString &author, bool epub3Cover,
                QSize coverPixels = { 600, 900 }, QVector<QPair<QString, QByteArray>> extra = {},
                const QString &extraMetadata = {})
{
    const auto manifestCover = epub3Cover
            ? QString("<item id=\"c\" href=\"images/cover%20art.png\" "
                      "media-type=\"image/png\" properties=\"cover-image\"/>")
            : QString("<item id=\"cover-id\" href=\"images/cover%20art.png\" "
                      "media-type=\"image/png\"/>");
    const auto meta =
            epub3Cover ? QString() : QString("<meta name=\"cover\" content=\"cover-id\"/>");
    const auto package =
            QString("<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\">"
                    "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>%1</dc:title>"
                    "<dc:creator>%2</dc:creator>%3</metadata><manifest>%4"
                    "<item id=\"t\" href=\"text.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
                    "<spine><itemref idref=\"t\"/></spine></package>")
                    .arg(title.toHtmlEscaped(), author.toHtmlEscaped(), meta + extraMetadata,
                         manifestCover)
                    .toUtf8();
    QVector<QPair<QString, QByteArray>> members{ { "mimetype", "application/epub+zip" },
                                                 { "META-INF/container.xml", container },
                                                 { "OEBPS/content.opf", package },
                                                 { "OEBPS/text.xhtml", "<html/>" },
                                                 { "OEBPS/images/cover art.png",
                                                   png(coverPixels) } };
    members += extra;
    return zip(members);
}

BookMetadata metadataOf(const QByteArray &bytes)
{
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    return readBookMetadata(buffer);
}

void write(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
            "Cannot write fixture");
}

Book book(const QString &key, const QString &title, const QString &author, qint64 added,
          qint64 opened = 0, bool finished = false)
{
    Book result;
    result.key = key;
    result.name = key + ".epub";
    result.title = title;
    result.author = author;
    result.added = added;
    result.opened = opened;
    result.finished = finished;
    return result;
}

QStringList titles(const QVector<const Book *> &books)
{
    QStringList result;
    for (const auto *item : books)
        result.append(item->displayTitle());
    return result;
}

bool sameBook(const Book &a, const Book &b)
{
    return a.key == b.key && a.folder == b.folder && a.name == b.name && a.title == b.title
            && a.author == b.author && a.cover == b.cover && a.series == b.series
            && a.seriesIndex == b.seriesIndex && a.size == b.size && a.modified == b.modified
            && a.added == b.added && a.opened == b.opened && a.metadata == b.metadata
            && a.percent == b.percent && a.finished == b.finished && a.mark == b.mark
            && a.hidden == b.hidden && a.information == b.information;
}

void checkMetadataDirection()
{
    const auto package = [](QByteArray root, QByteArray field, QByteArray creator) {
        const auto opf = "<package xmlns='http://www.idpf.org/2007/opf' version='3.0' " + root
                + "><metadata xmlns:dc='http://purl.org/dc/elements/1.1/'><dc:title " + field
                + ">CSS: הרפתקה חדשה!</dc:title><dc:creator " + creator
                + ">Dave Cramer</dc:creator></metadata><manifest>"
                  "<item id='t' href='text.xhtml' media-type='application/xhtml+xml'/>"
                  "</manifest><spine><itemref idref='t'/></spine></package>";
        const auto data = metadataOf(zip({ { "mimetype", "application/epub+zip" },
                                           { "META-INF/container.xml", container },
                                           { "OEBPS/content.opf", opf },
                                           { "OEBPS/text.xhtml", "<html/>" } }));
        require(data.title == QString::fromUtf8("CSS: הרפתקה חדשה!")
                        && data.author == "Dave Cramer",
                "Package direction changed searchable text");
        auto entry = book("direction", data.title, data.author, 0);
        entry.information = data.information;
        return entry;
    };
    for (const auto &entry : { package("dir='ltr'", "dir='rtl'", {}), package({}, "dir='rtl'", {}),
                               package("dir='rtl'", {}, {}) })
        require(entry.titleText().isRightToLeft(), "The Library put the Latin prefix on the left");
    for (const auto &entry : { package("dir='rtl'", "dir='auto'", {}),
                               package({}, "dir='auto'", {}), package({}, {}, {}) })
        require(entry.titleText() == entry.title, "The Library forced an automatic direction");
    const auto creator = package({}, {}, "dir='rtl'");
    require(creator.authorText().isRightToLeft() && creator.titleText() == creator.title,
            "The Library lost a creator override or applied it to the title");
    const auto automatic = package("dir='rtl'", "dir='ltr'", "dir='auto'");
    require(automatic.authorText() == automatic.author && !automatic.titleText().isRightToLeft(),
            "Field overrides did not cancel the package direction");
}

void checkFixedLibrary(const QTemporaryDir &root)
{
    const auto device = root.filePath("onboard");
    const auto profile = root.filePath("kobo-profile");
    const auto preferred = device + "/.adds/kobalt/books";
    const auto outside = device + "/Shelf/one.epub";
    const auto nested = preferred + "/Series/Vol 1/two.EPUB3";
    const auto direct = preferred + "/three.epub";
    const auto sample =
            epub("One", "", true, { 40, 60 }, {}, "<dc:creator dir='rtl'>Dave Cramer</dc:creator>");
    write(outside, sample);
    write(device + "/protected.epub", sample);
    write(device + "/.adds/other/four.epub", sample);
    write(device + "/.kobo/kepub/store-book.epub", sample);
    write(device + "/.kobo/images/five.epub", sample);
    write(device + "/.kobo-images/six.epub", sample);
    write(device + "/.private/seven.epub", sample);
    write(device + "/.Trashes/501/deleted.epub", sample);

    std::atomic<bool> checkedOutside{ false }, pauseListing{ false }, excludeOutside{ false };
    QSemaphore listing, resume;
    LocalSource::Options options;
    options.excluded = [&](const QString &path) {
        if (path == outside && pauseListing.exchange(false)) {
            listing.release();
            require(resume.tryAcquire(1, 4000), "The global scan did not resume");
        }
        if (!path.startsWith(preferred + '/'))
            checkedOutside.store(true);
        return (path == outside && excludeOutside.load()) || path.endsWith("/protected.epub");
    };
    const auto source = std::make_shared<LocalSource>(options);
    const auto waitForScan = [](Store &store) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (store.scanning() && elapsed.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        require(!store.scanning(), "The fixed Library scan did not finish");
    };
    const auto scan = [&](Store &store, bool onOpen = false) {
        checkedOutside.store(false);
        store.scan(onOpen);
        require(!store.fixedFolderSelected(), "An unresolved shelf was a transfer destination");
        require(!store.index().books.contains(outside),
                "The global book remained available while checking the private folder");
        waitForScan(store);
    };
    const auto checkNested = [&](Store &store, bool canConfirm = true) {
        scan(store);
        require(store.index().restrictedFolder == preferred, "The private shelf lost its scope");
        require(store.fixedFolderSelected() == canConfirm,
                "Only a confirmed private shelf may receive transfers");
        require(!checkedOutside.load(), "A dedicated Library also scanned the rest of the drive");
        require(store.index().visibleCount() == 1 && store.index().books.contains(nested)
                        && !store.index().books.contains(outside),
                "The dedicated Library did not show only its nested EPUB3");
    };

    {
        // My Books can open an original TXT before Kobalt receives its first scan result.
        const auto drive = root.filePath("stories");
        const auto story = drive + "/Story #1.txt";
        const auto other = drive + "/Story #2.txt";
        write(story, QByteArray("The island came into view at dawn.\n\n").repeated(150));
        write(other, "The sea was calm.");
        Store store(root.filePath("stories-profile"), source);
        store.setFixedFolder({ drive, "Kobo" }, drive + "/.adds/kobalt/books");
        store.scan(true);
        store.setOpened(story);
        store.setProgress(story, 23, false);
        require(store.index().books.isEmpty(), "An early opening bypassed shelf selection");
        waitForScan(store);
        const auto &shelf = store.index();
        const auto recent = shelf.recentBooks({}, 5, [](const Book &) { return true; });
        const auto home = arrange(shelf, { Sort::Opened, Filter::Reading, {} });
        require(shelf.visibleCount() == 2, "Both text stories should be indexed");
        require(recent.size() == 1 && recent.first()->key == story,
                "The text opened from My Books is missing from Recent");
        require(home.size() == 1 && home.first()->key == story && home.first()->percent == 23,
                "Home lost the text or its early progress");
        store.save();
        Index saved;
        require(saved.loadDatabase(store.profileDirectory())
                        && saved.books.value(story).opened == home.first()->opened
                        && saved.books.value(story).percent == 23,
                "The first scan did not save the early opening and progress");
    }
    {
        Store store(root.filePath("host-only-profile"), source);
        store.setFixedFolder({ device, "Kobo" }, preferred);
        qint64 lastRead = 100;
        store.setHostCatalogue([&](const std::atomic_bool &) {
            Scanner::HostBook shared;
            shared.book.key = outside;
            shared.book.nativeId = "shared-id";
            shared.book.opened = lastRead;
            return QVector<Scanner::HostBook>{ shared };
        });
        scan(store);
        const auto first = store.index().books.value(outside);
        require(first.title == "One" && first.authorText().isRightToLeft(),
                "The host entry missed metadata from the first local scan");
        store.removeFromRecent(outside);
        excludeOutside = true;
        scan(store);
        const auto retained = store.index().books.value(outside);
        require(retained.nativeId == "shared-id" && !store.index().isRecent(retained)
                        && store.index().settings.dismissedRecent.value(outside) == lastRead,
                "Losing the local entry must not restore a dismissed catalogue book");
        ++lastRead;
        scan(store);
        require(store.index().isRecent(store.index().books.value(outside)),
                "A later catalogue opening must restore the host-only book");
        excludeOutside = false;
    }
    {
        Store store(profile, source);
        store.setFixedFolder({ device, "Kobo" }, preferred);
        scan(store);
        require(checkedOutside.load() && store.index().visibleCount() == 1
                        && store.index().books.contains(outside),
                "The full Library missed a book or included a hidden or protected one");
        store.setOpened(outside);
        store.setProgress(outside, 38, false);
        store.setMark(outside, Book::Mark::Finished);

        store.save();
        {
            Store reopened(profile, source);
            reopened.setFixedFolder({ device, "Kobo" }, preferred);
            require(reopened.index().books.isEmpty() && reopened.localBookFinished(outside)
                            && !reopened.localBookFinished(device + "/unknown.txt"),
                    "A direct opening must honor a manual finish before the first scan");
        }

        // The native shelf is rebuilt from the host, including on a cached
        // scan. An exact match shares one tile without replacing local state.
        const auto providerKey = device + "/protected.epub";
        const auto cover = device + "/host-cover.png";
        QImage thumbnail(31, 44, QImage::Format_RGB32);
        thumbnail.fill(Qt::black);
        require(thumbnail.save(cover), "Write the host's recent cover");
        bool enabled = true;
        qint64 lastRead = 100;
        store.setHostCatalogue([&](const std::atomic_bool &) {
            Scanner::HostBook shared, provider;
            shared.book.key = outside;
            shared.book.nativeId = "shared-id";
            shared.book.percent = 62;
            shared.book.opened = lastRead;
            shared.coverPath = cover;
            provider.book.key = providerKey;
            provider.book.nativeId = "provider-id";
            provider.book.opened = enabled ? 0 : lastRead;
            provider.allowSystemReader = true;
            provider.supported = [&] { return enabled; };
            return QVector<Scanner::HostBook>{ shared, provider };
        });
        scan(store);
        const auto shared = store.index().books.value(outside);
        require(store.index().visibleCount() == 2 && shared.nativeId == "shared-id"
                        && shared.authorText().isRightToLeft() && shared.status() == Status::Reading
                        && shared.percent == 62 && store.coverPath(shared.cover) == cover
                        && store.index().books.value(providerKey).nativeId == "provider-id",
                "The host owns the shared tile's progress, cover and opening");
        const auto revision = store.indexRevision();
        store.setMark(outside, Book::Mark::Unread);
        store.removeBook(outside);
        require(store.indexRevision() == revision
                        && sameBook(store.index().books.value(outside), shared),
                "Stale Library actions edited a host-owned book");
        Store::CheckedBooks recent;
        bool ready = false;
        store.checkRecentBooks({}, {}, 5, [&](const Store::CheckedBooks &books, bool) {
            recent = books;
            ready = true;
        });
        QElapsedTimer elapsed;
        elapsed.start();
        while (!ready && elapsed.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        require(ready && recent.size() == 1 && recent.first().first == outside
                        && recent.first().second.size() == thumbnail.size(),
                "Recent books must resolve a catalogue thumbnail on its worker");
        store.removeFromRecent(outside);
        const auto saved = Settings::fromJson(store.index().settings.json());
        require(saved.dismissedRecent.value(outside) == lastRead,
                "The native dismissal lost its opening time when saving settings");
        scan(store);
        require(!store.index().isRecent(store.index().books.value(outside)),
                "A scan restored a dismissed native book without a new opening");
        ++lastRead;
        scan(store);
        require(store.index().isRecent(store.index().books.value(outside)),
                "Reopening a native book did not restore it to Recent books");
        enabled = false;
        scan(store);
        require(store.index().visibleCount() == 1 && !store.index().books.contains(providerKey),
                "Disabling a provider left an unavailable book on the shelf");
        const auto *locked = store.index().recentBook(providerKey);
        require(locked && locked->nativeId == "provider-id",
                "A downloaded purchase must still be available through the system reader");
        store.removeFromRecent(providerKey);
        scan(store);
        require(!store.index().recentBook(providerKey),
                "A scan restored a dismissed purchase without a new opening");
        ++lastRead;
        scan(store);
        require(store.index().recentBook(providerKey) && !store.index().books.contains(providerKey),
                "Reopening a purchase restores only its Recent books entry");
        store.setHostCatalogue({});
        scan(store);
        require(!store.index().recentBook(providerKey),
                "A retired host catalogue left a stale system-reader choice");
        require(store.coverPath(shared.cover).isEmpty(),
                "A retired catalogue thumbnail must not resolve in Kobalt's cover cache");
        require(store.index().books.value(outside).nativeId.isEmpty()
                        && store.index().books.value(outside).percent == 38
                        && store.index().books.value(outside).status() == Status::Finished,
                "Removing the native catalogue changed Kobalt's saved book");

        // A slow Nickel lookup must not keep the cached Library blank once
        // Kobalt has ruled out a private collection.
        pauseListing.store(true);
        store.scan(true);
        require(listing.tryAcquire(1, 4000), "The global scan did not reach the book");
        QCoreApplication::processEvents();
        const bool available = store.index().books.contains(outside);
        resume.release();
        store.finishScan();
        require(available, "Cached books stayed hidden during the global scan");

        write(preferred + "/notes.txt", sample);
        write(preferred + "/.hidden.epub", sample);
        write(preferred + "/.Trash/deleted.epub", sample);
        write(preferred + "/protected.epub", sample);
        write(preferred + "/broken.epub", "not a zip");
        write(preferred + "/locked.epub",
              epub("Locked", "", true, { 10, 10 }, { { "META-INF/license.lcpl", "{}" } }));
        scan(store);
        require(checkedOutside.load() && store.index().visibleCount() == 1
                        && store.index().books.contains(outside),
                "Hidden, unsupported, protected or unreadable books restricted the Library");

        const auto note = preferred + "/private.md";
        write(note, "# Private");
        kobalt::setMemorySampleProvider([] { return kobalt::MemorySample{ 500000, 100000 }; });
        scan(store);
        kobalt::setMemorySampleProvider({});
        require(!checkedOutside.load() && !store.fixedFolderSelected()
                        && !store.index().books.contains(outside),
                "A deferred private book exposed the public shelf");
        scan(store);
        require(store.fixedFolderSelected() && store.index().books.contains(note),
                "The private shelf did not recover after memory pressure");
        require(QFile::remove(note), "Remove the private note");

        auto settings = store.index().settings;
        settings.checkAtStart = false;
        store.setSettings(settings);
        write(nested, epub("Two", "", true, { 40, 60 }));
        checkNested(store);
    }
    {
        Store fresh(root.filePath("fresh-kobo-profile"), source);
        fresh.setFixedFolder({ device, "Kobo" }, preferred);
        checkNested(fresh);
    }
    {
        Store reopened(profile, source);
        reopened.setFixedFolder({ device, "Kobo" }, preferred);
        require(!reopened.index().settings.checkAtStart && reopened.index().books.isEmpty(),
                "The old collection was visible before the startup check");
        checkNested(reopened);
        const auto series = preferred + "/Series";
        const auto access = QFile::permissions(series);
        require(QFile::setPermissions(series, QFileDevice::ExeOwner), "Block the private series");
        // A failed listing keeps the cached shelf, but cannot select a destination.
        // Privileged test runners may still be able to read the directory.
        checkNested(reopened, QFileInfo(series).isReadable());
        write(direct, epub("Three", "", true, { 40, 60 }));
        scan(reopened, true);
        require(QFile::setPermissions(series, access), "Restore the private series");
        require(!checkedOutside.load() && reopened.index().visibleCount() == 2
                        && reopened.index().books.contains(direct),
                "The dedicated Library did not combine direct and nested books");
        require(QFile::remove(direct), "Could not remove the direct book");
        checkNested(reopened);
        require(QFile::remove(nested), "Could not remove the last dedicated book");
        QSemaphore catalogue;
        reopened.setHostCatalogue([&](const std::atomic_bool &cancelled) {
            catalogue.release();
            while (!cancelled.load())
                QThread::yieldCurrentThread();
            return QVector<Scanner::HostBook>();
        });
        reopened.scan();
        require(catalogue.tryAcquire(1, 4000), "The switch to the global catalogue did not start");
        reopened.finishScan();
        require(!reopened.fixedFolderSelected(), "A cancelled switch selected a transfer folder");
        require(reopened.index().books.contains(nested)
                        && !reopened.index().books.contains(outside),
                "Cancelling the switch to the global catalogue changed the private shelf");
        reopened.setHostCatalogue({});
        scan(reopened, true);
        const auto restored = reopened.index().books.value(outside);
        require(checkedOutside.load() && reopened.index().visibleCount() == 1
                        && !reopened.index().books.contains(nested)
                        && restored.mark == Book::Mark::Finished && restored.percent == 38
                        && restored.opened > 0,
                "Removing the last dedicated book lost the original Library or its progress");
        scan(reopened, true);
        require(!checkedOutside.load() && reopened.index().books.contains(outside),
                "A startup with checks disabled rescanned the global Library");
        write(direct, epub("Private", "", true, { 40, 60 }));
        scan(reopened, true);
        require(!checkedOutside.load() && reopened.index().visibleCount() == 1
                        && reopened.index().books.contains(direct),
                "The global cache hid a new dedicated Library");
        require(reopened.localBookFinished(outside), "The private shelf preserves public marks");
        reopened.setOpened(outside);
        reopened.setProgress(outside, 12, false);
        require(!reopened.localBookFinished(outside) && !reopened.index().books.contains(outside),
                "Resuming a public book must clear its mark without exposing it on a private shelf");
        require(QDir().rename(device, device + "-offline"), "Could not detach the test Library");
        scan(reopened);
        require(!reopened.fixedFolderSelected(), "An unavailable shelf allowed transfers");
        require(reopened.index().books.contains(direct)
                        && !reopened.index().books.contains(outside),
                "A failed listing exposed cached books outside the dedicated Library");
        require(QDir().rename(device + "-offline", device), "Could not reattach the test Library");
    }
}
} // namespace

// Checks the Library catalogue: reading books and covers, series, the saved index, folder scans and finished status.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    {
        QTemporaryDir root;
        require(root.isValid(), "Cannot create a firmware Recent books profile");
        Store store(root.path(), std::make_shared<LocalSource>());
        const auto local = store.indexRevision();
        store.nativeRecentBooksChanged();
        require(store.indexRevision() == local, "Returning Home invalidated a local shelf");
        Store::RecentSource source;
        source.load = [](Index &, const QString &, const QString &, int, const std::atomic_bool &) {
            return Store::CheckedBooks{};
        };
        store.setRecentSource(source);
        const auto before = store.indexRevision();
        store.nativeRecentBooksChanged();
        require(store.indexRevision() != before, "A firmware Recent row survived a resume");
    }
    for (const auto *suffix :
         { ".mD", ".Markdown", ".Txt", ".fb2", ".FB2.Zip", ".EPUB3", ".kepub.epub", ".epub" }) {
        Book entry;
        entry.name = QStringLiteral("Chapter.1") + suffix;
        require(entry.displayTitle() == "Chapter.1", "Strip the book suffix from fallback titles");
    }

    {
        QTemporaryDir root;
        require(root.isValid(), "Cannot create a Markdown Library");
        const auto books = root.filePath("books");
        const auto note = books + "/A small note.Md";
        const auto list = books + "/nested/Groceries.markdown";
        write(note, "# Hi");
        write(list, "- Apples\n- Pears");
        write(books + "/binary.md", QByteArray("x\0z", 3));
        write(books + "/.hidden.md", "ignored");
        write(books + "/other.txt", "Привіт");
        write(books + "/book.fb2",
              "<FictionBook><description><title-info><book-title>Ліс</book-title>"
              "</title-info></description><body><section><p>Книга</p></section></body></FictionBook>");
        const auto archive = books + "/nested/Book.2.FB2.zip";
        require(kobalt::documentTitle(archive) == "Book.2"
                        && kobalt::documentTitle(books + "/Book.2.txt") == "Book.2",
                "The task title must omit the complete document extension");
        const auto illustrated =
                "<FictionBook xmlns:l='http://www.w3.org/1999/xlink'><description><title-info>"
                "<coverpage><image l:href='#cover'/></coverpage></title-info></description>"
                "<body><section><p>Книга</p></section></body><binary id='cover' content-type='image/png'>"
                + png({ 32, 48 }).toBase64() + "</binary></FictionBook>";
        write(archive, zip({ { "book.fb2", illustrated } }));
        Store store(root.filePath("profile"), std::make_shared<LocalSource>());
        require(store.addBook(note) && store.index().books.value(note).title == "A small note",
                "Could not add a single Markdown document");
        store.addFolder({ books, "Notes" });
        store.scan(false);
        QElapsedTimer timer;
        timer.start();
        while (store.scanning() && timer.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        require(!store.scanning() && store.index().visibleCount() == 5
                        && store.index().books.value(archive).title == "Book.2"
                        && !store.index().books.value(archive).cover.isEmpty()
                        && store.index().books.value(books + "/other.txt").title == "other"
                        && store.index().books.value(books + "/book.fb2").title == "Ліс"
                        && store.index().books.value(list).title == "Groceries"
                        && store.index().books.value(list).cover.isEmpty(),
                "A Library scan must list the readable standalone documents");
    }

    {
        Index index;
        const auto choices = [&] {
            return titles(index.recentBooks("current", 5, [](const Book &) { return true; }));
        };
        require(choices().isEmpty(), "An empty Library had recent books");
        for (int i = 1; i <= 6; ++i) {
            const auto key = QString::number(i);
            index.books.insert(key, book(key, key, {}, 10 - i, i));
        }
        index.books.insert("current", book("current", "Current", {}, 7, 7));
        index.books.insert("new", book("new", "New", {}, 9));
        index.books.insert("hidden", book("hidden", "Hidden", {}, 8, 8));
        index.books["hidden"].hidden = true;
        index.books.insert("unread", book("unread", "Unread", {}, 9, 9));
        index.books["unread"].mark = Book::Mark::Unread;
        require((choices() == QStringList{ "6", "5", "4", "3", "2" }),
                "The five recent switch targets did not follow successful opens");
        for (int capacity : { 3, 6 }) {
            int checked = 0;
            const auto row = index.recentBooks("current", capacity, [&](const Book &) {
                ++checked;
                return true;
            });
            require(row.size() == capacity && checked == capacity,
                    "Recent books must check only enough files to fill the drawer");
        }
        QStringList probes;
        const auto available = index.recentBooks("current", 5, [&](const Book &candidate) {
            probes.append(candidate.key);
            return candidate.key != "5";
        });
        require((titles(available) == QStringList{ "6", "4", "3", "2", "1" }),
                "A missing recent file did not make room for an older book");
        require((probes == QStringList{ "6", "5", "4", "3", "2", "1" }),
                "Recent books checked the wrong files or order");
        index.books["3"].opened = 10;
        index.books["6"].finished = true;
        require((choices() == QStringList{ "3", "6", "5", "4", "2" }),
                "Reopening an older book did not promote it exactly once");
        index.settings.hideFinished = true;
        index.removeBook("5");
        require((choices() == QStringList{ "3", "4", "2", "1" }),
                "Recent books exposed removed or hidden finished books");
    }

    {
        QTemporaryDir root;
        require(root.isValid(), "Cannot create local recent books fixture");
        Index index;
        for (int i = 1; i <= 8; ++i) {
            const auto title = QString::number(i);
            const auto path = root.filePath(title + ".epub");
            if (i == 8)
                require(QDir().mkdir(path), "Cannot create a directory in place of a book");
            else if (i != 6)
                write(path, "File");
            index.books.insert(path, book(path, title, {}, i, i));
        }
        LocalSource local;
        int probes = 0;
        const auto available = index.recentBooks({}, 5, [&](const Book &candidate) {
            ++probes;
            return local.canRead(candidate);
        });
        require((titles(available) == QStringList{ "7", "5", "4", "3", "2" } && probes == 7),
                "Local recent books included a directory or missing file, or checked too many files");
        require(!local.canRead(book("content://expired", {}, {}, 1, 1)),
                "A local source assumed that a document URI was accessible");
    }

    // The Android Library applies a passage only after its own provider copy.
    {
        kobalt::android::LibraryOpen pending;
        const auto request = pending.begin("book-a", "/body/p[2]", "edition-a");
        const auto match = pending.complete(request);
        require(match.key == "book-a" && match.position == "/body/p[2]"
                        && match.fingerprint == "edition-a",
                "Matching provider result lost its passage");
        require(pending.complete(request).key.isEmpty(), "Provider result was delivered twice");

        const auto older = pending.begin("book-a", "/body/p[4]");
        const auto current = pending.begin("book-a", "/body/p[6]");
        require(pending.complete(older).key.isEmpty(),
                "A late copy for the same book superseded a newer passage");
        require(pending.complete(current).position == "/body/p[6]",
                "An obsolete copy consumed the newer passage");

        const auto cancelled = pending.begin("book-a", "/body/p[8]", "edition-a");
        pending.cancel();
        require(pending.complete(cancelled).key.isEmpty(),
                "An external open left the cancelled provider request active");
        const auto ordinary = pending.begin("book-b", {});
        const auto book = pending.complete(ordinary);
        require(book.key == "book-b" && book.position.isEmpty() && book.fingerprint.isEmpty(),
                "An ordinary book open inherited a cancelled passage");

        const auto failed = pending.begin("book-a", "/body/p[10]");
        pending.complete(failed);
        require(pending.complete(failed).key.isEmpty(),
                "A failed provider copy left a pending passage");
    }

    checkMetadataDirection();
    // Metadata from EPUB 3 and EPUB 2 packages, with a percent-encoded cover path.
    {
        const auto transferable = [](const QByteArray &bytes) {
            QBuffer buffer;
            buffer.setData(bytes);
            buffer.open(QIODevice::ReadOnly);
            return inspectTransferBook(buffer, "book.epub") == BookMetadata::Result::Ok;
        };
        require(transferable(epub("A", "B", true)), "Rejected a valid EPUB");
        require(!transferable(
                        epub("A", "B", true, { 10, 10 }, { { "META-INF/license.lcpl", "{}" } })),
                "Accepted a protected upload");
        require(!transferable(zip({ { "mimetype", "application/epub+zip" },
                                    { "META-INF/container.xml", container },
                                    { "OEBPS/content.opf", "<package/>" } })),
                "Accepted a package with no content");
        const auto three = metadataOf(epub("Persuasion", "Jane Austen", true));
        require(three.result == BookMetadata::Result::Ok, "An EPUB 3 book was not read");
        require(three.title == "Persuasion" && three.author == "Jane Austen",
                "EPUB 3 title or author is wrong");
        require(three.cover.size() == QSize(240, 360),
                "The cover was not scaled to the stored size");
        const auto images = kobalt::test::epubImages();
        for (auto it = images.cbegin(); it != images.cend(); ++it) {
            auto files = kobalt::test::imageBook(it.key(), it.value(), true);
            QVector<QPair<QString, QByteArray>> members{ { "mimetype", files.take("mimetype") } };
            for (auto file = files.cbegin(); file != files.cend(); ++file)
                members.append({ file.key(), file.value() });
            QBuffer book;
            book.setData(zip(members));
            book.open(QIODevice::ReadOnly);
            const auto cover = readBookMetadata(book, QSize(8, 12)).cover;
            require(cover.size() == QSize(8, 8) && cover.pixel(0, 0) == qRgb(255, 0, 0)
                            && cover.pixel(7, 0) == qRgb(255, 127, 127),
                    "AVIF or JPEG XL thumbnail lost dimensions, color or transparency");
        }
        // A sleep screen asks for a cover the size of the screen.
        QBuffer large;
        large.setData(epub("Persuasion", "Jane Austen", true));
        large.open(QIODevice::ReadOnly);
        require(readBookMetadata(large, QSize(1072, 1448)).cover.size() == QSize(600, 900),
                "A cover for a larger size was still scaled to the stored size");
        const auto two = metadataOf(epub("  Middle\n march ", "George Eliot", false, { 100, 150 }));
        require(two.title == "Middle march", "Title white space was not simplified");
        require(two.cover.size() == QSize(100, 150), "A small cover was enlarged");
        const auto noCover = metadataOf(epub("A", "B", true, { 0, 0 }));
        require(noCover.result == BookMetadata::Result::Ok && noCover.cover.isNull(),
                "A book with an unreadable cover was not kept without one");
        const auto lcp =
                metadataOf(epub("A", "B", true, { 10, 10 }, { { "META-INF/license.lcpl", "{}" } }));
        require(lcp.result == BookMetadata::Result::Protected, "A protected book was not reported");
        require(metadataOf("not a zip").result == BookMetadata::Result::Unreadable,
                "A broken file was not reported as unreadable");
        const auto epub3Series =
                metadataOf(epub("Guards! Guards!", "Terry Pratchett", true, { 10, 10 }, {},
                                "<meta property=\"belongs-to-collection\" id=\"s\">Discworld</meta>"
                                "<meta refines=\"#s\" property=\"collection-type\">series</meta>"
                                "<meta refines=\"#s\" property=\"group-position\">8</meta>"));
        require(epub3Series.series == "Discworld" && epub3Series.seriesIndex == 8,
                "An EPUB 3 series was not read");
        const auto set =
                metadataOf(epub("A", "B", true, { 10, 10 }, {},
                                "<meta property=\"belongs-to-collection\" id=\"s\">Classics</meta>"
                                "<meta refines=\"#s\" property=\"collection-type\">set</meta>"));
        require(set.series.isEmpty(), "A collection marked as a set was read as a series");
        const auto calibre =
                metadataOf(epub("A", "B", false, { 10, 10 }, {},
                                "<meta name=\"calibre:series\" content=\"The Expanse\"/>"
                                "<meta name=\"calibre:series_index\" content=\"3.0\"/>"));
        require(calibre.series == "The Expanse" && calibre.seriesIndex == 3,
                "A Calibre series was not read");
        const auto entity = epub("Tom & Jerry", "B", true);
        require(metadataOf(entity).title == "Tom & Jerry", "An escaped title was not decoded");
    }

    // The index saves and loads, plans scans and removes folders.
    QTemporaryDir root;
    require(root.isValid(), "No temporary folder");
    {
        const auto directory = root.filePath("round-trip");
        Index index;
        require(index.loadDatabase(directory) && index.books.isEmpty(),
                "A missing index was not an empty library");
        index.addFolder({ "/books", "Books" });
        require(!index.addFolder({ "/books", "Renamed" })
                        && index.folders.first().label == "Renamed",
                "Adding a known folder did not relabel it");
        auto first = book("/books/a.epub", "A", "Ann Author", 10, 20, true);
        first.folder = "/books";
        first.name = "a.epub";
        first.size = 5;
        first.modified = 6;
        first.percent = 40;
        first.mark = Book::Mark::Unread;
        first.cover = "abc.png";
        first.metadata = metadataVersion;
        first.series = "Novels";
        first.seriesIndex = 2.5;
        index.books.insert(first.key, first);
        auto loose = book("/elsewhere/b.epub", "B", "", 11);
        index.books.insert(loose.key, loose);
        index.settings.view = View::List;
        index.settings.sort = Sort::Author;
        index.settings.hideFinished = true;
        index.settings.coverSize = CoverSize::Small;
        index.settings.checkAtStart = false;
        require(index.saveDatabase(directory), "The index was not saved");
        Index loaded;
        require(loaded.loadDatabase(directory), "The index was not loaded");
        const auto again = loaded.books.value(first.key);
        require(again.title == "A" && again.opened == 20 && again.percent == 40 && again.finished
                        && again.mark == Book::Mark::Unread && again.cover == "abc.png"
                        && again.folder == "/books" && again.series == "Novels"
                        && again.seriesIndex == 2.5,
                "A book did not survive saving");
        require(again.status() == Status::New,
                "Unread did not win over the reader's finished position");
        require(loaded.books.contains(loose.key), "A book opened on its own was lost");
        require(Settings{}.view == View::Grid, "The library does not start as a cover grid");
        require(loaded.settings.view == View::List && loaded.settings.sort == Sort::Author
                        && loaded.settings.hideFinished && !loaded.settings.checkAtStart
                        && loaded.settings.coverSize == CoverSize::Small
                        && Settings{}.coverSize == CoverSize::Medium,
                "Settings did not survive saving");
        const auto damaged = root.filePath("broken");
        write(damaged + "/library.json", "{");
        require(!Index{}.loadDatabase(damaged), "A damaged index was accepted");

        const QVector<Entry> listing{ { "/books/a.epub", "/books", "a.epub", 5, 6 },
                                      { "/books/new.epub", "/books", "new.epub", 1, 1 } };
        auto plan = loaded.plan("/books", listing);
        require(plan.read.size() == 1 && plan.read.first().key == "/books/new.epub"
                        && plan.removed.isEmpty(),
                "An unchanged book was read again, or a new one was missed");
        {
            Index old;
            Book rejected;
            rejected.name = "Long.MaRkDoWn";
            rejected.key = "/books/" + rejected.name;
            rejected.folder = "/books";
            rejected.size = 10 * 1024 * 1024 + 1;
            rejected.metadata = 2;
            rejected.hidden = true;
            old.books.insert(rejected.key, rejected);
            const Entry entry{ rejected.key, rejected.folder, rejected.name, rejected.size, 0 };
            require(old.plan("/books", { entry }).read.size() == 1,
                    "Retry Markdown hidden by the old size limit");
        }
        auto unchanged = loaded;
        unchanged.books["/books/a.epub"].metadata = 2;
        require(unchanged.plan("/books", listing).read.size() == 1,
                "The Markdown upgrade must not reread unchanged EPUBs");
        auto outdated = loaded;
        outdated.books["/books/a.epub"].metadata = 1;
        require(outdated.plan("/books", { { "/books/a.epub", "/books", "a.epub", 5, 6 } })
                                .read.size()
                        == 1,
                "A book read by an older metadata version was not read again");
        plan = loaded.plan("/books", { { "/books/a.epub", "/books", "a.epub", 5, 7 } });
        require(plan.read.size() == 1, "A changed book was not read again");
        {
            // Android can keep the document ID, size and timestamp after a rename.
            Index documents;
            auto document = first;
            document.folder = "content://provider/tree/books";
            document.key = "content://provider/document/1";
            document.name = "Old.md";
            documents.books.insert(document.key, document);
            Entry entry{ document.key, document.folder, document.name, 5, 6 };
            require(documents.plan(document.folder, { entry }).read.isEmpty(),
                    "Unchanged document needs no metadata read");
            entry.name = "New.md";
            const auto renamed = documents.plan(document.folder, { entry });
            require(renamed.read.size() == 1 && renamed.read.first().name == entry.name
                            && renamed.removed.isEmpty(),
                    "A renamed document kept the old Markdown title");
        }
        plan = loaded.plan("/books", {});
        require(plan.removed == QStringList{ "/books/a.epub" },
                "A deleted file stayed in the library");
        require(!plan.removed.contains(loose.key), "A book outside the folder was removed");

        {
            // Another chosen folder can contain some of the removed books.
            auto shared = loaded;
            shared.addFolder({ "/", "Everything" });
            QStringList changed;
            require(shared.removeFolder("/books", &changed).isEmpty()
                            && shared.books.size() == loaded.books.size() && !changed.isEmpty(),
                    "Removing a folder also removed books that another folder contains");
            for (const auto &key : changed)
                require(shared.books.value(key).folder == "/",
                        "A book kept the folder that was removed");
            // Only a selected hidden root can own books below it.
            Index hidden;
            const auto saved = root.filePath("hidden-child");
            require(hidden.loadDatabase(saved), "Cannot create nested Library");
            hidden.addFolder({ "/books", "Books" });
            hidden.books.insert(first.key, first);
            hidden.addFolder({ "/books/.private", "Private" });
            auto inside = book("/books/.private/sub/b.epub", "B", "Ann Author", 12);
            inside.folder = "/books/.private";
            inside.cover = "private.png";
            hidden.books.insert(inside.key, inside);
            require(hidden.saveDatabase(saved), "Cannot save hidden folder");
            require(hidden.removeFolder(inside.folder) == QStringList{ inside.cover }
                            && !hidden.books.contains(inside.key)
                            && hidden.books.contains(first.key),
                    "A parent inherited books below a hidden folder");
            Index reopened;
            require(hidden.saveDatabase(saved) && reopened.loadDatabase(saved)
                            && !reopened.books.contains(inside.key)
                            && reopened.books.contains(first.key),
                    "Removing the hidden folder did not survive a reload");
            auto beside = loaded;
            beside.addFolder({ "/book", "Similar name" });
            beside.removeFolder("/books");
            require(beside.books.size() < loaded.books.size(),
                    "A folder with a similar name kept the books of a removed folder");
        }
        require(loaded.removeFolder("/books") == QStringList{ "abc.png" },
                "Removing a folder lost its covers");
        require(loaded.folders.isEmpty() && loaded.books.size() == 1,
                "Removing a folder kept its books");
        auto hiddenBook = book("/x.epub", "X", "", 1);
        hiddenBook.hidden = true;
        loaded.books.insert(hiddenBook.key, hiddenBook);
        require(loaded.visibleCount() == 1, "A hidden book was counted");
    }

    // Sorting, searching and shelves.
    {
        Index index;
        for (const auto &item :
             { book("1", "Émile", "Jean-Jacques Rousseau", 50),
               book("2", "Persuasion", "Jane Austen", 40, 300),
               book("3", "Emma", "Jane Austen", 30, 100, true),
               book("4", "Dracula", "Bram Stoker", 60, 200), book("5", "Book 10", "", 20),
               book("6", "Book 9", "", 10), book("7", "1984", "George Orwell", 5) })
            index.books.insert(item.key, item);
        auto hidden = book("8", "Hidden", "", 99);
        hidden.hidden = true;
        index.books.insert(hidden.key, hidden);

        auto opened = arrange(index, { Sort::Opened, Filter::All, {} });
        require(titles(opened)
                        == QStringList({ "Persuasion", "Dracula", "Emma", "Émile", "Book 10",
                                         "Book 9", "1984" }),
                "Recently opened did not put opened books first, then the newest additions");
        require(titles(arrange(index, { Sort::Title, Filter::All, {} }))
                        == QStringList({ "1984", "Book 9", "Book 10", "Dracula", "Émile", "Emma",
                                         "Persuasion" }),
                "Titles did not sort with numbers and accents");
        require(titles(arrange(index, { Sort::Author, Filter::All, {} }))
                        == QStringList({ "Emma", "Persuasion", "1984", "Émile", "Dracula", "Book 9",
                                         "Book 10" }),
                "Authors did not sort by surname, with unknown authors last");
        require(titles(arrange(index, { Sort::Opened, Filter::All, "emile" }))
                        == QStringList{ "Émile" },
                "Search did not ignore accents");
        require(titles(arrange(index, { Sort::Opened, Filter::All, "AUSTEN" })).size() == 2,
                "Search did not match authors");
        require(!titles(arrange(index, { Sort::Opened, Filter::HideFinished, {} }))
                         .contains("Emma"),
                "Hide finished kept a finished book");

        auto home = index;
        home.books["8"].opened = 400;
        home.books["1"].opened = 500;
        home.books["1"].mark = Book::Mark::Unread;
        require(titles(arrange(home, { Sort::Opened, Filter::Reading, {} }))
                        == QStringList({ "Persuasion", "Dracula" }),
                "Home must keep only visible in-progress books in opened order");
        require(titles(arrange(home, { Sort::Opened, Filter::Reading, "austen" }))
                        == QStringList{ "Persuasion" },
                "Home search included a finished book");
        home.books["2"].mark = Book::Mark::Finished;
        home.books["4"].mark = Book::Mark::Unread;
        require(arrange(home, { Sort::Opened, Filter::Reading, {} }).isEmpty(),
                "Home kept a book marked finished or unread");

        auto series = index;
        series.books["2"].series = "Austen";
        series.books["2"].seriesIndex = 2;
        series.books["3"].series = "Austen";
        series.books["3"].seriesIndex = 10;
        series.books["4"].series = "Gothic";
        require(titles(arrange(series, { Sort::Series, Filter::All, {} })).mid(0, 3)
                        == QStringList({ "Persuasion", "Emma", "Dracula" }),
                "Series did not sort by name, then by position");
        require(titles(arrange(series, { Sort::Opened, Filter::All, "gothic" }))
                        == QStringList{ "Dracula" },
                "Search did not match series");

        auto pair = book("9", "Good Omens", "Neil Gaiman, Terry Pratchett", 1);
        require(firstAuthor(pair) == "Neil Gaiman", "Several authors did not file under the first");
        auto inverted = book("10", "X", "Austen, Jane", 1);
        require(firstAuthor(inverted) == "Austen, Jane", "An inverted name was split");
    }

    // The local source and the scanner read a folder and its changes.
    {
        const auto folder = root.filePath("shelf");
        write(folder + "/one.epub", epub("One", "First Author", true));
        write(folder + "/sub/two.EPUB", epub("Two", "Second Author", false));
        write(folder + "/.hidden/three.epub", epub("Three", "", true));
        write(folder + "/notes.log", "x");
        write(folder + "/broken.epub", "x");
        LocalSource local;
        QVector<Entry> files;
        std::atomic<bool> cancelled{ false };
        require(local.list({ folder, "Shelf" }, files, cancelled) && files.size() == 3,
                "The folder listing included hidden folders or other files");
        require(!local.list({ root.filePath("absent"), "" }, files, cancelled),
                "A missing folder was listed");

        LocalSource::Options cardOptions;
        cardOptions.removableRoot = folder;
        LocalSource card(cardOptions);
        QVector<Entry> cardFiles;
        require(!card.list({ folder, "SD" }, cardFiles, cancelled) && cardFiles.isEmpty(),
                "An unmounted card directory was reported as a successful listing");

        checkFixedLibrary(root);

        Index index;
        index.addFolder({ folder, "Shelf" });

        class FolderSource final : public Source
        {
        public:
            bool complete = true;
            bool lostDuringRead = false;
            // A device error ends every read of this file early.
            QString damagedRead;

            bool available(const QString &) const override { return !lostDuringRead; }

            LocalSource local;

            bool list(const Folder &folder, QVector<Entry> &files,
                      const std::atomic<bool> &cancelled) override
            {
                return local.list(folder, files, cancelled) && complete;
            }

            std::unique_ptr<QIODevice> open(const Entry &entry) override
            {
                if (lostDuringRead) {
                    if (entry.name == "one.epub")
                        return {};
                    auto empty = std::make_unique<QBuffer>();
                    empty->open(QIODevice::ReadOnly);
                    return empty;
                }
                if (!damagedRead.isEmpty() && entry.name == damagedRead) {
                    auto part = std::make_unique<QBuffer>();
                    part->setData(local.open(entry)->read(entry.size / 2));
                    part->open(QIODevice::ReadOnly);
                    return part;
                }
                return local.open(entry);
            }
        };

        auto source = std::make_shared<FolderSource>();
        Scanner scanner(source, root.filePath("covers"));
        QStringList removed;
        int read = 0;
        bool done = false;
        scanner.listed = [&](const QString &, const QStringList &gone) { removed += gone; };
        scanner.read = [&](const Book &found) {
            ++read;
            index.books.insert(found.key, found);
        };
        scanner.finished = [&] { done = true; };
        const auto run = [&] {
            done = false;
            scanner.start(index, index.folders);
            QElapsedTimer clock;
            clock.start();
            while (!done && clock.elapsed() < 10000)
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
            require(done, "The scan did not finish");
        };
        run();
        require(read == 3 && index.visibleCount() == 2,
                "The scan did not read every book, or showed a broken one");
        const auto one = index.books.value(QFileInfo(folder + "/one.epub").absoluteFilePath());
        require(one.title == "One" && !one.cover.isEmpty()
                        && QFile::exists(root.filePath("covers/" + one.cover)),
                "The scan did not keep the title and cover");
        read = 0;
        run();
        require(read == 0 && removed.isEmpty(), "A second scan read unchanged books again");
        const auto sub = folder + "/sub";
        // The scan visits sub before the alphabetically earlier sibling.
        const auto sibling = folder + "/other/added.epub";
        write(sibling, epub("Added", "", false));
        const auto access = QFile::permissions(sub);
        require(QFile::setPermissions(sub, QFileDevice::ExeOwner), "Block a subfolder listing");
        run();
        require(QFile::setPermissions(sub, access), "Restore subfolder access");
        require(read == 1 && index.books.value(sibling).title == "Added" && removed.isEmpty(),
                "A blocked subfolder prevented a sibling addition or removed books");
        read = 0;
        run();
        require(read == 0 && removed.isEmpty(), "The restored subfolder changed the shelf");
        write(folder + "/one.epub", epub("One revised", "First Author", true));
        write(folder + "/new.epub", epub("New", "Second Author", false));
        source->lostDuringRead = true;
        run();
        require(read == 0 && index.books.value(one.key).title == "One",
                "A failed card read replaced catalog metadata");
        source->lostDuringRead = false;
        run();
        require(read == 2 && index.visibleCount() == 4
                        && index.books.value(one.key).title == "One revised",
                "Reinserting the card did not retry both books");
        read = 0;
        write(folder + "/three.epub", epub("Three", "", true));
        source->damagedRead = "three.epub";
        run();
        require(read == 0 && !index.books.contains(folder + "/three.epub"),
                "A book that could not be read to its end was saved as unreadable");
        source->damagedRead.clear();
        run();
        require(read == 1 && index.books.value(folder + "/three.epub").title == "Three",
                "A book did not return after a read error");
        read = 0;
        QFile::remove(folder + "/sub/two.EPUB");
        source->complete = false;
        run();
        require(read == 0 && removed.isEmpty(), "A partial listing reported a book missing");
        source->complete = true;
        run();
        require(removed.size() == 1 && removed.first().endsWith("two.EPUB"),
                "A deleted book was not reported");
    }
    // Cancel during the first fallback read after metadata inspection fails.
    {
        struct InterruptedSource final : Source
        {
            const std::atomic<bool> *stop = nullptr;
            QSemaphore reading;
            int opens = 0, chunks = 0;

            bool list(const Folder &folder, QVector<Entry> &files,
                      const std::atomic<bool> &cancelled) override
            {
                stop = &cancelled;
                files.append({ "/books/broken.epub", folder.key, "broken.epub", 131072, 1 });
                return true;
            }

            std::unique_ptr<QIODevice> open(const Entry &) override
            {
                if (++opens == 1) {
                    auto empty = std::make_unique<QBuffer>();
                    empty->open(QIODevice::ReadOnly);
                    return empty;
                }

                struct Buffer final : QBuffer
                {
                    explicit Buffer(InterruptedSource &source) : source(source) { }

                    InterruptedSource &source;

                    qint64 readData(char *data, qint64 length) override
                    {
                        if (++source.chunks == 1) {
                            source.reading.release();
                            while (!source.stop->load())
                                QThread::yieldCurrentThread();
                        }
                        return QBuffer::readData(data, length);
                    }
                };

                auto input = std::make_unique<Buffer>(*this);
                input->setData(QByteArray(131072, 'x'));
                input->open(QIODevice::ReadOnly);
                return input;
            }
        };

        auto source = std::make_shared<InterruptedSource>();
        Scanner scanner(source, root.filePath("covers"));
        bool published = false;
        scanner.read = [&](const Book &) { published = true; };
        scanner.start({}, { { "/books", "Books" } });
        require(source->reading.tryAcquire(1, 5000), "Fallback read did not start");
        scanner.finish();
        require(source->chunks == 1 && !published, "Cancelled scan read on or hid the book");
    }
    // An in-flight scan must not put back a folder the user removed.
    {
        const auto profile = root.filePath("removed-during-scan");
        const auto path = root.filePath("late-folder");
        write(path + "/book.epub", epub("Late entry", "", true));
        Store store(profile, std::make_shared<LocalSource>());
        store.addFolder({ path, "Late" });
        store.removeFolder(path);
        QElapsedTimer elapsed;
        elapsed.start();
        while (store.scanning() && elapsed.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
        store.save();
        require(!store.scanning() && store.index().books.isEmpty()
                        && QDir(profile + "/library-covers").entryList(QDir::Files).isEmpty(),
                "A late scan restored a removed folder's book or cover");
    }
    // Imported books can share a cover name. Keep it until the last reference goes.
    {
        const auto profile = root.filePath("shared-legacy-cover");
        Index seed;
        require(seed.loadDatabase(profile), "Could not open the shared cover catalogue");
        for (const auto &key : { "one", "two" }) {
            auto entry = book(key, key, "", 1);
            entry.cover = "shared.png";
            seed.books.insert(key, entry);
        }
        require(seed.saveDatabase(profile), "Could not seed books with the same cover");
        Store store(profile, std::make_shared<LocalSource>());
        const auto path = store.coverPath("shared.png");
        write(path, "shared");
        store.removeBook("one");
        store.save();
        require(QFile::exists(path), "Removing one book deleted another book's cover");
        store.removeBook("two");
        // Deliver the acknowledgement for the first retirement after the second one.
        QCoreApplication::sendPostedEvents(&store, QEvent::MetaCall);
        store.save();
        require(!QFile::exists(path), "The final book left its shared cover behind");
    }
    for (const bool escaped : { false, true }) {
        const auto directory = root.filePath(escaped ? "escaped-book-keys" : "literal-book-keys");
        const QString plain = "book.epub";
        const QString marked = QChar(0xfeff) + plain;
        const QByteArray marker = escaped ? QByteArray("\\ufeff") : QByteArray::fromHex("efbbbf");
        write(directory + "/library.json",
              R"({"schema":1,"folders":[],"books":[{"key":"book.epub"},{"key":")" + marker
                      + R"(book.epub"}]})");
        Index imported;
        require(imported.loadDatabase(directory), "Could not import the legacy Library");
        require(imported.books.contains(marked) && imported.books.contains(plain),
                "Import changed the keys");
        imported.removeBook(marked);
        require(imported.saveDatabase(directory), "Could not save the book removal");
        Index reopened;
        require(reopened.loadDatabase(directory) && reopened.books.size() == 1
                        && reopened.books.contains(plain),
                "A removed book with a leading FEFF returned");
    }
    {
        const auto directory = root.filePath("oversized-library-fields");
        write(directory + "/library.json", R"({"schema":1,"folders":[],"books":[
            {"key":"book","size":1e40,"modified":-1e40,"added":77,"opened":9223372036854775808.0}]})");
        Index index;
        require(index.loadDatabase(directory) && index.books.size() == 1,
                "A damaged timestamp prevented Library import");
        const auto imported = index.books.value("book");
        require(imported.size == 0 && imported.modified == 0 && imported.added == 77
                        && imported.opened == 0 && imported.status() == Status::New,
                "Invalid Library numbers changed valid fields during import");
        require(kobalt::storage::profileTransaction(
                        directory,
                        [](QSqlDatabase &db) {
                            return QSqlQuery(db).exec(
                                    "UPDATE library_books SET size=-1e40,modified=123,added=1e40,opened=-1e40");
                        })
                        && index.loadDatabase(directory),
                "A damaged timestamp prevented Library reopening");
        const auto reopened = index.books.value("book");
        require(reopened.size == 0 && reopened.modified == 123 && reopened.added == 0
                        && reopened.opened == 0 && reopened.status() == Status::New,
                "Invalid Library numbers changed valid fields on reopening");
    }
    {
        const auto directory = root.filePath("stored-library-fields");
        Index index;
        require(index.loadDatabase(directory), "Could not open the Library row fixture");
        require(kobalt::storage::profileTransaction(
                        directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec(
                                           "INSERT INTO library_folders VALUES('shelf','Shelf',0)")
                                    && query.exec(
                                            "INSERT INTO library_books VALUES('book','shelf','file','Title','Author',"
                                            "'../unsafe','Series',-1,4500000000,123,456,789,2.5,120,1,'unread',0)");
                        }),
                "Could not seed the Library row fixture");
        require(index.loadDatabase(directory) && index.books.size() == 1,
                "Could not read the stored Library book");
        const auto entry = index.books.value("book");
        require(entry.folder == "shelf" && entry.name == "file" && entry.title == "Title"
                        && entry.author == "Author" && entry.cover.isEmpty()
                        && entry.series == "Series" && entry.seriesIndex == 0
                        && entry.size == 4500000000LL && entry.modified == 123 && entry.added == 456
                        && entry.opened == 789 && entry.metadata == 0 && entry.percent == 100
                        && entry.finished && entry.mark == Book::Mark::Unread && !entry.hidden,
                "Stored Library fields changed during decoding");
        require(kobalt::storage::profileTransaction(directory,
                                                    [](QSqlDatabase &db) {
                                                        return QSqlQuery(db).exec(
                                                                "DELETE FROM library_folders");
                                                    })
                        && !index.loadDatabase(directory)
                        && index.books.value("book").folder == "shelf",
                "A missing folder replaced the last usable catalogue");
    }
    {
        const auto directory = root.filePath("book-batch");
        const auto first = book("a", "First", "", 11);
        const auto last = book("z", "Last", "Author", 22, 33, true);
        const auto removed = book("old", "Removed", "Other", 44);
        write(directory + "/library.json", R"({"schema":1,"folders":[],"books":[
            {"key":"a","name":"a.epub","title":"First","added":11},
            {"key":"old","name":"old.epub","title":"Removed","author":"Other","added":44},
            {"key":"z","name":"z.epub","title":"Last","author":"Author","added":22,
             "opened":33,"finished":true}]})");
        Index index;
        require(index.loadDatabase(directory) && index.books.size() == 3
                        && sameBook(index.books.value(first.key), first)
                        && sameBook(index.books.value(last.key), last),
                "Import reused another book's values");
        index.removeBook(removed.key);
        index.books[first.key].title = "Changed first";
        index.books[last.key].title = "Changed last";
        require(kobalt::storage::profileTransaction(
                        directory,
                        [](QSqlDatabase &db) {
                            return QSqlQuery(db).exec(
                                    "CREATE TEMP TRIGGER reject_last BEFORE INSERT ON library_books "
                                    "WHEN NEW.key='z' BEGIN SELECT RAISE(ABORT,'last book'); END");
                        }),
                "Could not install the Library write failure");
        Index saved;
        require(!index.saveDatabase(directory) && saved.loadDatabase(directory)
                        && saved.books.size() == 3 && saved.books.contains(removed.key)
                        && sameBook(saved.books.value(first.key), first)
                        && sameBook(saved.books.value(last.key), last),
                "A failed book write committed part of the batch");
        require(kobalt::storage::profileTransaction(directory,
                                                    [](QSqlDatabase &db) {
                                                        return QSqlQuery(db).exec(
                                                                "DROP TRIGGER reject_last");
                                                    }),
                "Could not clear the Library write failure");
        require(index.saveDatabase(directory) && saved.loadDatabase(directory)
                        && saved.books.size() == 2 && !saved.books.contains(removed.key)
                        && sameBook(saved.books.value(first.key), index.books.value(first.key))
                        && sameBook(saved.books.value(last.key), index.books.value(last.key)),
                "Retry lost a book change or restored a removed book");
    }
    {
        // The settings file has a size limit. Books removed from Recent share it.
        const auto directory = root.filePath("full-settings");
        Index index;
        require(index.loadDatabase(directory), "Could not create the catalogue");
        for (int i = 0; i < 400; ++i) {
            const auto key = QString("/books/a folder with a long name/book %1.epub").arg(i);
            index.books.insert(key, book(key, "Read", "Author", 1, 1000 + i));
            index.dismissRecent(key);
        }
        require(index.saveDatabase(directory), "Removing many recent books stopped every save");
        Index saved;
        require(saved.loadDatabase(directory)
                        && !saved.isRecent(index.books.value(
                                "/books/a folder with a long name/book 399.epub")),
                "The last book removed from Recent came back");
        CatalogueChanges changes;
        const auto added = book("/books/new.epub", "New", "Author", 2);
        changes.books.insert(added.key, added);
        changes.settingsChanged = true;
        for (int i = 0; i < 400; ++i)
            changes.settings.dismissedRecent.insert(
                    QString("/books/%1/%1/book %2.epub").arg(QString(180, 'x')).arg(i), 0);
        require(!changes.saveDatabase(directory), "Oversized Library settings unexpectedly saved");
        require(saved.loadDatabase(directory) && saved.books.contains(added.key)
                        && saved.settings.dismissedRecent == index.settings.dismissedRecent,
                "A failed Library settings save lost a new book or changed the old settings");
    }
    {
        const auto directory = root.filePath("bound-fields");
        const auto path = directory + "/reader-settings.json";
        write(path, R"({"schema":1,"library":{"extra":42,"view":"future","sort":"future",
                    "cover_size":"future"}})");
        Index index;
        require(index.loadDatabase(directory) && index.settings.view == View::Grid
                        && index.settings.sort == Sort::Opened
                        && index.settings.coverSize == CoverSize::Medium
                        && index.settings.checkAtStart && !index.settings.hideFinished,
                "Unknown preferences did not use Library defaults");
        const auto text = QChar(0xfeff) + QString("é") + QChar(0) + "tail";
        auto entry = book(text + "key", text + "title", text + "author", 123, 456, true);
        entry.folder = text + "folder";
        entry.cover = text + "cover";
        entry.series = text + "series";
        entry.seriesIndex = 2.5;
        entry.size = 4500000000LL;
        entry.modified = 987;
        entry.metadata = 4;
        entry.information.insert("titleDirection", "r");
        entry.information.insert("futureField", 7);
        entry.percent = 59;
        entry.mark = Book::Mark::Finished;
        entry.hidden = true;
        index.addFolder({ entry.folder, "Shelf" });
        index.books.insert(entry.key, entry);
        Book empty;
        empty.key = "empty";
        empty.seriesIndex = -1;
        index.books.insert(empty.key, empty);
        index.settings.view = View::Home;
        index.settings.sort = Sort::Series;
        index.settings.coverSize = CoverSize::Large;
        require(index.saveDatabase(directory), "Could not write Library fields");
        empty.seriesIndex = 0;
        Index saved;
        require(saved.loadDatabase(directory) && sameBook(saved.books.value(entry.key), entry)
                        && sameBook(saved.books.value(empty.key), empty)
                        && saved.settings.view == View::Home && saved.settings.sort == Sort::Series
                        && saved.settings.coverSize == CoverSize::Large
                        && kobalt::storage::readJson(path)
                                        .value("library")
                                        .toObject()
                                        .value("extra")
                                        .toInt()
                                == 42,
                "Binding changed Library fields or unknown preferences");
        require(kobalt::storage::profileTransaction(
                        directory,
                        [](QSqlDatabase &db) {
                            return QSqlQuery(db).exec(
                                    "CREATE TEMP TRIGGER reject_repeat BEFORE INSERT ON library_books "
                                    "BEGIN SELECT RAISE(ABORT,'unchanged book'); END");
                        })
                        && saved.saveDatabase(directory),
                "The second set of bindings did not match the stored row");
        CatalogueChanges changes;
        entry.information = {};
        changes.books.insert(entry.key, entry);
        require(changes.saveDatabase(directory) && saved.loadDatabase(directory),
                "Could not reload a book after a scan");
        const auto info = saved.books.value(entry.key).information;
        require(info.size() == 1 && info.value("futureField").toInt() == 7,
                "A rescan retained stale publisher information or lost an unknown field");
        changes.books.clear();
        changes.removedBooks.append(entry.key);
        require(changes.saveDatabase(directory)
                        && kobalt::storage::profileTransaction(
                                directory,
                                [](QSqlDatabase &db) {
                                    QSqlQuery query(db);
                                    return query.exec(
                                                   "SELECT 1 FROM profile_state WHERE name>='library-info:' "
                                                   "AND name<'library-info;'")
                                            && !query.next()
                                            && query.exec(
                                                    "INSERT INTO profile_state(name,format,payload) "
                                                    "VALUES('library-info:empty',2,'{}')");
                                }),
                "Removing a book left a stale information record");
        changes.removedBooks = QStringList{ empty.key };
        require(!changes.saveDatabase(directory),
                "A book removal discarded an unsupported information record");
    }
    {
        const auto folder = root.filePath("folder-writes");
        Index index;
        require(index.loadDatabase(folder), "Could not open Library folder fixture");
        index.addFolder({ "/keep", "Keep" });
        index.addFolder({ "/remove", "Remove" });
        index.addFolder({ "/rename", "Old label" });
        const auto entry = book("/keep/a.epub", "A", "Author", 1);
        index.books.insert(entry.key, entry);
        require(index.saveDatabase(folder), "Could not seed Library folder fixture");
        require(kobalt::storage::profileTransaction(
                        folder,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            for (const auto &operation :
                                 QStringList{ "DELETE", "INSERT", "UPDATE" }) {
                                const auto row = operation == "INSERT" ? "NEW" : "OLD";
                                if (!query.exec(
                                            "CREATE TEMP TRIGGER guard_" + operation + " BEFORE "
                                            + operation + " ON library_folders WHEN " + row
                                            + ".key='/keep' BEGIN "
                                              "SELECT RAISE(ABORT,'unchanged folder written'); END"))
                                    return false;
                            }
                            return true;
                        }),
                "Could not guard the unchanged folder");
        index.books[entry.key].percent = 35;
        require(index.saveDatabase(folder), "A progress-only save wrote an unchanged folder");
        index.removeFolder("/remove");
        index.addFolder({ "/rename", "New label" });
        index.addFolder({ "/new", "" });
        require(index.saveDatabase(folder), "A folder edit rewrote an unaffected folder");
        Index saved;
        require(saved.loadDatabase(folder) && saved.folders.size() == 3
                        && saved.folders[0].key == "/keep" && saved.folders[1].key == "/rename"
                        && saved.folders[1].label == "New label" && saved.folders[2].key == "/new"
                        && saved.folders[2].label.isEmpty() && saved.books[entry.key].percent == 35,
                "Library save lost folder order, labels or book progress");
    }
    {
        const auto directory = root.filePath("incremental-library");
        Index seed;
        require(seed.loadDatabase(directory), "Could not open incremental Library fixture");
        for (const auto &key : { "first", "last", "unrelated" })
            seed.books.insert(key, book(key, key, "", 1));
        require(seed.saveDatabase(directory), "Could not seed incremental Library fixture");
        Store store(directory, std::make_shared<LocalSource>());
        // Change an unrelated row after the library loads. A snapshot save would revert it.
        require(kobalt::storage::profileTransaction(
                        directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec(
                                           "UPDATE library_books SET title='New title' WHERE key='unrelated'")
                                    && query.exec(
                                            "CREATE TEMP TRIGGER reject_progress BEFORE INSERT ON library_books "
                                            "WHEN NEW.key='last' BEGIN SELECT RAISE(ABORT,'progress'); END");
                        }),
                "Could not prepare incremental save failure");
        store.removeBook("first");
        store.setOpened("last");
        store.setProgress("last", 42, false);
        store.save();
        Index saved;
        require(saved.loadDatabase(directory) && saved.books.contains("first")
                        && saved.books.value("last").opened == 0,
                "A failed incremental save committed part of the batch");
        require(kobalt::storage::profileTransaction(directory,
                                                    [](QSqlDatabase &db) {
                                                        return QSqlQuery(db).exec(
                                                                "DROP TRIGGER reject_progress");
                                                    }),
                "Could not clear incremental save failure");
        store.save();
        require(saved.loadDatabase(directory) && !saved.books.contains("first")
                        && saved.books.value("last").opened > 0
                        && saved.books.value("last").percent == 42
                        && saved.books.value("unrelated").title == "New title",
                "Retry lost an incremental Library edit or rewrote an unrelated book");
    }
    {
        const auto history = root.filePath("dismissed-recent");
        Index seed;
        require(seed.loadDatabase(history), "Could not open Recent books fixture");
        seed.books.insert("first", book("first", "First", "", 1));
        require(seed.saveDatabase(history), "Could not seed Recent books");
        {
            Store shelf(history, std::make_shared<LocalSource>());
            shelf.setOpened("first");
            shelf.setProgress("first", 38, false);
            const auto prior = shelf.index().books.value("first").opened;
            shelf.removeFromRecent("first");
            shelf.setSettings(Settings{});
            shelf.save();
            Index saved;
            require(saved.loadDatabase(history), "Could not read the Recent books setting");
            const auto removed = saved.books.value("first");
            require(!saved.isRecent(removed) && removed.opened == prior && removed.percent == 38
                            && removed.status() == Status::Reading && !removed.hidden,
                    "Removing from Recent books changed the Library or lost progress");
            shelf.setOpened("first");
            shelf.save();
            require(saved.loadDatabase(history) && saved.isRecent(saved.books.value("first")),
                    "Opening the book again did not restore it to Recent books");
        }
    }
    // A slow profile writer must not hold up input when the Library save timer fires.
    {
        const auto folder = root.filePath("background-save");
        Index seed;
        require(seed.loadDatabase(folder), "Could not open queued Library fixture");
        for (const auto &key : { "first", "last", "removed" }) {
            auto entry = book(key, key, "", 1);
            entry.cover = "shared.png";
            seed.books.insert(key, entry);
        }
        require(seed.saveDatabase(folder), "Could not seed queued Library fixture");
        Store store(folder, std::make_shared<LocalSource>());
        store.removeBook("removed");
        store.save();
        QCoreApplication::sendPostedEvents(&store, QEvent::MetaCall);
        QSemaphore started, release;
        kobalt::storage::RecordWriter blocker;
        const bool queued = blocker.tryPost([&] {
            started.release();
            require(release.tryAcquire(1, 4000),
                    "Library save timer blocked the event loop on the profile writer");
            return true;
        });
        require(queued && started.tryAcquire(1, 4000), "Could not hold the profile writer busy");
        // Queue the next event from the actual save timer, after its timeout handler.
        auto *saveTimer = store.findChild<QTimer *>(QString(), Qt::FindDirectChildrenOnly);
        require(saveTimer, "Missing Library save timer");
        QEventLoop nextEvent;
        QObject::connect(saveTimer, &QTimer::timeout, &nextEvent, &QEventLoop::quit,
                         Qt::QueuedConnection);
        Settings settings;
        settings.view = View::List;
        store.setSettings(settings);
        store.setProgress("first", 38, false);
        nextEvent.exec();
        require(store.index().books.isDetached(),
                "A progress save retained the whole catalogue after checking a shared cover");
        store.removeBook("last");
        settings.hideFinished = true;
        store.setSettings(settings);
        require(QMetaObject::invokeMethod(saveTimer, "timeout", Qt::DirectConnection),
                "Could not replace the queued save");
        release.release();
        require(blocker.writeNow([] { return true; }), "Could not drain the queued Library save");
        Index saved;
        require(saved.loadDatabase(folder) && saved.settings.view == View::List
                        && saved.settings.hideFinished && saved.books.value("first").percent == 38
                        && !saved.books.contains("last"),
                "Replacing a queued Library save dropped changes");
        settings.view = View::Home;
        store.setSettings(settings);
    }
    {
        Store reopened(root.filePath("background-save"), std::make_shared<LocalSource>());
        require(reopened.index().settings.view == View::Home,
                "Closing lost the latest Library settings");
    }
    // The store adds single books, keeps the reader's marks and survives a damaged index.
    {
        const auto folder = root.filePath("store");
        QDir().mkpath(folder);
        const auto damaged = root.filePath("damaged-library");
        QDir().mkpath(damaged);
        write(damaged + "/library.json", "{ damaged");
        {
            Store blocked(damaged, std::make_shared<LocalSource>());
            require(blocked.index().books.isEmpty() && QFile::exists(damaged + "/library.json"),
                    "A damaged catalogue was removed");
            blocked.save();
            require(QFile::exists(damaged + "/library.json"),
                    "A failed import replaced its source");
        }
        const auto bookPath = root.filePath("single/emma.epub");
        write(bookPath, epub("Emma", "Jane Austen", true));
        {
            Store store(folder, std::make_shared<LocalSource>());
            require(store.index().books.isEmpty(), "A new catalogue was not empty");
            // Adding a book writes its cover on the main thread, as a known
            // wait of the opening that follows.
            QTemporaryDir logs;
            kobalt::initializeDiagnostics(logs.path(), false);
            QJsonObject coverWait;
            kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
                if (event.value("event").toString() == "main-thread-wait"
                    && event.value("operation").toString() == "library-add-cover")
                    coverWait = event;
            });
            QStringList violations;
            kobalt::mainthread::setViolationHandler([&](const char *operation) {
                violations.append(QString::fromLatin1(operation));
            });
            {
                kobalt::mainthread::Interaction screen([] { return true; });
                require(store.addBook(bookPath), "A single book was not added");
            }
            kobalt::mainthread::setViolationHandler({});
            kobalt::setDiagnosticObserver({});
            kobalt::flushDiagnostics();
            require(violations.isEmpty(),
                    qPrintable("Adding a book blocked the main thread: " + violations.join(", ")));
            require(coverWait.value("allowance").toString() == "library opening",
                    "Adding a book wrote its cover without reporting the wait");
            require(!store.addBook(root.filePath("missing.epub")), "A missing file was added");
            const auto key = QFileInfo(bookPath).absoluteFilePath();
            const auto added = store.index().books.value(key);
            require(added.title == "Emma" && added.folder.isEmpty()
                            && QFile::exists(store.coverPath(added.cover)),
                    "A single book lost its metadata or cover");
            store.setOpened(key);
            store.setProgress(key, 140, true);
            require(store.index().books.value(key).percent == 100
                            && store.index().books.value(key).status() == Status::Finished,
                    "Progress was not bounded, or a finished book was not finished");
            store.setOpened(key);
            require(store.index().books.value(key).status() == Status::Reading,
                    "Opening a finished book did not clear its finished status");
            store.setMark(key, Book::Mark::Finished);
            store.setOpened(key);
            require(store.index().books.value(key).status() == Status::Reading,
                    "Opening an explicitly finished book did not clear its mark");
            store.setMark(key, Book::Mark::Unread);
            require(store.index().books.value(key).status() == Status::New,
                    "Mark as unread did not apply");
            const auto unread = store.index().books.value(key);
            require(unread.percent == 0 && !unread.finished && unread.opened == 0,
                    "Mark as unread retained progress or its last-opened date");
            store.setOpened(key);
            require(store.index().books.value(key).mark == Book::Mark::None,
                    "Opening an unread book did not clear the mark");
            write(bookPath, epub("Emma", "Jane Austen", true, { 0, 0 }));
            require(store.addBook(bookPath) && store.index().books.value(key).cover.isEmpty(),
                    "A revised book with no readable cover stayed linked to the old image");
            store.save();
            require(!QFile::exists(store.coverPath(added.cover)),
                    "Replacing a single book left its obsolete cover on disk");
            write(bookPath, epub("Emma", "Jane Austen", true));
            require(store.addBook(bookPath), "The replacement cover could not be read");
            const auto previous = store.index().books.value(key).cover;
            require(store.addBook(bookPath), "The second replacement cover could not be read");
            store.save();
            require(QFile::exists(store.coverPath(store.index().books.value(key).cover)),
                    "Cleaning up the previous cover removed its replacement");
            require(!QFile::exists(store.coverPath(previous)),
                    "The replaced cover was not removed");
        }
        Index stale;
        require(stale.loadDatabase(folder), "Could not open the single book catalogue");
        auto &oldBook = stale.books[QFileInfo(bookPath).absoluteFilePath()];
        oldBook.metadata = 1;
        require(stale.saveDatabase(folder), "Could not prepare outdated metadata");
        write(bookPath, epub("Emma revised", "Jane Austen", true, { 0, 0 }));
        {
            Store refresh(folder, std::make_shared<LocalSource>());
            refresh.scan();
            require(refresh.scanning() && refresh.index().books.value(oldBook.key).title == "Emma",
                    "Refreshing an outdated single book blocked the caller");
            QElapsedTimer elapsed;
            elapsed.start();
            while (refresh.scanning() && elapsed.elapsed() < 10000)
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
            const auto revised = refresh.index().books.value(oldBook.key);
            require(!refresh.scanning() && revised.title == "Emma revised"
                            && revised.cover.isEmpty() && revised.opened == oldBook.opened
                            && revised.metadata == metadataVersion,
                    "The background scan failed to refresh the single book or lost its progress");
            refresh.save();
            require(!QFile::exists(refresh.coverPath(oldBook.cover)),
                    "The background scan kept a cover no longer in the catalogue");
        }
        Store reopened(folder, std::make_shared<LocalSource>());
        require(reopened.index().books.size() == 1, "The store did not save its books");
        // A book on a USB stick that is not connected waits for its return.
        const auto single = QFileInfo(bookPath).absoluteFilePath();
        const auto original = reopened.index().books.value(single);
        const auto stick = folder + "/disconnected.epub";
        int updates = 0;
        reopened.changed = [&](Store::Change change) { updates += change == Store::Change::Books; };
        require(QFile::rename(bookPath, stick), "Disconnect the book");
        reopened.scan();
        const auto away = reopened.index().books.value(single);
        require(away.unavailable && away.opened == original.opened && away.cover == original.cover
                        && updates == 1,
                "A single book whose file is gone did not stay in the library as unavailable");
        reopened.scan();
        require(updates == 1, "An unchanged scan updated the library view");
        require(QFile::rename(stick, bookPath), "Connect the book");
        reopened.scan();
        require(!reopened.index().books.value(single).unavailable && updates == 2,
                "A single book whose file came back stayed unavailable");
        reopened.changed = {};
        const auto progress = savedProgress(
                QJsonObject{ { "percent", 42 }, { "finished_position", "/body/p[3]" } });
        require(progress.percent == 42 && progress.finished, "Saved reader progress was not read");
    }
    // QMap yields key order, so permute the fields assigned to those keys.
    for (const auto sort : { Sort::Title, Sort::Author, Sort::Series }) {
        const QStringList expected{ "٢", "10", "a" };
        int permutation[]{ 0, 1, 2 };
        do {
            Index index;
            for (int i = 0; i < 3; ++i) {
                const auto name = expected[permutation[i]];
                const auto key = QString::number(i);
                auto item = book(key, sort == Sort::Title ? name : key, name, 1);
                item.series = name;
                index.books.insert(item.key, item);
            }
            QStringList ordered;
            for (const auto *item : arrange(index, { sort, Filter::All, {} }))
                ordered.append(item->author);
            require(ordered == expected,
                    "Mixed decimal digits and letters changed order with input order");
        } while (std::next_permutation(permutation, permutation + 3));
    }
    {
        Index index;
        auto first = book("a", "٠۲", "Ann ٢", 1);
        auto second = book("b", "2", "Ann 02", 1);
        first.series = "٠2";
        first.seriesIndex = 3;
        second.series = "2";
        second.seriesIndex = 1;
        index.books.insert(first.key, first);
        index.books.insert(second.key, second);
        for (const auto sort : { Sort::Title, Sort::Author })
            require(titles(arrange(index, { sort, Filter::All, {} })) == (QStringList{ "٠۲", "2" }),
                    "Equal numbers did not fall back to the book key");
        require(titles(arrange(index, { Sort::Series, Filter::All, {} }))
                        == (QStringList{ "2", "٠۲" }),
                "Equal series numbers did not fall back to series position");
        require(titles(arrange(index, { Sort::Title, Filter::All, "۲" })) == QStringList{ "٠۲" },
                "Numeric sorting changed search or display text");
        index.books["a"].title = QStringLiteral("\U000104A2"); // Osmanya digit two
        index.books["b"].title = "10";
        require(arrange(index, { Sort::Title, Filter::All, {} }).first()->key == "a",
                "A decimal digit outside the BMP sorted after ten");
        index.books["a"].title = QStringLiteral("Book ٠\U000104A2３");
        index.books["b"].title = "Book 10";
        require(arrange(index, { Sort::Title, Filter::All, {} }).first()->key == "b",
                "A number written in three scripts was split into separate runs");
    }
    {
        Index index;
        auto one = book("a", "Volume 0002B", "Jane Brontë", 1);
        auto two = book("b", "Volume 2A", "Jane Bronte", 1);
        auto missing = book("c", "Volume 001", {}, 1);
        one.series = "Saga 02";
        two.series = "Sága 2";
        for (const auto &item : { one, two, missing })
            index.books.insert(item.key, item);
        for (auto sort : { Sort::Opened, Sort::Added, Sort::Title })
            require(titles(arrange(index, { sort, Filter::All, {} }))
                            == (QStringList{ missing.title, two.title, one.title }),
                    "A numeric tie hid the title suffix");
        for (auto sort : { Sort::Author, Sort::Series })
            require(titles(arrange(index, { sort, Filter::All, {} }))
                            == (QStringList{ two.title, one.title, missing.title }),
                    "Author or series ties changed the order of titles or missing metadata");

        index.books["a"].author = "Mary Adams";
        index.books["b"].series = "Saga 10";
        for (auto sort : { Sort::Author, Sort::Series })
            require(arrange(index, { sort, Filter::All, {} }).first()->key == one.key,
                    "A metadata change left an outdated sort key");

        // A combining mark alone folds to nothing but still counts as a supplied name.
        index.books["b"].series = index.books["b"].author = QStringLiteral("\u0301");
        for (auto sort : { Sort::Author, Sort::Series })
            require(arrange(index, { sort, Filter::All, {} }).first()->key == two.key,
                    "A supplied name was sorted as missing after folding");
    }
    {
        Index index;
        for (const auto &item :
             { book("a", "C", {}, 5, 2), book("b", "B", {}, 5, 2), book("c", "A", {}, 5, 1),
               book("d", "Z", {}, 4, 2), book("e", "Page 11", {}, 1), book("f", "Page 2", {}, 1) })
            index.books.insert(item.key, item);
        require(titles(arrange(index, { Sort::Opened, Filter::All, {} }))
                        == (QStringList{ "B", "C", "Z", "A", "Page 2", "Page 11" }),
                "An opening tie mixed addition dates or lost a title");
        require(titles(arrange(index, { Sort::Added, Filter::All, {} }))
                        == (QStringList{ "A", "B", "C", "Z", "Page 2", "Page 11" }),
                "An addition tie used opening dates instead of titles");
    }
    std::puts("library checks passed");
    return 0;
}
