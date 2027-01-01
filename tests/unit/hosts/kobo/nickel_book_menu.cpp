#include "tests/pewter/database_formats.h"
#include "hosts/kobo/common/book_menu.h"
#include "hosts/kobo/common/opening_screen.h"
#include "hosts/kobo/common/provider_loader.h"
#include "hosts/kobo/common/book_protection.h"
#include "hosts/kobo/common/native_cover_cache.h"
#include "hosts/kobo/common/library_catalogue.h"
#include "hosts/kobo/common/recent_volumes.h"
#include "publication/local_resources.h"
#include "support/strings.h"
#include "check.h"
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QWidgetAction>

#ifdef __APPLE__
#  define NICKEL_SYMBOL(name) asm("_" name)
#else
#  define NICKEL_SYMBOL(name) asm(name)
#endif
namespace {
QVariantMap fields;
QString identity;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
QString cloudPath;
bool cloudBook = false;
#endif
bool available = true, preferred = true, preview = false, enabled = true;
int openings = 0;

QWidget *menuItem(QMenu *menu, const QString &text, const QString &name)
{
    auto *widget = new QWidget(menu);
    widget->setObjectName(name);
    new QLabel(text, widget);
    return widget;
}

QAction *menuAction(QMenu *menu, QWidget *widget)
{
    auto *action = new QWidgetAction(menu);
    action->setDefaultWidget(widget);
    menu->addAction(action);
    return action;
}
} // namespace

QVariantMap volumeValues(const void *) NICKEL_SYMBOL("_ZNK6Volume11getDbValuesEv");

QVariantMap volumeValues(const void *)
{
    return fields;
}

bool isPreview(const void *) NICKEL_SYMBOL("_ZNK6Volume9isPreviewEv");

bool isPreview(const void *)
{
    return preview;
}
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
QString volumeId(const void *) NICKEL_SYMBOL("_ZNK7Content5getIdEv");

QString volumeId(const void *)
{
    return identity;
}
#else
QString volumeId(const void *, const QString &) NICKEL_SYMBOL("_ZNK7Content5getIdERK7QString");

QString volumeId(const void *, const QString &)
{
    return identity;
}

bool isAdobe(const void *) NICKEL_SYMBOL("_ZNK7Content10isAdobeDrmEv");

bool isAdobe(const void *)
{
    return false;
}

bool isLcp(const void *) NICKEL_SYMBOL("_ZNK7Content9isLcpEpubEv");

bool isLcp(const void *)
{
    return false;
}

bool isKoboCloud(const void *) NICKEL_SYMBOL("_ZNK6Volume11isKoboCloudEv");

bool isKoboCloud(const void *)
{
    return cloudBook;
}

QString nativeVolumePath(const void *)
        NICKEL_SYMBOL("_ZN13VolumeManager17getVolumeFilePathERK6Volume");

QString nativeVolumePath(const void *)
{
    return cloudPath;
}
#endif
static bool tolino = false;
bool isTolino(const void *) NICKEL_SYMBOL("_ZNK6Device8isTolinoEv");

bool isTolino(const void *)
{
    return tolino;
}

void *device() NICKEL_SYMBOL("_ZN6Device16getCurrentDeviceEv");

void *device()
{
    return &fields;
}

const QString &dbName(const void *) NICKEL_SYMBOL("_ZNK6Device9getDbNameEv");

const QString &dbName(const void *)
{
    static const QString name;
    return name;
}
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
QSqlDatabase connection(QString, bool)
        NICKEL_SYMBOL("_ZN15DatabaseAdapter12dbConnectionE7QStringb");

QSqlDatabase connection(QString, bool)
{
    return QSqlDatabase::database();
}
#else
QSqlDatabase connection(const QString &, bool)
        NICKEL_SYMBOL("_ZN15DatabaseAdapter12dbConnectionERK7QStringb");

QSqlDatabase connection(const QString &, bool)
{
    return QSqlDatabase::database();
}
#endif
QWidget *nativeItem(void *, QMenu *, const QString &, bool, bool, const QString &) NICKEL_SYMBOL(
        "_ZN28AbstractNickelMenuController18createMenuTextItemEP5QMenuRK7QStringbbS4_");

QWidget *nativeItem(void *, QMenu *menu, const QString &text, bool, bool, const QString &name)
{
    return menuItem(menu, text, name);
}

QAction *nativeAction(void *, QMenu *, QWidget *, bool, bool, bool)
        NICKEL_SYMBOL("_ZN22AbstractMenuController12createActionEP5QMenuP7QWidgetbbb");

QAction *nativeAction(void *, QMenu *menu, QWidget *widget, bool, bool, bool)
{
    return menuAction(menu, widget);
}
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
extern "C" void kobalt_book_menu(void *, void *, const void *, QMenu *, const QString &,
                                 const QString &, const void *);
void populate(void *, void *, const void *, QMenu *menu, const QString &, const QString &,
              const void *)
{
#else
extern "C" void kobalt_book_menu(void *, void *, const void *, QMenu *, const QString &,
                                 const QString &, bool, const void *);
void populate(void *, void *, const void *, QMenu *menu, const QString &, const QString &, bool,
              const void *)
{
#endif
    auto *read = menuAction(
            menu,
            menuItem(menu, QCoreApplication::translate("ReadBookActionProxy", "Read now"), "read"));
    read->setEnabled(enabled);
    QObject::connect(read, &QAction::triggered, menu, [] { ++openings; });
    menu->addSeparator();
    menuAction(menu, menuItem(menu, "Book details", "details"));
}

QAction *alternative(QMenu &menu)
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    kobalt_book_menu(nullptr, nullptr, &fields, &menu, {}, {}, nullptr);
#else
    kobalt_book_menu(nullptr, nullptr, &fields, &menu, {}, {}, false, nullptr);
#endif
    for (auto *action : menu.actions()) {
        auto *item = qobject_cast<QWidgetAction *>(action);
        if (item && item->defaultWidget()->objectName() == "alternativeReaderAction")
            return action;
    }
    return nullptr;
}

// A catalogue book uses Nickel's full cover for sleep and the grid image as a fallback.
static void checkLibrarySleepCover(const QTemporaryDir &directory)
{
    using kobalt::nickel::librarySleepCover;
    const auto full = directory.filePath("abc - N3_FULL.parsed");
    const auto grid = directory.filePath("abc - N3_LIBRARY_GRID.parsed");
    const QSize screen(900, 1200);
    QImage cover(1200, 1600, QImage::Format_RGB32);
    cover.fill(Qt::black);
    require(cover.scaled(150, 200).save(grid, "PNG"), "Save shelf thumbnail");
    require(librarySleepCover(full, grid, screen).size() == QSize(150, 200),
            "Keep the shelf thumbnail when no full cover is available");
    require(cover.save(full, "PNG"), "Save full cover");
    require(librarySleepCover(full, grid, screen).size() == screen,
            "Sleep used a shelf thumbnail instead of the full cover");
    require(librarySleepCover(full, {}, screen).size() == screen,
            "A full cover works without a thumbnail");
}

static void checkRecentVolumes(QSqlDatabase database, const QString &directory)
{
    using kobalt::nickel::recentVolumes;
    require(database.transaction(), "Isolate recent books");
    QStringList ids;
    for (int i = 0; i < 9; ++i) {
        const auto path = directory + QStringLiteral("/Recent %1 #?.epub").arg(i);
        ids.append("file://" + path);
        if (i != 7) {
            QFile file(path);
            require(file.open(QIODevice::WriteOnly), "Create recent book");
        }
        require(pewter::formats::addContent(
                        database,
                        { { "ContentID", ids.last() },
                          { "Title", QString::number(i) },
                          { "ImageId", "abc" },
                          { "ReadStatus", i == 6 ? 0 : 1 },
                          { "DateLastRead", QStringLiteral("2026-01-0%1").arg(i + 1) } }),
                "Add native history");
    }
    QJsonObject dismissed;
    std::atomic_bool stopped{ false };
    for (const QString &suffix : { QString(".md"), QString(".MARKDOWN"), QString(".txt.epub") }) {
        QFile local(directory + "/local-only" + suffix);
        require(local.open(QIODevice::WriteOnly), "Create local-only file");
        require(pewter::formats::addContent(database,
                                            { { "ContentID", "file://" + local.fileName() } }),
                "A stale EPUB record for another format");
    }
    const auto host = kobalt::nickel::catalogueBooks(database, directory, true, stopped);
    require(host.size() == 8, "Include unread books and skip missing files in the Library");
    for (const auto &entry : host) {
        const auto &book = entry.book;
        require(book.nativeImageId == "abc", "Keep the cover ID even without a grid image");
        require(book.nativeId == "file://" + book.key && ids.contains(book.nativeId)
                        && book.key.contains(" #?") && !entry.supported,
                "Keep Nickel's literal identity for shared books");
        require((book.opened > 0) == (book.nativeId != ids[6]),
                "An unread volume must not appear in reading history");
    }
    stopped = true;
    require(kobalt::nickel::catalogueBooks(database, directory, true, stopped).isEmpty(),
            "A cancelled catalogue scan must stop");
    QSqlQuery filter(database);
    require(filter.exec("UPDATE content SET Accessibility=6 WHERE Title='5'")
                    && filter.exec("UPDATE content SET adobe_location='fixture' WHERE Title='4'")
                    && filter.exec(
                            "INSERT INTO content_keys (volumeId,elementId) SELECT ContentID,'fixture' FROM content WHERE Title='3'"),
            "Set up unsupported history entries");
    const auto availableBooks = recentVolumes(database, ids[8], dismissed, 2);
    require(availableBooks.size() == 2 && availableBooks.first().id == ids[2]
                    && availableBooks.last().id == ids[1],
            "Unsupported entries must leave room for older readable books");
    const auto native = recentVolumes(database, ids[8], dismissed, 2, {}, true);
    require(native.size() == 2 && native.first().nativeRequest.identity == ids[3]
                    && native.first().nativeRequest.access == kobalt::BookAccess::Native
                    && native.last().nativeRequest.identity.isEmpty(),
            "Only native candidates need matching on the GUI thread");
    require(!kobalt::BookProviders::builtIn().resolve(native.first().nativeRequest),
            "The public reader must send a Kobo-protected book to Nickel");
    const auto selected = recentVolumes(database, ids[8], dismissed, 1, ids[3], true);
    require(selected.size() == 1 && selected.first().nativeRequest.identity == ids[3],
            "A locked recent book remains eligible for a Nickel handoff");
    for (int i : { 3, 4, 5 })
        require(recentVolumes(database, ids[8], dismissed, 1, ids[i]).isEmpty()
                        && !dismissed.contains(ids[i]),
                "Recheck the target without dismissing it permanently");
    require(filter.exec(
                    "UPDATE content SET Accessibility=0,adobe_location='' WHERE Title IN ('4','5')")
                    && filter.exec("DELETE FROM content_keys"),
            "Restore history");
    const auto refused = ids[5].mid(7);
    kobalt::rememberNativeBook(ids[5], refused, false);
    const auto routes = kobalt::rememberedBooks();
    const auto retry = recentVolumes(database, ids[8], dismissed, 1, {}, false, routes);
    require(retry.size() == 1 && retry.first().id == ids[4],
            "A known opening failure must leave room for an older book");
    QFile replacement(refused);
    require(replacement.open(QIODevice::WriteOnly) && replacement.write("new") == 3,
            "Replace a previously refused file");
    replacement.close();
    require(recentVolumes(database, ids[8], dismissed, 1, {}, false, routes).first().id == ids[5],
            "A replacement should be offered again");
    const auto choices = recentVolumes(database, ids[8], dismissed, 5);
    require(choices.size() == 5 && choices.first().title == "5" && choices.last().id == ids[1]
                    && choices.first().cover.endsWith("abc - N3_LIBRARY_GRID.parsed")
                    && dismissed.contains(ids[7]),
            "Use My Books dates and covers, skipping current, unread and missing books");
    require(recentVolumes(database, ids[8], dismissed, 3).size() == 3
                    && recentVolumes(database, ids[8], dismissed, 9).size() == 6,
            "The native history can fill a narrow or wide drawer");
    dismissed.insert(ids[5], choices.first().stamp);
    require(recentVolumes(database, ids[8], dismissed, 5).last().id == ids[0]
                    && recentVolumes(database, ids[8], dismissed, 1, ids[5]).isEmpty(),
            "Removal makes room for older books");
    QSqlQuery update(database);
    update.prepare("UPDATE content SET DateLastRead='2026-02-01' WHERE ContentID=?");
    update.addBindValue(ids[5]);
    require(update.exec() && recentVolumes(database, ids[8], dismissed, 5).first().id == ids[5]
                    && !dismissed.contains(ids[5]),
            "Opening in Nickel restores the book");
    require(QFile::remove(ids[5].mid(7))
                    && recentVolumes(database, ids[8], dismissed, 1, ids[5]).isEmpty()
                    && dismissed.contains(ids[5]),
            "A stale selection cannot close the current book");
    require(database.rollback(), "Roll back native history fixture");
}

static void checkOpeningScreen()
{
    using namespace kobalt;
    using renderingMode::Mode;
    const auto quick = openingScreen(Mode::Hybrid, true);
    require(quick == OpeningScreen::Splash && openingScreen(Mode::Fast, true) == quick,
            "chapter loading skips the cover");
    require(openingScreenDelay(quick, OpeningStage::Content, 215, 349) == 1
                    && openingScreenDelay(quick, OpeningStage::Text, 216, 350) == 0
                    && openingScreenDelay(quick, OpeningStage::Text, 216, 500) == 0,
            "The logo counts Nickel's time after release, including a late handoff");
    for (auto stage : { OpeningStage::Styles, OpeningStage::Pages, OpeningStage::Ready })
        require(openingScreenDelay(quick, stage, 216, 350) == 2650
                        && openingScreenDelay(quick, stage, 2900, 3000) == 0,
                "Once styling starts only the slow progress screen can appear");
    require(openingScreenDelay(quick, OpeningStage::Content, 350, 350, true) == 2650
                    && openingScreenDelay(quick, OpeningStage::Text, 2900, 3000, true) == 0,
            "A retained book skips the logo and keeps slow progress");
    const auto cover = openingScreen(Mode::Accurate, true);
    const auto hidden = openingScreen(Mode::Accurate, false);
    require(cover == OpeningScreen::Cover && hidden == OpeningScreen::Progress
                    && openingScreenDelay(cover, OpeningStage::Pages, 699, 833) == 1
                    && openingScreenDelay(hidden, OpeningStage::Pages, 700, 834) == 0,
            "Accurate keeps its original delay with and without a cover");
    require(openingProgressDelay(1000) == 2000 && openingProgressDelay(2999) == 1
                    && openingProgressDelay(3000) == 0 && openingProgressDelay(3700) == 0,
            "The progress bar waits three seconds from the tap in every mode");
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkOpeningScreen();
    require(argc == 3, "EPUB and document module fixtures");
    QTemporaryDir directory;
    require(directory.isValid(), "temporary directory");
    checkLibrarySleepCover(directory);
    const QString path = directory.path() + "/book.epub";
    require(QFile::copy(QString::fromLocal8Bit(argv[1]), path), "copy EPUB fixture");
    identity = "file://" + path;
    fields["MimeType"] = "application/epub+zip";
    // Feedback needs only in-memory metadata, before any database exists.
    require(kobalt::readerBookFormatSupported(&fields), "EPUB can show immediate feedback");
    fields["MimeType"] = "application/pdf";
    require(!kobalt::readerBookFormatSupported(&fields), "PDF keeps the native opening");
    fields["MimeType"] = "application/epub+zip";
    auto database = QSqlDatabase::addDatabase("QSQLITE");
    database.setDatabaseName(":memory:");
    require(database.open(), "metadata database");
    QSqlQuery query(database);
    // Firmware 6 has the key tables of both Kobo and Tolino books.
    require(pewter::formats::createDatabase(database, pewter::formats::Format::Firmware6),
            "Nickel database");
    checkRecentVolumes(database, directory.path());
    {
        const auto checkDocument = [&](const QString &name, const QString &mime,
                                       const QByteArray &format) {
            const auto source = directory.filePath(name);
            QFile file(source);
            require(file.open(QIODevice::WriteOnly), "Create local document");
            file.close();
            identity = "file://" + source;
            fields["MimeType"] = mime;
            const kobalt::BookProvider *provider = nullptr;
            QString resolved;
            using Route = kobalt::ReaderBookRoute;
            require(kobalt::readerBookFormatSupported(&fields)
                            && kobalt::readerBookCandidateRoute(&fields, nullptr, &resolved)
                                    == Route::Direct
                            && resolved == source
                            && kobalt::readerBookRoute(&fields, nullptr, &resolved, &provider)
                                    == Route::Direct
                            && provider && provider->id == format && resolved == source,
                    "My Books chooses the same document as the Library");
            fields["AdobeLocation"] = "protected";
            require(kobalt::readerBookRoute(&fields) == Route::Protected,
                    "Protected documents stay in Nickel");
            fields.remove("AdobeLocation");
            fields["MimeType"] = "application/pdf";
            require(!kobalt::readerBookFormatSupported(&fields), "Do not override unrelated types");
        };
        checkDocument("book.Fb2", "application/x-kobo-fb2", "fb2");
        checkDocument("book.fb2.zip", "application/x-kobo-fb2", "fb2");
        checkDocument("book.md", "text/markdown", "markdown");
        checkDocument("book.Txt", "text/plain", "txt");
        const auto original = directory.filePath("book.Txt");
        const auto converted = original + ".epub";
        require(QFile::copy(path, converted), "Copy converted book");
        identity = "file://" + converted;
        fields["MimeType"] = "application/epub+zip";
        QString resolved, catalogue;
        const kobalt::BookProvider *provider = nullptr;
        require(kobalt::readerBookRoute(&fields, &catalogue, &resolved, &provider)
                                == kobalt::ReaderBookRoute::Direct
                        && catalogue == identity && resolved == original && provider
                        && provider->id == "txt",
                "Authorize the catalogue entry but open the original TXT");
        require(QFile::remove(original)
                        && kobalt::readerBookCandidateRoute(&fields)
                                == kobalt::ReaderBookRoute::Unsupported,
                "A missing original must leave the converted EPUB with Nickel");
        identity = "file://" + path;
    }
    {
        const auto note = directory.filePath("sample.note");
        QFile text(note);
        require(text.open(QIODevice::WriteOnly) && text.write("Title") == 5, "Plain document");
        text.close();
        identity = "file://" + note;
        fields["MimeType"] = "text/x-kobalt-test";
        require(!kobalt::readerBookFormatSupported(&fields), "Unknown type stays in Nickel");
        require(QDir(directory.path()).mkdir("providers")
                        && QFile::copy(argv[2], directory.filePath("providers/document.so")),
                "Install document fixture");
        kobalt::native::ProviderLoader documents;
        documents.load(directory.path());
        require(!documents.providers().hasNativeProvider(),
                "Text converters only handle local files");
        kobalt::configureBookMenu({}, {}, documents.providers());
        const kobalt::BookProvider *provider = nullptr;
        kobalt::BookInspection inspected;
        require(kobalt::readerBookFormatSupported(&fields)
                        && kobalt::readerBookRoute(&fields, nullptr, nullptr, &provider, &inspected)
                                == kobalt::ReaderBookRoute::Direct
                        && provider && provider->id == "test.document",
                "Route a non-ZIP document to the installed provider");
        require(!provider->isLocalEpub(), "A converted document cannot be preloaded as a ZIP");
        require(provider->cacheKey() == "test.document:3",
                "The converter's optional cache version must include its provider ID");
        require(!provider->allowsDiskCache(), "A converter can opt out of disk caching");
        const auto *epub = documents.providers().resolve({ path });
        require(epub && epub->isLocalEpub() && epub->allowsDiskCache(),
                "A local EPUB can still be cached and preloaded");
        const auto *markdown = documents.providers().resolve({ "sample.md" });
        require(markdown && markdown->allowsDiskCache(),
                "Local documents use the disk cache by default");
        QString error;
        auto endpoint = provider->open({ note, identity }, &inspected, &error);
        require(endpoint && inspected.publication.names() == QStringList{ "sample.note" },
                "The provider supplies an inspected document");
        const auto factory = endpoint->resources(std::make_shared<kobalt::SourceLease>());
        require(bool(factory), "Document has an engine source");
        auto resources = factory({}, {}, {});
        char bytes[7];
        require(resources && resources->format() == kobalt::ResourceCache::Format::Markdown
                        && resources->read("sample.note", 0, bytes, 7) == 7
                        && QByteArray(bytes, 7) == "# Title",
                "The engine receives the converted bytes");
        require(text.open(QIODevice::WriteOnly) && text.write("!") == 1,
                "Oversized conversion fixture");
        text.close();
        require(!provider->open({ note, identity }, &inspected, &error),
                "Reject oversized output including later chunks");
        fields["AdobeLocation"] = "protected";
        require(kobalt::readerBookRoute(&fields) == kobalt::ReaderBookRoute::Protected,
                "Document routing keeps the host access check");
        fields.remove("AdobeLocation");
        kobalt::configureBookMenu({}, {});
        identity = "file://" + path;
        fields["MimeType"] = "application/epub+zip";
    }
    kobalt::LibraryOpening locked;
    locked.reader = kobalt::RecentReader::Nickel;
    kobalt::chooseReaderForOpening(identity, locked);
    require(!kobalt::readerChoice(&fields, true) && kobalt::readerChoice(&fields, true),
            "A locked book overrides the Kobalt default for one opening only");
    kobalt::chooseReaderForOpening(identity + ".other", locked);
    require(kobalt::readerChoice(&fields, true), "Do not divert a different book to Nickel");
    kobalt::chooseReaderForOpening(identity);
    require(kobalt::readerChoice(&fields, false) && !kobalt::readerChoice(&fields, false),
            "Switching requests Kobalt for one native opening only");
    const kobalt::LibraryOpening passage{ true, "chapter", "edition" };
    kobalt::LibraryOpening selected;
    QWidget tile;
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(), QPointF(), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QWidget prompt;
    prompt.setWindowModality(Qt::ApplicationModal);
    prompt.show();
    kobalt::chooseReaderForOpening(identity, locked);
    QApplication::sendEvent(&prompt, &press);
    prompt.hide();
    require(!kobalt::readerChoice(&fields, true), "Nickel confirmation keeps the locked choice");
    kobalt::chooseReaderForOpening(identity, locked);
    QApplication::sendEvent(&tile, &press);
    require(kobalt::readerChoice(&fields, true), "A new tap abandons an unconsumed choice");
    press.setTimestamp(42);
    QApplication::sendEvent(&tile, &press);
    QElapsedTimer highlight;
    highlight.start();
    QApplication::sendEvent(&tile, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(), QPointF(), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&tile, &release);
    QElapsedTimer released;
    released.start();
    QApplication::sendEvent(&tile, &release);
    require(kobalt::readerChoice(&fields, true, &selected) && selected.tap.press.isValid(),
            "the opening receives the start of the tap");
    require(selected.tap.release.isValid() && !(selected.tap.release < highlight)
                    && !(released < selected.tap.release),
            "Only the first release starts the logo delay");
    require(!(highlight < selected.tap.press), "a propagated press lost the original tap time");
    require(kobalt::readerChoice(&fields, true, &selected) && !selected.tap.press.isValid()
                    && !selected.tap.release.isValid(),
            "an automatic reopening cannot reuse a previous tap");
    QApplication::sendEvent(&tile, &press);
    QApplication::sendEvent(&tile, &release);
    highlight.start();
    press.setTimestamp(43);
    QApplication::sendEvent(&tile, &press);
    const auto nextTap = kobalt::takeOpeningTap();
    require(nextTap.press.isValid() && !(nextTap.press < highlight),
            "a new tap inherited the old highlight");
    require(!nextTap.release.isValid(), "A new press clears the previous release");
    QApplication::sendEvent(&tile, &press);
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(&tile, &cancel);
    QApplication::sendEvent(&tile, &release);
    const auto cancelled = kobalt::takeOpeningTap();
    require(!cancelled.press.isValid() && !cancelled.release.isValid(),
            "A release after cancellation cannot start a logo delay");
    kobalt::LibraryOpening recent;
    require(!recent.tap.press.isValid(), "a new opening has no inherited tap");
    QApplication::sendEvent(&tile, &press);
    QApplication::sendEvent(&tile, &release);
    recent.tap = kobalt::takeOpeningTap();
    require(recent.tap.press.isValid() && !kobalt::takeOpeningTap().press.isValid(),
            "a recent switch consumes the press before the save");
    kobalt::chooseReaderForOpening(identity, recent);
    require(kobalt::readerChoice(&fields, false, &selected)
                    && selected.tap.press == recent.tap.press && recent.tap.release.isValid()
                    && selected.tap.release == recent.tap.release,
            "a recent switch includes the previous book's save time");
    recent.tap.press.invalidate();
    kobalt::chooseReaderForOpening(identity, recent);
    require(kobalt::readerChoice(&fields, false, &selected) && !selected.tap.press.isValid()
                    && selected.tap.release == recent.tap.release,
            "An expired highlight cannot reset the release deadline");
    kobalt::chooseReaderForOpening(identity, passage);
    require(kobalt::readerChoice(&fields, false, &selected) && selected.fromLibrary
                    && selected.passage == passage.passage
                    && selected.fingerprint == passage.fingerprint,
            "The Library passage stays with the authorized volume");
    require(kobalt::readerChoice(&fields, true, &selected) && !selected.fromLibrary
                    && selected.passage.isEmpty(),
            "A later opening from My Books must not return to the Library");
    kobalt::chooseReaderForOpening(identity + ".other", passage);
    require(!kobalt::readerChoice(&fields, false, &selected) && !selected.fromLibrary
                    && selected.passage.isEmpty(),
            "A different book cannot inherit the requested passage");
    require(kobalt::nickel::nativeCoverPath("abc", "N3_LIBRARY_GRID")
                    == "/mnt/onboard/.kobo-images/131/103/abc - N3_LIBRARY_GRID.parsed",
            "The catalogue's image ID uses Nickel's grid cover");
    require(kobalt::nickel::nativeCoverPath({}, "N3_LIBRARY_GRID").isEmpty()
                    && kobalt::nickel::nativeCoverPath("../invalid", "N3_LIBRARY_GRID").isEmpty(),
            "No cover path for a missing or invalid image id");
    using Protection = kobalt::BookProtection;
    const auto metadata = [&] { return kobalt::bookProtection(database, identity); };
    kobalt::BookProtectionSchema scan;
    require(kobalt::bookProtection(QSqlDatabase{}, identity, scan) == Protection::Unavailable,
            "An unavailable connection must not cache an empty schema");
    require(kobalt::bookProtection(database, identity, scan) == Protection::None,
            "The scanner must retry schema discovery on an available connection");
    require(metadata() == Protection::None, "sideload without protection records");
    query.prepare("INSERT INTO tolino_contentItem (uuid, contentProtectionType) VALUES (?, ?)");
    query.addBindValue(identity);
    query.addBindValue(8);
    require(query.exec(), "DRM-free purchase metadata");
    for (const auto &sample : QList<QPair<int, Protection>>{ { 0, Protection::None },
                                                             { 8, Protection::None },
                                                             { 16, Protection::None },
                                                             { 1, Protection::Other },
                                                             { 2, Protection::Kobo },
                                                             { 4, Protection::Other },
                                                             { 3, Protection::Other },
                                                             { 18, Protection::Kobo },
                                                             { 32, Protection::Other },
                                                             { -1, Protection::Other } }) {
        query.prepare("UPDATE tolino_contentItem SET contentProtectionType=?");
        query.addBindValue(sample.first);
        require(query.exec(), "change protection metadata");
        require(kobalt::bookProtection(database, identity, scan) == sample.second,
                "A scan must recheck the book even with a known schema");
        require(metadata() == sample.second,
                "protection types distinguish encryption from watermarks");
        const auto route = kobalt::readerBookRoute(&fields);
        require(route
                        == (sample.second == Protection::None ? kobalt::ReaderBookRoute::Direct
                                                              : kobalt::ReaderBookRoute::Protected),
                "opening route rechecks protection metadata without file replacement");
        require(kobalt::readerBookCandidateRoute(&fields) == route,
                "candidate cannot bypass protection metadata");
    }
    require(query.exec("DELETE FROM tolino_contentItem"), "clear synthetic purchase");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const auto usbIdentity = identity;
    identity = "cloud-upload-id";
    cloudBook = true;
    cloudPath = directory.path() + "/" + identity;
    require(QFile::copy(path, cloudPath), "copy extensionless Kobo Cloud EPUB fixture");
    QString resolved;
    using Route = kobalt::ReaderBookRoute;
    require(kobalt::readerBookCandidateRoute(&fields, nullptr, &resolved) == Route::Direct
                    && resolved == cloudPath,
            "Kobo Cloud candidate uses the path resolved by Nickel");
    kobalt::BookInspection inspection;
    const kobalt::BookProvider *cloudProvider = nullptr;
    require(kobalt::readerBookRoute(&fields, nullptr, nullptr, &cloudProvider, &inspection)
                            == Route::Direct
                    && cloudProvider && inspection.path == cloudPath && !inspection.index.empty()
                    && cloudProvider->open({ cloudPath, identity }, &inspection, nullptr),
            "Kobo Cloud opening keeps the directory checked by the route");
    require(query.exec("INSERT INTO content_keys (volumeId, elementId) "
                       "VALUES ('cloud-upload-id', 'OEBPS/chapter1.xhtml')"),
            "Kobo Cloud protected-book fixture");
    require(kobalt::readerBookRoute(&fields) == Route::Protected,
            "Kobo Cloud does not bypass protection checks");
    require(query.exec("DELETE FROM content_keys WHERE volumeid = 'cloud-upload-id'"),
            "remove the Cloud key-presence fixture");
    cloudPath = directory.path() + "/missing.epub";
    require(kobalt::readerBookCandidateRoute(&fields) == Route::Unsupported,
            "Kobo Cloud book needs a downloaded file");
    identity = usbIdentity;
    cloudBook = false;
    require(kobalt::readerBookRoute(&fields) == Route::Direct, "sideload still uses the USB path");
#endif
    // A key record without its key value: only its presence matters.
    const QList<QPair<QString, QString>> keyRecords{
        { QStringLiteral("content_keys"),
          QStringLiteral("INSERT INTO content_keys (volumeId, elementId) VALUES (?, 'element')") },
        { QStringLiteral("tolino_drmKeysKobo"),
          QStringLiteral(
                  "INSERT INTO tolino_drmKeysKobo (uuid, key, value) VALUES (?, 'key', '')") }
    };
    for (const auto &[table, insert] : keyRecords) {
        query.prepare(insert);
        query.addBindValue(identity);
        require(query.exec(), "matching key-presence record");
        require(metadata() == Protection::Kobo, "key presence is sufficient without reading keys");
        require(kobalt::readerBookRoute(&fields) == kobalt::ReaderBookRoute::Protected,
                "keys keep OSS books native");
        require(kobalt::matchesRecentBook(&fields, identity, kobalt::RecentReader::Nickel),
                "A purchase without a provider can open in Nickel");
        fields["AdobeLocation"] = "protected";
        require(!kobalt::matchesRecentBook(&fields, identity, kobalt::RecentReader::Nickel),
                "A different protection type cannot reuse a purchase selection");
        fields.remove("AdobeLocation");
        bool ready = true;
        int matches = 0;
        kobalt::BookProviders providers;
        require(providers.add({ "test.native", kobalt::BookAccess::Native,
                                [&](const auto &request) {
                                    ++matches;
                                    return ready && request.path == path
                                            && request.identity == identity
                                            && request.mediaType
                                            == fields.value("MimeType").toString()
                                            && !request.volume && !request.openingContext;
                                },
                                [](const auto &, auto *, auto *) { return nullptr; } }),
                "registered native provider");
        kobalt::configureBookMenu({}, {}, providers);
        const kobalt::BookProvider *selected = nullptr;
        require(kobalt::readerBookCandidateRoute(&fields) == Route::Direct
                        && kobalt::readerBookRoute(&fields, nullptr, nullptr, &selected)
                                == Route::Direct
                        && selected && selected->id == "test.native",
                "available provider selected for this opening");
        require(matches == 2, "candidate and final route each ask once");
        tolino = true;
        require(kobalt::readerBookRoute(&fields, nullptr, nullptr, &selected) == Route::Protected
                        && !selected && matches == 2,
                "host rejects before asking a provider");
        tolino = false;
        ready = false;
        require(kobalt::readerBookRoute(&fields) == Route::Protected, "unavailable provider");
        ready = true;
        require(query.exec("DELETE FROM " + table), "remove synthetic key record");
        require(kobalt::readerBookRoute(&fields, nullptr, nullptr, &selected) == Route::Direct
                        && selected && selected->id == "epub" && matches == 3,
                "plain EPUB keeps the built-in source without a native match");
        kobalt::configureBookMenu({}, {});
    }
    require(query.exec("DROP TABLE tolino_drmKeysKobo"), "optional older schema");
    require(metadata() == Protection::None, "older firmware without Tolino tables remains usable");
    require(query.exec(
                    "ALTER TABLE tolino_contentItem RENAME COLUMN contentProtectionType TO unsupported"),
            "incompatible metadata schema");
    require(metadata() == Protection::Unavailable, "query errors cannot admit a protected book");
    require(kobalt::readerBookRoute(&fields) == kobalt::ReaderBookRoute::Unsupported,
            "metadata failure retains built-in reader");
    require(query.exec("DROP TABLE tolino_contentItem"), "restore older schema");
    kobalt::nativeBookMenu = populate;
    kobalt::configureBookMenu([] { return available; }, [] { return preferred; });
    {
        QMenu menu;
        auto *action = alternative(menu);
        require(action, "unprotected EPUB must offer Nickel when Kobalt is preferred");
        auto *item = static_cast<QWidgetAction *>(action)->defaultWidget();
        require(item->findChild<QLabel *>()->text()
                        == kobalt::strings::get("native_ui.read_with_nickel"),
                "Nickel action label");
        require(menu.actions().indexOf(action) == 2 && menu.actions()[1]->isSeparator(),
                "alternate follows Read now");
        action->trigger();
        require(openings == 1 && !kobalt::readerChoice(&fields, true),
                "Nickel choice uses the native opening once");
        require(kobalt::readerChoice(&fields, true), "choice must not change the default reader");
    }
    fields["AdobeLocation"] = "protected";
    {
        QMenu menu;
        require(alternative(menu), "protected EPUB must still offer Open in Nickel");
    }
    fields.remove("AdobeLocation");
    kobalt::rememberNativeBook(identity, path, false);
    {
        QMenu menu;
        require(alternative(menu), "remembered fallback must still offer Open in Nickel");
    }
    preferred = false;
    {
        QMenu menu;
        require(!alternative(menu),
                "remembered fallback must not offer unreadable content to Kobalt");
    }
    const QString other = directory.path() + "/other.epub";
    require(QFile::copy(path, other), "copy second EPUB");
    identity = "file://" + other;
    {
        QMenu menu;
        require(alternative(menu), "direct EPUB may offer Kobalt when Nickel is preferred");
    }
    fields["AdobeLocation"] = "protected";
    {
        QMenu menu;
        require(!alternative(menu), "protected EPUB must not bypass Kobalt eligibility");
    }
    preferred = true;
    preview = true;
    {
        QMenu menu;
        require(!alternative(menu), "preview must not offer an alternate reader");
    }
    preview = false;
    fields["MimeType"] = "application/pdf";
    {
        QMenu menu;
        require(!alternative(menu), "unsupported format must retain its native menu");
    }
    fields["MimeType"] = "application/epub+zip";
    available = false;
    {
        QMenu menu;
        require(!alternative(menu), "disabled integration must retain its native menu");
    }
    available = true;
    enabled = false;
    {
        QMenu menu;
        require(!alternative(menu), "disabled native Read now must not be bypassed");
    }
}
