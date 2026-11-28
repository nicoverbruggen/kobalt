// Opens profiles that released betas saved on a Kobo with the current storage
// code. Each fixture in tests/fixtures/profiles is the .adds/kobalt profile of
// one official release after reading the test book; profiles.json records what
// that release saved. kobo.profile-migration checks that the Kobo bootstrap
// copies these files unchanged into userdata/.
#include "publication/publication.h"
#include "storage/bookmark_store.h"
#include "storage/highlight_store.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QVariant>

using namespace kobalt;

namespace {
QString release;

void require(bool condition, const char *message)
{
    if (!condition)
        qFatal("%s: %s", qPrintable(release), message);
}

void copyTree(const QString &from, const QString &to)
{
    QDirIterator files(from, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                       QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const auto source = files.next();
        const auto target = to + source.mid(from.size());
        require(QDir().mkpath(QFileInfo(target).absolutePath()) && QFile::copy(source, target),
                "Copy fixture");
    }
}

int databaseVersion(const QString &profile)
{
    int version = -1;
    storage::profileTransaction(profile, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        if (!query.exec("PRAGMA user_version") || !query.next())
            return false;
        version = query.value(0).toInt();
        return true;
    });
    return version;
}

void openProfile(const QJsonObject &expected, int schema, const QString &identity,
                 const QByteArray &fingerprint, const QString &title, const QString &fixtures)
{
    QTemporaryDir directory;
    require(directory.isValid(), "Temporary profile");
    copyTree(fixtures + "/profiles/" + release, directory.path());
    // The Kobo migration renames the settings file; every other file keeps its name.
    if (QFile::exists(directory.filePath("reader-settings.json")))
        require(QFile::rename(directory.filePath("reader-settings.json"),
                              directory.filePath("settings.json")),
                "Rename settings");
    storage::Paths paths{ directory.path() };
    paths.preferencesFile = QStringLiteral("settings.json");

    storage::ProfileRecovery recovery;
    require(storage::prepareProfile(paths, &recovery), "Profile preparation failed");
    require(!recovery.recovered() && !recovery.storageFailed,
            "Profile preparation reset saved data");
    require(storage::readPreferences(paths.preferences()).status == storage::ReadStatus::Ok,
            "Settings unreadable");
    require(databaseVersion(paths.directory) == schema, "Database is not at the current schema");

    const auto state = storage::readBookState(paths, identity);
    require(state.status == storage::ReadStatus::Ok, "Book state unreadable");
    require(state.object.value("position").toString() == expected.value("position").toString(),
            "Reading position changed");
    require(state.object.value("font_pixels").toInt() == expected.value("font_pixels").toInt(),
            "Text size changed");

    BookmarkStore bookmarks(paths.annotations(), identity, fingerprint, title, paths.database());
    require(bookmarks.load(), "Bookmarks unreadable");
    QJsonArray marks;
    for (const auto &mark : bookmarks.bookmarks())
        marks.append(mark.position);
    require(marks == expected.value("bookmarks").toArray(), "Bookmarks changed");

    HighlightStore highlights(paths.annotations(), identity, fingerprint, title, paths.database());
    require(highlights.load(), "Highlights unreadable");
    QJsonArray passages;
    for (const auto &highlight : highlights.highlights())
        passages.append(highlight.text);
    require(passages == expected.value("highlights").toArray(), "Highlights changed");

    // A second preparation, as on the next book, changes nothing.
    require(storage::prepareProfile(paths, &recovery) && !recovery.recovered(),
            "Repeated profile preparation");
    require(storage::readBookState(paths, identity).object == state.object && bookmarks.load()
                    && bookmarks.bookmarks().size() == marks.size() && highlights.load()
                    && highlights.highlights().size() == passages.size(),
            "Repeated preparation changed saved data");
    storage::closeProfile();
}
} // namespace

int main(int argc, char **argv)
{
    if (argc == 2)
        qputenv("TMPDIR", QByteArray(argv[1]));
    QCoreApplication app(argc, argv);
    const QString fixtures = QStringLiteral(KOBALT_TEST_FIXTURES);
    const auto manifest = storage::readJsonFile(fixtures + "/profiles/profiles.json", 1024 * 1024);
    release = QStringLiteral("profiles.json");
    require(manifest.status == storage::ReadStatus::Ok, "Read the fixture manifest");

    QFile book(fixtures + '/' + manifest.object.value("book").toString());
    require(book.open(QIODevice::ReadOnly), "Open the test book");
    Publication publication;
    QString error;
    require(publication.inspect(book, &error), "Inspect the test book");
    const auto identity = manifest.object.value("identity").toString();
    const auto title = manifest.object.value("title").toString();

    const auto profiles = manifest.object.value("profiles").toArray();
    require(!profiles.isEmpty(), "No profiles");
    // Every fixture folder needs expected values, and every entry needs its folder.
    QStringList listed;
    for (const auto &value : profiles)
        listed.append(value.toObject().value("release").toString());
    auto folders = QDir(fixtures + "/profiles").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    listed.sort();
    folders.sort();
    require(listed == folders, "profiles.json and the fixture folders differ");
    for (const auto &value : profiles) {
        const auto expected = value.toObject();
        release = expected.value("release").toString();
        openProfile(expected, manifest.object.value("schema_version").toInt(), identity,
                    publication.fingerprint(), title, fixtures);
    }
    return 0;
}
