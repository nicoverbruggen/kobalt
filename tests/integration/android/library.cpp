#include "hosts/android/library_files.h"
#include "hosts/android/library_open.h"
#include "publication/publication.h"
#include "publication/whole_book_memory.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kobalt;

class LibraryTests final : public QObject
{
    Q_OBJECT
private slots:

    void rejectedImport_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("expected");
        const QString license = "META-INF/license.lcpl";
        auto loan = Publication::document(license, "{}");
        QString error;
        QVERIFY(loan.append(license, "{}", &error));
        QTest::newRow("protected") << loan.finish(&error) << strings::get("opening.protected");
        QFile book(KOBALT_TEST_BOOK);
        QVERIFY(book.open(QIODevice::ReadOnly));
        QTest::newRow("truncated") << book.read(1024) << strings::get("opening.damaged");
        const QString container = "META-INF/container.xml";
        auto incomplete = Publication::document(container, "<container/>");
        QVERIFY(incomplete.append(container, "<container/>", &error));
        QTest::newRow("no-inspection-error")
                << incomplete.finish(&error) << strings::get("error.cannot_read_the_publication");
    }

    void rejectedImport()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QString, expected);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile copy(root.filePath("copy.epub"));
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QCOMPARE(copy.write(bytes), bytes.size());
        copy.close();
        library::Store store(root.filePath("profile"), std::make_shared<library::LocalSource>());
        QList<bool> decisions;
        const auto finish = [&](bool accept) {
            decisions.append(accept);
            return true;
        };
        QString error;
        QVERIFY(!android::acceptImport(store, copy.fileName(), { "Loan.epub", finish }, error));
        QCOMPARE(decisions, QList<bool>{ false });
        QVERIFY(store.index().books.isEmpty());
        QCOMPARE(error, expected);
    }

    void markdownCopies()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        library::Book book;
        book.key = "content://provider/42";
        const auto legacy = android::libraryCachePath(root.path(), book);
        QVERIFY(legacy.endsWith(".epub"));
        for (const auto *suffix :
             { ".Md", ".MARKDOWN", ".FB2", ".Fb2.Zip", ".txt", ".EPUB3", ".epub" }) {
            book.name = QStringLiteral("Morning") + suffix;
            QCOMPARE(android::libraryCachePath(root.path(), book),
                     legacy.chopped(5) + QString::fromLatin1(suffix).toLower());
        }
        QFile copy(root.filePath("c0ffee.md"));
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QVERIFY(copy.write("# Morning\n") > 0);
        copy.close();
        library::Store store(root.filePath("profile"), std::make_shared<library::LocalSource>());
        bool accepted = false;
        QVERIFY(!store.addBook(copy.fileName(), "Morning.MD", [] { return false; }));
        QVERIFY(!store.index().books.contains(copy.fileName()));
        QFile invalid(root.filePath("bad.fb2"));
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        QVERIFY(invalid.write("invalid") > 0);
        invalid.close();
        const auto claim = [&] {
            accepted = true;
            return true;
        };
        QVERIFY(!store.addBook(invalid.fileName(), "Invalid.fb2", claim));
        QVERIFY(!accepted && !store.index().books.contains(invalid.fileName()));
        setMemorySampleProvider([] { return MemorySample{ 500000, 100000 }; });
        const bool importedUnderPressure = store.addBook(copy.fileName(), "Morning.MD", claim);
        setMemorySampleProvider({});
        QVERIFY(!importedUnderPressure && !accepted
                && !store.index().books.contains(copy.fileName()));
        QVERIFY(store.addBook(copy.fileName(), "Morning.MD", claim));
        QVERIFY(accepted);
        QCOMPARE(store.index().books.value(copy.fileName()).displayTitle(), "Morning");
        QVERIFY(store.addBook(copy.fileName(), "Evening"));
        QCOMPARE(store.index().books.value(copy.fileName()).displayTitle(), "Evening");
        QVERIFY(store.addBook(copy.fileName(), "Reading.Notes.txt"));
        const auto imported = store.index().books.value(copy.fileName());
        QCOMPARE(imported.name, "Reading.Notes.md");
        QCOMPARE(imported.displayTitle(), "Reading.Notes");
    }

    // The reader is idle until the provider finishes copying a folder book.
    void backWhileCopying()
    {
        android::LibraryOpen pending;
        using Back = android::LibraryOpen::Back;
        const auto first = pending.begin("content://folder/book", "/old");
        QVERIFY(pending.back(true, true) == Back::CancelCopy);
        QVERIFY(pending.complete(first).key.isEmpty());
        const auto second = pending.begin("content://folder/book", "/second");
        QVERIFY(pending.back(true, true) == Back::CancelCopy);
        const auto retry = pending.begin("content://folder/book", "/retry");
        QVERIFY(pending.complete(second).key.isEmpty());
        const auto selection = pending.complete(retry);
        QCOMPARE(selection.key, "content://folder/book");
        QCOMPARE(selection.position, "/retry");
        QVERIFY(pending.complete(retry).key.isEmpty());
        QVERIFY(pending.back(false, false) == Back::CloseReader);
        QVERIFY(pending.back(false, true) == Back::CloseReader);
        QVERIFY(pending.back(true, true) == Back::CloseReader);
        QVERIFY(pending.back(true, false) == Back::Exit);
    }

    // An imported copy and the same book on a shelf have different owners.
    void removeImportedCopy()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto profile = root.filePath("profile");
        const auto folder = root.filePath("shelf");
        const auto original = folder + "/original.epub";
        const auto copy = root.filePath("books/copy.epub");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(QDir().mkpath(root.filePath("books")));
        QVERIFY(QFile::copy(KOBALT_TEST_BOOK, original));
        QVERIFY(QFile::copy(original, copy));
        {
            library::Store store(profile, std::make_shared<library::LocalSource>());
            store.addFolder({ folder, "Shelf" });
            QTRY_VERIFY(!store.scanning());
            QVERIFY(store.index().books.contains(original));
            store.setProgress(original, 37, false);
            QVERIFY(store.addBook(copy));
            QVERIFY(store.index().books.contains(copy));
            QVERIFY(android::removeLibraryBook(store, copy, root.path()));
            QVERIFY(!store.index().books.contains(copy));
            QVERIFY(!QFile::exists(copy));
        }
        library::Store reopened(profile, std::make_shared<library::LocalSource>());
        QVERIFY(!reopened.index().books.contains(copy));
        QVERIFY(reopened.index().hasFolder(folder));
        QCOMPARE(reopened.index().books.value(original).percent, 37);
        // An unavailable folder is not an empty folder. Restore it with a new book
        // to prove that the next scan reads the source again.
        const auto offline = root.filePath("offline");
        QVERIFY(QDir().rename(folder, offline));
        reopened.scan();
        QTRY_VERIFY(!reopened.scanning());
        QCOMPARE(reopened.index().books.value(original).percent, 37);
        QVERIFY(QDir().rename(offline, folder));
        const auto added = folder + "/another.epub";
        QVERIFY(QFile::copy(original, added));
        reopened.scan();
        QTRY_VERIFY(!reopened.scanning());
        QVERIFY(reopened.index().books.contains(added));
        QCOMPARE(reopened.index().books.value(original).percent, 37);
        QVERIFY(android::removeLibraryBook(reopened, original, root.path()));
        QVERIFY(!reopened.index().books.contains(original));
        reopened.scan();
        QTRY_VERIFY(!reopened.scanning());
        QVERIFY(reopened.index().books.contains(original));
        QFile source(original), expected(KOBALT_TEST_BOOK);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QVERIFY(expected.open(QIODevice::ReadOnly));
        QCOMPARE(source.readAll(), expected.readAll());
    }

    // A failed deletion must leave a catalogue entry the user can retry.
    void failedRemoval()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto copy = root.filePath("books/copy.epub");
        QVERIFY(QDir().mkpath(root.filePath("books")));
        QVERIFY(QFile::copy(KOBALT_TEST_BOOK, copy));
        library::Store store(root.filePath("profile"), std::make_shared<library::LocalSource>());
        QVERIFY(store.addBook(copy));
        QVERIFY(QFile::remove(copy));
        QVERIFY(QDir().mkdir(copy));
        QVERIFY(!android::removeLibraryBook(store, copy, root.path()));
        QVERIFY(store.index().books.contains(copy));
        QVERIFY(QDir().rmdir(copy));
        QVERIFY(QFile::copy(KOBALT_TEST_BOOK, copy));
        QVERIFY(android::removeLibraryBook(store, copy, root.path()));
        QVERIFY(!QFile::exists(copy));
        QVERIFY(!store.index().books.contains(copy));
        // A delayed second removal does not own an unlisted file at the same path.
        QVERIFY(QFile::copy(KOBALT_TEST_BOOK, copy));
        QVERIFY(android::removeLibraryBook(store, copy, root.path()));
        QVERIFY(QFile::exists(copy));
    }
};

QTEST_GUILESS_MAIN(LibraryTests)
#include "library.moc"
