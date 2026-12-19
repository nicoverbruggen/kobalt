#include "hosts/kobo/common/provider_loader.h"
#include "check.h"
#include "zip_fixture.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

// Exercise registration, compatibility checks and removal with real shared libraries.
int main(int argc, char **argv)
{
    using namespace kobalt::native;
    const int builtIns = kobalt::BookProviders::builtIn().count();
    QCoreApplication app(argc, argv);
    require(argc == 3, "two module fixtures");
    QTemporaryDir config;
    require(config.isValid(), "temporary root");
    const QDir root(config.filePath("providers"));
    const auto path = root.filePath("example.so");
    kobalt::BookRequest request{ root.filePath("book.epub"), "fixture", "application/epub+zip",
                                 kobalt::BookAccess::Native, &app };
    const auto selected = [&](const ProviderLoader &loader) {
        return loader.providers().resolve(request);
    };
    require(QFile::copy(argv[1], config.filePath("outside.so")), "module outside providers");
    ProviderLoader empty;
    empty.load(config.path());
    require(empty.providers().additionalIds().isEmpty(), "omit built-in providers from About");
    require(empty.providers().count() == builtIns && !selected(empty), "absent directory");
    require(root.mkpath("."), "create providers directory");
    require(QFile::copy(argv[1], path), "copy module");
    require(QFile::copy(argv[2], root.filePath("unrelated.so")), "copy unrelated library");
    QFile malformed(root.filePath("broken.so"));
    require(malformed.open(QIODevice::WriteOnly) && malformed.write("broken") == 6,
            "broken module");
    malformed.close();
    qputenv("KOBALT_TEST_PROVIDER", "1");
    for (const auto *mode : { "missing", "qt", "id", "partial", "reject" }) {
        qputenv("KOBALT_TEST_MODE", mode);
        ProviderLoader invalid;
        invalid.load(config.path());
        require(invalid.providers().count() == builtIns && !selected(invalid),
                "invalid registration");
    }
    qunsetenv("KOBALT_TEST_MODE");
    qunsetenv("KOBALT_TEST_PROVIDER");
    ProviderLoader unavailable;
    unavailable.load(config.path());
    require(unavailable.providers().count() == builtIns + 1 && !selected(unavailable),
            "unavailable provider");
    qputenv("KOBALT_TEST_PROVIDER", "1");
    require(selected(unavailable), "provider availability is checked for each request");
    request.identity = "other";
    require(!selected(unavailable), "the provider can decline a specific book");
    request.identity = "fixture";
    request.mediaType = "application/pdf";
    require(!selected(unavailable), "the provider sees the media type");
    request.mediaType = "application/epub+zip";
    // An older provider that only reports availability can still take a
    // request declined by the first provider.
    require(unavailable.add([](const KobaltBookHost *host) -> const KobaltBookProvider * {
        static const KobaltBookProvider legacy{ "test.legacy", host->qtMajor, [] { return 1; },
                                                [](const KobaltBookRequest *, KobaltBookSource *) {
                                                    return 0;
                                                } };
        return &legacy;
    }),
            "register provider without a matcher");
    const QStringList ids{ "test.legacy", "test.reader" };
    require(unavailable.providers().additionalIds() == ids,
            "About lists registered IDs in alphabetical order");
    require(selected(unavailable) && selected(unavailable)->id == "test.reader",
            "first matching provider wins");
    request.path = root.filePath("other.epub");
    require(selected(unavailable) && selected(unavailable)->id == "test.legacy",
            "a declined book goes to the next provider");
    request.path = root.filePath("book.epub");
    const auto second = root.filePath("duplicate.so");
    require(QFile::copy(path, second), "duplicate ID");
    ProviderLoader duplicate;
    duplicate.load(config.path());
    require(duplicate.providers().additionalIds() == QStringList{ "test.reader" }
                    && selected(duplicate),
            "one registration per ID");
    require(QFile::remove(second), "remove duplicate");
    const auto folder = root.filePath("example");
    const auto module = folder + QStringLiteral("/qt%1.so").arg(QT_VERSION >> 16);
    const auto other = folder + QStringLiteral("/qt%1.so").arg((QT_VERSION >> 16) == 6 ? 5 : 6);
    require(QDir().mkdir(folder) && QFile::rename(path, other), "only a different ABI installed");
    ProviderLoader wrong;
    wrong.load(config.path());
    require(wrong.providers().count() == builtIns, "never try another firmware's module");
    require(QFile::copy(argv[1], module), "matching ABI installed");
    ProviderLoader universal;
    universal.load(config.path());
    require(universal.providers().count() == builtIns + 1 && selected(universal),
            "matching module in folder");
    require(QDir().rename(folder, folder + ".disabled"), "disable folder");
    ProviderLoader disabledFolder;
    disabledFolder.load(config.path());
    require(disabledFolder.providers().additionalIds().isEmpty(),
            "disabled folder skipped on restart");
    require(QDir().rename(folder + ".disabled", folder) && QFile::rename(module, path)
                    && QFile::remove(other) && QDir().rmdir(folder),
            "restore loose module");
    ProviderLoader installed;
    installed.load(config.path());
    const auto *source = selected(installed);
    require(source && source->id == "test.reader", "registered provider");
    const auto *plain = installed.providers().resolve({ request.path });
    require(plain && plain->id == "epub", "ordinary files keep the built-in provider");
    require(!installed.providers().resolve({ "unsupported.xyz" }), "unsupported file");
    const auto disabled = path + ".disabled";
    require(QFile::rename(path, disabled), "disable module");
    ProviderLoader restarted;
    restarted.load(config.path());
    require(restarted.providers().count() == builtIns && !selected(restarted),
            "disabled module skipped on restart");
    require(QFile::remove(disabled), "delete module");
    ProviderLoader removed;
    removed.load(config.path());
    require(removed.providers().count() == builtIns && !selected(removed),
            "removed module skipped on restart");
    QFile input(request.path);
    const auto zip = kobalt::test::zipFixture::zip({ { "title", "book" } });
    require(input.open(QIODevice::WriteOnly) && input.write(zip) == zip.size(), "book fixture");
    input.close();
    QString error;
    request.identity = "rejected";
    require(!source->open(request, nullptr, &error) && !error.isEmpty(),
            "a rejected opening has no endpoint");
    request.identity = "fixture";
    auto book = source->open(request, nullptr, &error);
    require(book && book->active() && book->port() == 1234, "active mapping survives USB removal");
}
