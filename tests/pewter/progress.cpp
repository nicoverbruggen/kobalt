#include "nickel.h"
#include "hosts/kobo/common/native_progress.h"
#include "hosts/kobo/common/native_publication.h"
#include "publication/book_provider.h"
#include "reading/reading_bridge.h"
#include "storage/record_writer.h"
#include "support/main_thread.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QRegularExpression>
#include <QSemaphore>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

// Checks the firmware adapter's progress writeback against pewter, the fake
// Nickel: which Nickel functions Kobalt calls, with which values, in which
// order and on which thread, what reaches the book row, and that a refused
// or failed save leaves the row as it was. doc/sync-data.md describes the
// contract.
namespace {
using kobalt::NativeProgress;
using kobalt::NativeSaveResult;
using kobalt::ReadingActivity;
using kobalt::ReadingEstimates;
using kobalt::ReadingProgress;

constexpr bool firmware4 = QT_VERSION < QT_VERSION_CHECK(6, 0, 0);
const QString book = QStringLiteral("file:///mnt/onboard/pewter.kepub.epub");
const QString chapterRow = book.mid(7) + QStringLiteral("!OEBPS!chapter2.xhtml");
const QString openedAt = QStringLiteral("2026-01-02T03:04:05Z");
// Kobalt's position: chapter file, element and character offset. Firmware 4
// stores the element only; firmware 5 and 6 keep the offset.
const QString position = QStringLiteral("OEBPS/chapter2.xhtml#kobo.3.1:12");
const QString storedPosition =
        firmware4 ? QStringLiteral("OEBPS/chapter2.xhtml#kobo.3.1") : position;

void addBook()
{
    pewter::addContent({ { "ContentID", book },
                         { "ContentType", 6 },
                         { "MimeType", "application/x-kobo-epub+zip" },
                         { "Title", "Pewter" },
                         { "ChapterIDBookmarked", "OEBPS/chapter1.xhtml#kobo.1.1" },
                         { "DateLastRead", openedAt },
                         { "ReadStatus", 1 },
                         { "___PercentRead", 10 },
                         { "ReadStateSynced", true },
                         { "FirstTimeReading", true } });
    pewter::addContent({ { "ContentID", chapterRow },
                         { "ContentType", 9 },
                         { "BookID", book },
                         { "___PercentRead", 0 } });
}

// Page 15 of 100, page 5 of 9 in the second chapter.
ReadingActivity activity()
{
    ReadingActivity value;
    value.position = position;
    value.page = 14;
    value.pages = 100;
    value.chapters = {
        { QStringLiteral("One"), QStringLiteral("OEBPS/chapter1.xhtml"), 0, 0, 2000 },
        { QStringLiteral("Two"), QStringLiteral("OEBPS/chapter2.xhtml"), 10, 0, 3000 }
    };
    value.chapter.current = 1;
    value.chapter.page = 5;
    value.chapter.pages = 9;
    return value;
}

const ReadingEstimates estimates{ 120000, 3600000, false };

ReadingProgress current(const NativeProgress &progress)
{
    QString error;
    const auto value = progress.read(&error);
    require(value.valid && error.isEmpty(), "Kobalt reads the stored progress before it writes");
    return value;
}

void openWithSavedPosition()
{
    class Endpoint final : public kobalt::native::PublicationEndpoint
    {
    public:
        int port() const override { return 0; }

        bool active() const override { return true; }
    };

    const kobalt::BookProvider provider{ "test",
                                         kobalt::BookAccess::Local,
                                         {},
                                         [](const kobalt::BookRequest &, kobalt::BookInspection *,
                                            QString *) { return std::make_unique<Endpoint>(); } };
    kobalt::NativePublication publication(provider);
    Volume volume(new VolumeData{ book, { { "ChapterIDBookmarked", position } } });
    QString error;
    require(publication.open(&volume, nullptr, &error) && publication.location() == position,
            "open at the saved Nickel position");
    pewter::options().invalidLocation = true;
    require(publication.open(&volume, nullptr, &error) && publication.location().isEmpty(),
            "open without an invalid Nickel position");
    pewter::options().invalidLocation = false;
    pewter::options().emptyTeng = true;
    require(publication.open(&volume, nullptr, &error) && publication.location().isEmpty(),
            "open when Nickel cannot convert its saved position");
    pewter::options().emptyTeng = false;
}

// Reading the committed row keeps both forms of a Kobo Stack position.
void readKoboStackPosition(NativeProgress &progress)
{
    const auto original = current(progress);
    QSqlQuery query(pewter::database());
    require(query.prepare("UPDATE content SET ChapterIDBookmarked = ? WHERE ContentID = ?"),
            "prepare a change to the committed bookmark");
    const auto setBookmark = [&](const QString &location) {
        query.bindValue(0, location);
        query.bindValue(1, book);
        require(query.exec(), "set the committed bookmark");
    };
    const QString cfi = QStringLiteral("epubcfi(/6/4[item2]!/4/2/1:7)");
    for (const auto &location : { cfi, QStringLiteral("OEBPS/chapter2.xhtml^^") + cfi }) {
        setBookmark(location);
        requireSame(current(progress).location, location,
                    "the adapter keeps the synced CFI intact");
    }
    setBookmark(original.location);
}

bool write(NativeProgress &progress, const QString &location, double percent, bool finished,
           QString *error, ReadingProgress *verified = nullptr, NativeSaveResult *outcome = nullptr)
{
    // The reader writes at a lifecycle boundary, where no input can arrive.
    kobalt::mainthread::AllowBlocking allow("pewter: a lifecycle boundary");
    const auto expected = current(progress);
    pewter::clearCalls();
    const auto shown = activity();
    const auto result = progress.write(expected, location, percent, finished, &estimates, &shown);
    if (outcome)
        *outcome = result;
    if (error)
        *error = result.message();
    if (verified && result.saved())
        *verified = result.baseline();
    return result.saved();
}

void requestStoreBookmark()
{
    const QString id = QStringLiteral("pewter-sync-book");
    auto row = pewter::row(book);
    row["ContentID"] = id;
    pewter::addContent(row);
    NativeProgress progress(id);
    const auto saved = current(progress);
    row["ChapterIDBookmarked"] = storedPosition;
    row["DateLastRead"] = QStringLiteral("2026-02-02T03:04:05Z");
    ReadingProgress reply;
    auto receive = [&](const ReadingProgress &value) { reply = value; };
    pewter::options().syncEligible = false;
    progress.requestBookmark(receive);
    require(!pewter::find("SyncManagerBase::getBookmark"), "Nickel can refuse a bookmark request");
    pewter::options().syncEligible = true;
    progress.requestBookmark(receive);
    progress.requestBookmark(receive);
    require(pewter::callNames().count("SyncManagerBase::getBookmark") == 2,
            "opening and waking each request a bookmark");
    pewter::deliverBookmark(pewter::row(book));
    require(!reply.valid, "a different book's reply reached the reader");
    pewter::deliverBookmark(pewter::row(id));
    require(reply == saved, "the opening reply did not reach the reader");
    pewter::deliverBookmark(row);
    require(reply.valid && reply.book == id && reply.modified > saved.modified
                    && reply.location == storedPosition && current(progress) == saved,
            "a delayed opening reply consumed the newer wake reply or changed the saved row");
}

void writeStoreChapter()
{
    const QString storeBook = QStringLiteral("pewter-store-book");
    auto volume = pewter::row(book);
    volume["ContentID"] = storeBook;
    pewter::addContent(volume);
    const auto id = storeBook + QStringLiteral("!!OEBPS/chapter2.xhtml");
    pewter::addContent({ { "ContentID", id }, { "ContentType", 9 }, { "BookID", storeBook } });
    NativeProgress progress(storeBook, true);
    progress.setPackagePath(QStringLiteral("package.opf"));
    QString error;
    require(write(progress, position, 15, false, &error), qPrintable(error));
    requireSame(pewter::row(id).value("___PercentRead").toInt(), 55,
                "a store book with a root OPF uses its volume ID and an empty folder");

    const auto absent = QStringLiteral("OEBPS/absent.xhtml");
    require(write(progress, absent, 16, false, &error), qPrintable(error));
    require(!pewter::find("ShortcoverManager::updatePercentRead"),
            "a missing chapter still saves the book");
    pewter::addContent({ { "ContentID", storeBook + "!!" + absent },
                         { "ContentType", 9 },
                         { "BookID", book } });
    require(write(progress, absent, 17, false, &error), qPrintable(error));
    require(!pewter::find("ShortcoverManager::updatePercentRead"),
            "an exact chapter ID owned by a different book is never updated");
}

void writeStackPosition(NativeProgress &progress)
{
    if (firmware4)
        return;
    const QString first = "OEBPS/chapter2.xhtml^^epubcfi(/6/4[item2]!/4/2/1:7)";
    const QString moved = "OEBPS/chapter2.xhtml^^epubcfi(/6/4[item2]!/4/2/1:21)";
    QSqlQuery query(pewter::database());
    query.prepare(
            "UPDATE content SET ChapterIDBookmarked=?, ReadStatus=1, ___PercentRead=25, ReadStateSynced=1 WHERE ContentID=?");
    query.addBindValue(first);
    query.addBindValue(book);
    require(query.exec(), "seed a synced Stack bookmark");
    {
        kobalt::mainthread::AllowBlocking allow("pewter: open a synced Stack book");
        require(progress.markReading(), "open a synced Stack book");
        require(pewter::row(book).value("ReadStateSynced").toBool(),
                "opening keeps the Stack sync flag");
    }
    QString error;
    for (const auto &location : { first, QString(), QString("OEBPS/chapter2.xhtml"),
                                  QString("epubcfi(/6/4!/4/2/1:21)") }) {
        require(write(progress, location, 23, false, &error), qPrintable(error));
        const auto row = pewter::row(book);
        requireSame(row.value("ChapterIDBookmarked"), first, "keep the synced CFI");
        requireSame(row.value("___PercentRead").toInt(), 25, "keep its synced percentage");
        require(row.value("ReadStateSynced").toBool()
                        && !pewter::find("BookmarkSyncManager::sendBookmark"),
                "an unchanged or unmappable Stack position stays synced");
    }
    require(write(progress, {}, 100, true, &error), qPrintable(error));
    requireSame(current(progress).status, 1, "an unmapped finish keeps the native reading status");
    requireSame(pewter::row(book).value("___PercentRead").toInt(), 25,
                "an unmapped finish keeps the percentage");
    require(write(progress, moved, 32, false, &error), qPrintable(error));
    requireSame(current(progress).location, moved, "persist the complete new Stack bookmark");
    require(pewter::find("BookmarkSyncManager::sendBookmark"), "request upload after moving");
    query.bindValue(0, "#");
    require(query.exec(), "seed a cloud book without an existing CFI");
    NativeProgress cloud(book, true);
    require(write(cloud, {}, 100, true, &error), qPrintable(error));
    const auto row = pewter::row(book);
    requireSame(row.value("ChapterIDBookmarked"), "#", "preserve an unmapped cloud bookmark");
    requireSame(row.value("ReadStatus").toInt(), 1, "preserve its native status");
    requireSame(row.value("___PercentRead").toInt(), 25, "preserve its native percentage");
    require(row.value("ReadStateSynced").toBool()
                    && !pewter::find("BookmarkSyncManager::sendBookmark"),
            "an unmapped cloud finish stays synced");
}

int indexOf(const QByteArray &name)
{
    return pewter::callNames().indexOf(name);
}

// The calls that open, save and close the transaction and request the upload.
QList<QByteArray> boundaries()
{
    static const QList<QByteArray> names{ "DatabaseAdapter::beginTransaction",
                                          "VolumeManager::getById",
                                          "VolumeManager::updateFields",
                                          "DatabaseAdapter::endTransaction",
                                          "BookmarkSyncManagerBase::syncReadingState",
                                          "BookmarkSyncManager::sendBookmark" };
    QList<QByteArray> result;
    for (const auto &name : pewter::callNames())
        if (names.contains(name))
            result.append(name);
    return result;
}

// Kobalt Library requests screen refreshes through the display hooks.
// This test never installs hooks.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    require(false, "the progress test attempted to install a loader hook");
    return nullptr;
}

void requireMainThread()
{
    for (const auto &call : pewter::calls())
        require(call.mainThread, "Kobalt calls Nickel on Nickel's interface thread");
}

void requireRefusedWrite(const QVariantMap &before, const char *message)
{
    require(pewter::row(book) == before, message);
    require(!pewter::find("BookmarkSyncManager::sendBookmark"),
            "a refused save asks Nickel for no upload");
}

void markReading(NativeProgress &progress)
{
    pewter::clearCalls();
    {
        kobalt::mainthread::AllowBlocking allow("pewter: the book opens before input");
        require(progress.markReading(), "opening marks the book as reading");
    }
    requireNames(
            boundaries(),
            (QList<QByteArray>{ "DatabaseAdapter::beginTransaction", "VolumeManager::updateFields",
                                "DatabaseAdapter::endTransaction" }),
            "opening updates the status in one transaction");
    const auto *update = pewter::find("VolumeManager::updateFields");
    require(update->inTransaction, "the status update runs inside Nickel's transaction");
    const QVariantMap fields{ { "ReadStatus", 1 },
                              { "FirstTimeReading", false },
                              { "ReadStateSynced", false },
                              { "HideFromHomePage", false } };
    requireSame(update->arguments.value("fields"), fields,
                "opening sets the status fields of Nickel's updateReadingStatus only");
    requireSame(pewter::find("DatabaseAdapter::endTransaction")->arguments.value("commit"), true,
                "opening commits the status");
    require(!pewter::find("Repository::refreshCache"),
            "opening leaves Nickel's Volume cache to updateFields instead of reloading it");
    require(!pewter::row(book).value("ReadStateSynced").toBool(),
            "opening marks the reading state for upload");
    requireSame(pewter::row(book).value("DateLastRead"), openedAt, "opening keeps DateLastRead");
    {
        kobalt::mainthread::AllowBlocking allow("pewter: the book opens before input");
        pewter::clearCalls();
        require(progress.markReading(), "reopen a book already marked as reading");
        requireNames(boundaries(),
                     (QList<QByteArray>{ "DatabaseAdapter::beginTransaction",
                                         "DatabaseAdapter::endTransaction" }),
                     "a matching row needs no Volume update");
        requireSame(pewter::find("DatabaseAdapter::endTransaction")->arguments.value("commit"),
                    true, "the read-only opening transaction commits");
        for (const auto &field : { "HideFromHomePage", "ReadStateSynced", "FirstTimeReading" }) {
            QSqlQuery query(pewter::database());
            query.prepare(QStringLiteral("UPDATE content SET %1=1 WHERE ContentID=?").arg(field));
            query.addBindValue(book);
            require(query.exec(), "change a status flag before reopening");
            pewter::clearCalls();
            require(progress.markReading() && pewter::find("VolumeManager::updateFields")
                            && !pewter::row(book).value(field).toBool(),
                    "a changed status flag still needs a Volume update");
        }
    }
    requireMainThread();
}

void writePartway(NativeProgress &progress)
{
    QString error;
    ReadingProgress verified;
    require(write(progress, position, 15, false, &error, &verified), qPrintable(error));
    requireNames(boundaries(),
                 (QList<QByteArray>{ "DatabaseAdapter::beginTransaction", "VolumeManager::getById",
                                     "VolumeManager::getById", "VolumeManager::updateFields",
                                     "DatabaseAdapter::endTransaction",
                                     "BookmarkSyncManagerBase::syncReadingState",
                                     "BookmarkSyncManager::sendBookmark" }),
                 "a save fills a fresh Volume, updates, commits, then asks for the upload");
    for (const auto &setter :
         { "VolumeManager::updateBookmark", "Content::setReadStatus",
           "Content::setFirstTimeReading", "Content::setPercentRead",
           "Volume::setRestOfBookEstimate", "Volume::setCurrentChapterEstimate",
           "Volume::setCurrentChapterProgress" }) {
        const int index = indexOf(setter);
        require(index > indexOf("VolumeManager::getById")
                        && index < indexOf("VolumeManager::updateFields"),
                setter);
    }
    const auto *update = pewter::find("VolumeManager::updateFields");
    require(update->inTransaction, "the progress update runs inside Nickel's transaction");
    requireSame(update->arguments.value("where"), (QVariantMap{ { "ContentID", book } }),
                "the update selects the book by its content ID");
    const auto fields = update->arguments.value("fields").toMap();
    for (const auto &unchanged : { "ContentID", "Title", "ReadStatus", "MimeType" })
        require(!fields.contains(unchanged), "Kobalt writes only the fields that changed");
    requireSame(pewter::find("DatabaseAdapter::endTransaction")->arguments.value("commit"), true,
                "the save commits");
    require(!pewter::find("BookmarkSyncManager::sendBookmark")->inTransaction,
            "Kobalt asks for the upload after the commit");
    requireMainThread();

    const auto row = pewter::row(book);
    requireSame(row.value("ChapterIDBookmarked"), storedPosition,
                "the position reaches the book row");
    requireSame(verified.location,
                firmware4 ? QStringLiteral("OEBPS/chapter2.xhtml#kobo.3.1") : position,
                "Kobalt reports the position Nickel stored");
    requireSame(row.value("___PercentRead").toInt(), 15, "the book row stores Kobalt's percentage");
    requireSame(row.value("ReadStatus").toInt(), 1, "the book stays in reading");
    require(!row.value("ReadStateSynced").toBool(), "the save marks the reading state for upload");
    require(!row.value("FirstTimeReading").toBool(), "the save clears FirstTimeReading");
    requireSame(row.value("RestOfBookEstimate").toInt(), 3600, "the book estimate is in seconds");
    requireSame(row.value("CurrentChapterEstimate").toInt(), 120,
                "the chapter estimate is in seconds");
    require(std::abs(row.value("CurrentChapterProgress").toDouble() - 4.0 / 9) < 1e-9,
            "chapter progress counts the pages before this one: page 5 of 9 is 4/9");
    const auto date = row.value("DateLastRead").toString();
    require(QRegularExpression(QStringLiteral("^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\dZ$"))
                    .match(date)
                    .hasMatch(),
            "DateLastRead is UTC in whole seconds");
    require(date > openedAt, "DateLastRead moves forward");
    const auto *upload = pewter::find("BookmarkSyncManager::sendBookmark");
    requireSame(upload->arguments.value("ChapterIDBookmarked"), storedPosition,
                "the upload request carries the stored position");
    if (firmware4) {
        const auto *chapter = pewter::find("ShortcoverManager::updatePercentRead");
        require(chapter, "firmware 4 also writes the KEPUB chapter row");
        require(chapter->inTransaction, "the chapter row is part of the same transaction");
        requireSame(chapter->arguments.value("id"), chapterRow,
                    "Kobalt finds the current chapter's row");
        requireSame(pewter::row(chapterRow).value("___PercentRead").toInt(), 55,
                    "the chapter row counts the page on screen: page 5 of 9 is 55");
    } else {
        require(!pewter::find("ShortcoverManager::updatePercentRead"),
                "firmware 5 and 6 save only the book row");
    }
}

void writeLastPage(NativeProgress &progress)
{
    QString error;
    require(write(progress, position, 100, false, &error), qPrintable(error));
    // Nickel's firmware 4 reader keeps 99 until the book is finished;
    // firmware 5 and 6 store 100 on the last page.
    requireSame(pewter::row(book).value("___PercentRead").toInt(), firmware4 ? 99 : 100,
                "the last page stores the firmware's own percentage");
    requireSame(pewter::row(book).value("ReadStatus").toInt(), 1,
                "the last page does not finish the book");
}

void writeFinished(NativeProgress &progress)
{
    QString error;
    require(write(progress, position, 100, true, &error), qPrintable(error));
    const auto row = pewter::row(book);
    requireSame(row.value("ReadStatus").toInt(), 2, "a finished book has ReadStatus 2");
    requireSame(row.value("___PercentRead").toInt(), 100, "a finished book stores 100");
    requireSame(row.value("RestOfBookEstimate").toInt(), 0, "a finished book has no time left");
    requireSame(row.value("CurrentChapterEstimate").toInt(), 0,
                "a finished chapter has no time left");
    require(!pewter::find("ShortcoverManager::updatePercentRead"),
            "a finished book leaves the chapter row alone");
    require(pewter::find("BookmarkSyncManager::sendBookmark"),
            "a finished book asks for the upload");
}

void writeTimeOnly(NativeProgress &progress)
{
    // An unmappable KEPUB position: update activity without replacing the
    // bookmark or requesting an upload.
    {
        QSqlQuery query(pewter::database());
        query.exec(QStringLiteral("UPDATE content SET ReadStateSynced = 1 WHERE ContentID = '%1'")
                           .arg(book));
    }
    const auto before = pewter::row(book);
    QString error;
    require(write(progress, QString(), 20, false, &error), qPrintable(error));
    const auto row = pewter::row(book);
    require(!pewter::find("VolumeManager::updateBookmark"), "no position, no bookmark call");
    requireSame(row.value("ChapterIDBookmarked"), before.value("ChapterIDBookmarked"),
                "Nickel keeps its own position");
    requireSame(row.value("___PercentRead").toInt(), 20, "the percentage is still written");
    require(row.value("DateLastRead").toString() > before.value("DateLastRead").toString(),
            "the book still becomes the most recently read one");
    require(row.value("ReadStateSynced").toBool(), "only the bookmark call clears the sync flag");
    requireSame(row.value("adobe_location"), before.value("adobe_location"),
                "activity-only saving preserves the secondary native location");
    require(!pewter::find("BookmarkSyncManager::sendBookmark"),
            "a time-only record asks for no upload");
}

void refuseUnmappedTolinoPosition(NativeProgress &progress)
{
    if (firmware4)
        return;
    const auto expected = current(progress);
    const auto before = pewter::row(book);
    const auto shown = activity();
    pewter::options().tolino = true;
    pewter::clearCalls();
    NativeSaveResult result;
    {
        kobalt::mainthread::AllowBlocking allow("pewter: a lifecycle boundary");
        result = progress.write(expected, QString(), 20, false, &estimates, &shown);
    }
    pewter::options().tolino = false;
    require(result.status() == NativeSaveResult::Status::Rejected,
            "an unmapped Tolino position is rejected before native writes");
    require(!pewter::find("DatabaseAdapter::beginTransaction")
                    && !pewter::find("VolumeManager::updateBookmark"),
            "an unmapped Tolino position does not enter a transaction or change its bookmark");
    requireRefusedWrite(before, "an unmapped Tolino position preserves committed progress");
}

void refuseFailures(NativeProgress &progress)
{
    QString error;
    auto before = pewter::row(book);

    NativeSaveResult outcome;
    pewter::options().beginFails = true;
    require(!write(progress, position, 30, false, &error, nullptr, &outcome),
            "a busy database refuses the save");
    require(outcome.status() == NativeSaveResult::Status::BusyBeforeWrite,
            "transaction-entry failure retains its typed busy result");
    require(!outcome.baseline().valid, "a refused write has no verified baseline");
    require(!error.isEmpty(), "a refused save reports why");
    require(!pewter::find("VolumeManager::updateFields"), "a busy database gets no update");
    requireRefusedWrite(before, "a busy database leaves the row as it was");
    pewter::options().beginFails = false;

    error.clear();
    pewter::options().updateFails = true;
    require(!write(progress, position, 30, false, &error), "a rejected update fails the save");
    requireNames(
            pewter::callNames().mid(
                    pewter::callNames().lastIndexOf("DatabaseAdapter::endTransaction")),
            (QList<QByteArray>{ "DatabaseAdapter::endTransaction", "Repository::refreshCache" }),
            "a rejected update rolls back and discards Nickel's cache");
    requireSame(pewter::find("DatabaseAdapter::endTransaction")->arguments.value("commit"), false,
                "a rejected update does not commit");
    requireRefusedWrite(before, "a rejected update leaves the row as it was");
    pewter::options().updateFails = false;

    error.clear();
    pewter::options().commitFails = true;
    require(!write(progress, position, 30, false, &error, nullptr, &outcome),
            "a failed commit fails the save");
    require(outcome.status() == NativeSaveResult::Status::Unverified,
            "commit failure must not become a retryable transaction-entry failure");
    require(pewter::find("Repository::refreshCache"), "a failed commit discards Nickel's cache");
    requireRefusedWrite(before, "a failed commit leaves the row as it was");
    pewter::options().commitFails = false;

    // A successful commit is insufficient when the persisted fields differ.
    QSqlQuery alter(pewter::database());
    require(alter.exec("CREATE TRIGGER change_saved_percent AFTER UPDATE OF ___PercentRead "
                       "ON content BEGIN UPDATE content SET ___PercentRead = 7 "
                       "WHERE ContentID = NEW.ContentID; END"),
            "create the persisted-value mismatch fixture");
    require(!write(progress, position, 30, false, &error, nullptr, &outcome),
            "a committed but mismatched row is not a verified save");
    require(outcome.status() == NativeSaveResult::Status::Unverified && !outcome.baseline().valid,
            "readback failure must not publish a verified baseline");
    requireSame(pewter::row(book).value("___PercentRead").toInt(), 7,
                "the mismatch fixture actually changed persisted data");
    require(alter.exec("DROP TRIGGER change_saved_percent"), "remove the mismatch fixture");

    error.clear();
    {
        // Another writer, such as Nickel's sync, moves the position after
        // Kobalt read it.
        kobalt::mainthread::AllowBlocking allow("pewter: a lifecycle boundary");
        const auto expected = current(progress);
        QSqlQuery query(pewter::database());
        require(query.exec(QStringLiteral("UPDATE content SET ChapterIDBookmarked = "
                                          "'OEBPS/chapter9.xhtml#kobo.1.1' WHERE ContentID = '%1'")
                                   .arg(book)),
                "the test moves the stored position");
        before = pewter::row(book);
        pewter::clearCalls();
        const auto shown = activity();
        const auto result = progress.write(expected, position, 30, false, &estimates, &shown);
        require(result.status() == NativeSaveResult::Status::ProgressChanged,
                "a position changed by another writer refuses the save");
    }
    require(!pewter::find("VolumeManager::updateFields"), "a changed position gets no update");
    requireRefusedWrite(before, "a changed position stays as the other writer left it");

    error.clear();
    pewter::options().sleeping = true;
    require(!write(progress, position, 30, false, &error), "a sleeping device refuses the save");
    require(!pewter::find("DatabaseAdapter::beginTransaction"),
            "a sleeping device does not touch Nickel's database");
    pewter::options().sleeping = false;

    error.clear();
    pewter::options().syncEligible = false;
    require(write(progress, position, 30, false, &error), qPrintable(error));
    require(pewter::find("BookmarkSyncManagerBase::syncReadingState")
                    && !pewter::find("BookmarkSyncManager::sendBookmark"),
            "Nickel decides whether the reading state is uploaded");
    pewter::options().syncEligible = true;
}

void recoverStaleCache(NativeProgress &progress)
{
    auto stale = pewter::row(book);
    stale.insert("ChapterIDBookmarked", "OEBPS/chapter9.xhtml#kobo.1.1");
    pewter::options().cachedVolume = stale;
    QString error;
    require(DatabaseAdapter::beginTransaction("KoboReader.sqlite"),
            "the test opens another native transaction");
    require(!write(progress, position, 30, false, &error),
            "a nested native transaction must refuse the save");
    require(pewter::transactionOpen() && !pewter::find("Repository::refreshCache")
                    && !pewter::find("DatabaseAdapter::endTransaction"),
            "cache recovery touched another native transaction");
    require(DatabaseAdapter::endTransaction("KoboReader.sqlite", false),
            "the test releases its native transaction");
    error.clear();
    require(write(progress, position, 30, false, &error),
            "a stale cached Volume must recover in the same save");
    const auto names = pewter::callNames();
    require(names.count("Repository::refreshCache") == 1
                    && names.count("VolumeManager::updateFields") == 1
                    && names.count("BookmarkSyncManager::sendBookmark") == 1,
            "cache recovery repeated its refresh, write or upload");
    require(!pewter::find("Repository::refreshCache")->inTransaction,
            "the cache refresh ran inside a transaction");
    const auto before = pewter::row(book);
    pewter::options().cachedVolume = stale;
    pewter::options().refreshClearsCache = false;
    error.clear();
    require(!write(progress, position, 30, false, &error),
            "a cache that stays stale must refuse the save");
    require(pewter::callNames().count("Repository::refreshCache") == 1,
            "a persistent stale cache caused repeated refreshes");
    require(!pewter::find("VolumeManager::updateFields"), "a stale cache gets no update");
    requireRefusedWrite(before, "a stale cache leaves committed progress intact");
    QSqlQuery lock(pewter::database());
    require(lock.exec("BEGIN IMMEDIATE"), "a stale-cache failure releases its transaction");
    require(lock.exec("ROLLBACK"), "the test releases its lock");
    pewter::options().cachedVolume.clear();
    pewter::options().refreshClearsCache = true;
}

// The opening read counts as the first progress check. A failed one leaves
// the check pending, so the reader reads the row again.
void readAtOpening()
{
    {
        NativeProgress opening(book);
        const auto row = opening.readOpening();
        require(row.valid && row.book == book, "the opening reads the stored progress");
        require(!opening.takeChange(),
                "a successful opening read leaves no progress check pending");
    }
    {
        NativeProgress opening(book);
        QSqlQuery writer(pewter::database());
        require(writer.exec("BEGIN EXCLUSIVE"), "hold the fake Nickel database");
        QString error;
        const auto row = opening.readOpening(&error);
        require(writer.exec("ROLLBACK"), "release the fake Nickel database");
        require(!row.valid && !error.isEmpty(), "a locked database fails the opening read");
        require(opening.takeChange(), "a failed opening read leaves the first check pending");
    }
    requireMainThread();
}

void markRecent(NativeProgress &progress)
{
    pewter::clearCalls();
    {
        kobalt::mainthread::AllowBlocking allow("pewter: the book closes");
        progress.markRecent();
    }
    const auto *recent = pewter::find("ActivityManager::makeRecentBookActivity");
    require(recent, "closing records the book for Nickel's Home screen");
    requireSame(recent->arguments.value("id"), book, "the recent book is this book");
    requireSame(recent->arguments.value("enabled"), true, "the book's storage is connected");
    requireSame(recent->arguments.value("notify"), true, "Nickel's Home screen is notified");
    requireMainThread();
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    require(directory.isValid(), "a scratch directory for KoboReader.sqlite");
    pewter::start(directory.path());
    addBook();
    requestStoreBookmark();
    require(NativeProgress::available(), "the adapter resolves every Nickel function it requires");
    const auto syncing = NativeProgress::syncQuery();
    require(syncing && !syncing(), "the adapter can read an idle sync manager");
    pewter::options().syncing = true;
    require(syncing(), "the adapter observes an active sync");
    pewter::options().syncing = false;
    require(!syncing(), "the adapter observes the end of sync");
    readAtOpening();
    NativeProgress progress(book);
    progress.setPackagePath(QStringLiteral("OEBPS/content.opf"));
    {
        QSqlQuery writer(pewter::database());
        require(writer.exec("BEGIN EXCLUSIVE"), "hold the fake Nickel database");
        ReadingProgress result;
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, SIGNAL(timeout()), &loop, SLOT(quit()));
        progress.changeAvailable = [&loop] { loop.quit(); };
        auto awaitPoll = [&] {
            timeout.start(5000);
            loop.exec();
            require(timeout.isActive(), "the worker delivered the progress query");
            timeout.stop();
            return progress.poll(false, result);
        };
        require(!progress.poll(true, result), "interactive progress query returns pending");
        require(awaitPoll() && !result.valid, "a locked database reports an unavailable position");
        // Queue the next poll behind a held worker job. The interface must
        // release its transaction while the poll is still pending, even if
        // SQLite would return busy before a zero-delay GUI timer could fire.
        QSemaphore entered, release;
        kobalt::storage::RecordWriter blocker;
        require(blocker.tryPost([&] {
            entered.release();
            return release.tryAcquire(1, 5000);
        }),
                "hold the progress worker");
        require(entered.tryAcquire(1, 5000), "progress worker is held");
        require(!progress.poll(true, result), "a queued progress query returns pending");
        require(writer.exec("ROLLBACK"),
                "release the fake Nickel database while the poll is pending");
        release.release();
        require(awaitPoll() && result.valid && result.book == book,
                "the pending poll reads the book after the interface releases the lock");
        require(!progress.poll(false, result), "each completed poll is collected once");

        progress.takeChange();
        require(!progress.poll(true, result), "start a poll before the lifecycle read");
        current(progress);
        timeout.start(5000);
        loop.exec();
        require(timeout.isActive() && !progress.poll(false, result) && progress.takeChange(),
                "a newer lifecycle read supersedes the in-flight poll and requests a fresh check");
        timeout.stop();
        progress.changeAvailable = {};
        requireMainThread();
    }
    if (!firmware4)
        openWithSavedPosition();
    readKoboStackPosition(progress);
    markReading(progress);
    recoverStaleCache(progress);
    writePartway(progress);
    writeLastPage(progress);
    writeFinished(progress);
    writeTimeOnly(progress);
    refuseUnmappedTolinoPosition(progress);
    refuseFailures(progress);
    writeStackPosition(progress);
    markRecent(progress);
    if (firmware4)
        writeStoreChapter();
    std::printf("pewter progress checks passed (Qt %s)\n", qVersion());
    return 0;
}
