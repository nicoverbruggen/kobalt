#include "suite.h"

#include "fixture.h"
#include "support/screenshot_gallery.h"
#include "support/screenshot_runner.h"
#include "build_info.h"

using namespace desktop_tests;

// The screens of the light gallery. It runs primaryViews only, so this list
// changes with that case.
const QSet<QString> primaryScreens{ "navigate",
                                    "library-home",
                                    "reading",
                                    "menu",
                                    "chapters",
                                    "stats",
                                    "text",
                                    "fonts",
                                    "layout",
                                    "margin-preview-horizontal",
                                    "margin-preview-vertical",
                                    "settings",
                                    "bookmarks",
                                    "search-empty",
                                    "search-options",
                                    "search-previous",
                                    "search",
                                    "search-match",
                                    "search-return-menu",
                                    "search-restored",
                                    "annotation-actions",
                                    "menu-return-pressed" };

#include "desktop_perf.h"

// The test inspects saved data between events; the reader's own work runs
// inside event delivery, where the main-thread guard checks it. The test
// runner calls checkEventsOnly(true) where the test body starts.
class GuardedApplication final : public QApplication
{
public:
    using QApplication::QApplication;

    bool notify(QObject *object, QEvent *event) override
    {
        mainthread::EventDelivery delivery;
        return QApplication::notify(object, event);
    }
};

int main(int argc, char **argv)
{
    // --watch is the one visible mode, for a person who asked to watch the
    // performance scenarios. Every other mode stays headless.
    const bool watching = argc == 2 && qstrcmp(argv[1], "--watch") == 0;
    if (!watching)
        qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    QString perfCpus;
    if (argc == 3 && qstrcmp(argv[1], "--perf") == 0) {
#ifdef Q_OS_LINUX
        QProcess pin;
        pin.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        pin.start(QStringLiteral("sh"),
                  { QStringLiteral(KOBALT_SOURCE_ROOT "/tools/eval/perf-cpus.sh"),
                    QStringLiteral("--pin-parent") });
        if (!pin.waitForFinished() || pin.exitStatus() != QProcess::NormalExit || pin.exitCode())
            return 2;
        perfCpus = QString::fromLatin1(pin.readAllStandardOutput()).trimmed();
        if (perfCpus.isEmpty())
            return 2;
#else
        if (!qEnvironmentVariableIsEmpty("KOBALT_PERF_CPUS")) {
            qCritical() << "Exact benchmark CPU selection requires Linux";
            return 2;
        }
#endif
    }
    FontCopies fontCopies;
    copies = &fontCopies;
    GuardedApplication app(argc, argv);
    setDiagnosticSystem(platform::processDiagnosticSystem());
    if (QGuiApplication::platformName() != "minimal" && !watching) {
        qCritical() << "This executable only runs headlessly.";
        return 2;
    }
    app.setApplicationName("Kobalt headless tests");
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
    if (app.arguments().value(1) == "--gallery") {
        if (app.arguments().size() != 3 || !QDir::isAbsolutePath(app.arguments().at(2))) {
            qCritical() << "Usage: kobalt-desktop-tests --gallery ABSOLUTE_DIRECTORY";
            return 2;
        }
        const auto directory = QDir::cleanPath(app.arguments().at(2));
        QFile record(directory + "/manifest.json");
        if (!record.open(QIODevice::ReadOnly))
            return 2;
        const auto manifest = QJsonDocument::fromJson(record.readAll()).object();
        if (manifest["generator"] != "kobalt-desktop" || manifest["images"].toArray().isEmpty())
            return 2;
        const auto html =
                test::screenshotGallery(directory, manifest["images"].toArray(), manifest);
        QSaveFile page(directory + "/index.html");
        if (html.isEmpty() || !page.open(QIODevice::WriteOnly) || page.write(html) != html.size()
            || !page.commit())
            return 2;
        qInfo().noquote() << "Updated gallery from existing captures:" << directory;
        return 0;
    }
    QTemporaryDir fixtureDirectory(QDir::tempPath() + "/kobalt-book-XXXXXX");
    // Check the staged test bundle once. Keep the usual checks for interactive
    // and performance runs.
    const auto verification = watching || app.arguments().value(1) == "--perf"
            ? AssetBundle::Verification::OnDemand
            : AssetBundle::Verification::UntilInvalidated;
    AssetBundle bundle(QStringLiteral(KOBALT_TEST_ASSETS), QStringLiteral(KOBALT_VERSION),
                       verification);
    assets = &bundle;
    if (!fixtureDirectory.isValid() || !bundle.available()
        || !ui::initializeInterfaceFonts(bundle)) {
        qCritical() << "Cannot prepare the test book or runtime assets.";
        return 2;
    }
    readingPpi.store(300);
    ui::setDensity(300);
    app.setFont(ui::interfaceFont());
    auto arguments = app.arguments();
    if (watching) {
        QTimer::singleShot(0, &app, [&] { app.exit(perf::watch()); });
        return app.exec();
    }
    if (arguments.value(1) == "--perf") {
        if (arguments.size() != 3 || !QDir::isAbsolutePath(arguments.at(2))) {
            qCritical() << "Usage: kobalt-desktop-tests --perf ABSOLUTE_FILE";
            return 2;
        }
        // The event loop's end stops the engine worker before the process exits.
        QTimer::singleShot(0, &app, [&] { app.exit(perf::run(arguments.at(2), perfCpus)); });
        return app.exec();
    }
    if (arguments.size() == 3 && arguments.at(1) == "--regression") {
        // Share the offline EPUB fixture with the restored individual checks.
        const auto name = QFileInfo(arguments.at(2)).fileName();
        const bool lookup = name == "kobalt-search-tests" || name == "kobalt-word-selection-tests";
        const bool links = name == "kobalt-links-tests";
        QMap<QString, test::BookFiles> engineBooks;
        QStringList inputs{ fixtureDirectory.path() + "/text.epub" };
        if (name == "kobalt-document-cache-tests") {
            engineBooks = { { "text.epub", test::engineBook() } };
        } else if (name == "kobalt-reader-tests") {
            engineBooks = { { "text.epub", test::engineBook() },
                            { "color.epub", test::engineBook(true) } };
            inputs.append(fixtureDirectory.path() + "/color.epub");
        } else if (name == "kobalt-local-reader-tests") {
            engineBooks = { { "text.epub", test::engineBook(false, 2, 300) },
                            { "color.epub", test::engineBook(true) } };
            // An unused, empty member comes before the first readable chapter.
            engineBooks["text.epub"].insert("000-empty.xhtml", {});
            inputs.append(fixtureDirectory.path() + "/color.epub");
        } else if (name == "kobalt-document-word-count-tests") {
            engineBooks = { { "text.epub", test::wordCountBook() },
                            { "word-count-many.epub", test::wordCountBook(1500) } };
            inputs.append(fixtureDirectory.path() + "/word-count-many.epub");
        } else if (name == "kobalt-publisher-markup-tests") {
            QFile font(bundle.file("fonts/IBMPlexSans-Regular.ttf"));
            if (!font.open(QIODevice::ReadOnly))
                return 2;
            engineBooks = test::publisherBooks(font.readAll());
            inputs = { fixtureDirectory.path() + "/publisher.epub",
                       fixtureDirectory.path() + "/publisher-de.epub",
                       fixtureDirectory.path() + "/publisher-ru.epub" };
        } else if (!(lookup || links ? writeBook(fixtureDirectory.path(), "text.epub",
                                                 links ? test::linkBook() : test::lookupBook())
                                     : createBook(fixtureDirectory.path()))) {
            return 2;
        }
        for (auto it = engineBooks.cbegin(); it != engineBooks.cend(); ++it)
            if (it.value().isEmpty() || !writeBook(fixtureDirectory.path(), it.key(), it.value()))
                return 2;
        if (name == "kobalt-reading-book-tests"
            && !createBook(fixtureDirectory.path(), "boundary-anchors.epub"))
            return 2;
        QProcess child;
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        if (QFileInfo(arguments.at(2)).fileName() == "kobalt-reader-session-tests") {
            for (const auto *name : { "formatting-unsupported-writing.epub", "later-images.epub",
                                      "publisher-non-linear.epub" })
                if (!createBook(fixtureDirectory.path(), name))
                    return 2;
            for (const int before : { 3, 4 }) {
                auto files = columnPairsBook(before);
                // The preceding chapter is a placeholder in chapter mode.
                // Its class hides only the eighth column in the whole book.
                for (const auto *name : { "first.xhtml", "second.xhtml" })
                    files[name].replace("<html ", "<html class='chapter' ");
                files["second.xhtml"].replace("'>Second 7.", "' class='optional'>Second 7.");
                files["second.xhtml"].replace(
                        "</head>",
                        "<style>.chapter + .chapter .optional {display:none}</style></head>");
                if (!writeBook(fixtureDirectory.path(), QString("column-pairs-%1.epub").arg(before),
                               files))
                    return 2;
            }
            inputs.append(fixtureDirectory.path() + "/publisher-non-linear.epub");
        }
        child.start(arguments.at(2), inputs);
        if (!child.waitForFinished(90000)) {
            const auto error = child.errorString();
            child.kill();
            child.waitForFinished();
            qCritical() << "Regression process did not finish:" << error;
            return 2;
        }
        return child.exitStatus() == QProcess::NormalExit ? child.exitCode() : 2;
    }
    const bool worker = arguments.size() >= 4 && arguments.at(1) == "--screenshot-worker";
    const bool lightTests = arguments.size() == 2 && arguments.at(1) == "--light-tests";
    const bool screenTests = arguments.size() >= 2 && arguments.at(1) == "--screen-tests";
    const bool lightGallery = arguments.size() == 4 && arguments.at(3) == "--light";
    const bool screenshots = arguments.size() >= 2 && arguments.at(1) == "--screenshots";
    // KOBALT_GALLERY_HOSTILE=1 captures the gallery under a host that behaves
    // like Nickel; see hostile_host.h. Kobo's Large Print hold is linked in for
    // that host. Other runs remove it from Kobalt roots, as the desktop app has
    // none.
    const auto hostileSetting = qEnvironmentVariable("KOBALT_GALLERY_HOSTILE");
    const bool hostile = !hostileSetting.isEmpty();
    if (hostile && (hostileSetting != "1" || !(worker || screenshots) || lightGallery)) {
        qCritical()
                << "KOBALT_GALLERY_HOSTILE=1 applies to the full, case and scene galleries only";
        return 2;
    }
    if (!hostile)
        ui::setStyleRootHook(nullptr);
    QString output;
    QElapsedTimer galleryTimer;
    galleryTimer.start();
    std::unique_ptr<QTemporaryDir> staging;
    // KOBALT_GALLERY_SCENE names gallery cards, separated by commas. The last
    // full gallery's manifest tells which cases capture them.
    const bool caseGallery = !qEnvironmentVariableIsEmpty("KOBALT_GALLERY_CASE");
    const auto selectedScenes =
            qEnvironmentVariable("KOBALT_GALLERY_SCENE").split(',', Qt::SkipEmptyParts);
    QMap<QString, QStringList> selection;
    if (screenshots) {
        if ((arguments.size() != 3 && !lightGallery) || !QDir::isAbsolutePath(arguments.at(2))) {
            qCritical() << "Usage: kobalt-desktop-tests --screenshots ABSOLUTE_DIRECTORY [--light]";
            return 2;
        }
        output = QDir::cleanPath(arguments.at(2));
        if (!selectedScenes.isEmpty()) {
            if (lightGallery) {
                qCritical() << "KOBALT_GALLERY_SCENE selects scenes from the full gallery";
                return 2;
            }
            QFile index(output + "/manifest.json");
            const auto images = index.open(QIODevice::ReadOnly)
                    ? QJsonDocument::fromJson(index.readAll()).object().value("images").toArray()
                    : QJsonArray{};
            QSet<QString> found;
            for (const auto &value : images) {
                const auto image = value.toObject();
                if (!selectedScenes.contains(image["screen"].toString()))
                    continue;
                if (image["case"].toString().isEmpty()) {
                    qCritical().noquote()
                            << "The full gallery in" << output
                            << "has no case index. Run it once without KOBALT_GALLERY_SCENE.";
                    return 2;
                }
                auto &screens = selection[image["case"].toString()];
                const auto screen = "@" + image["screen"].toString();
                if (!screens.contains(screen))
                    screens.append(screen);
                found.insert(image["screen"].toString());
            }
            for (const auto &scene : selectedScenes) {
                if (!found.contains(scene)) {
                    qCritical().noquote()
                            << "No gallery scene" << scene << "in" << output + "/manifest.json";
                    return 2;
                }
            }
            output += "-scenes";
        }
        if (caseGallery)
            output += "-cases";
        if (hostile)
            output += "-hostile";
        if (QFileInfo::exists(output)) {
            QFile previous(output + "/manifest.json");
            if (!previous.open(QIODevice::ReadOnly)
                || QJsonDocument::fromJson(previous.readAll()).object().value("generator")
                        != "kobalt-desktop") {
                qCritical()
                        << "Refusing to replace a directory not created by this screenshot generator:"
                        << output;
                return 2;
            }
        }
        const auto parent = QFileInfo(output).absolutePath();
        if (!QDir().mkpath(parent)) {
            return 2;
        }
        // The CMake parent owns TMPDIR and can clean captures after a timeout.
        staging = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/kobalt-captures-XXXXXX");
        captureDirectory = staging->path() + "/images";
        if (!staging->isValid() || !QDir().mkpath(captureDirectory)) {
            return 2;
        }
        arguments = { arguments.first() };
    }
    DesktopTests tests;
    ScreenshotTests screens;
    if (worker) {
        const auto selectors = arguments.mid(3);
        captureDirectory = arguments.at(2);
        captureOnly = qEnvironmentVariable("KOBALT_GALLERY_CAPTURE").split(',', Qt::SkipEmptyParts);
        // A blinking cursor could be drawn or not. A zero flash time keeps it drawn.
        QGuiApplication::styleHints()->setCursorFlashTime(0);
        if (hostile)
            test::installHostileHost(app);
        if (!QDir::isAbsolutePath(captureDirectory) || !QDir().mkpath(captureDirectory)
            || QFileInfo::exists(captureDirectory + "/part.json"))
            return 2;
        QTimer::singleShot(0, &app, [&] {
            mainthread::checkEventsOnly(true);
            app.exit(QTest::qExec(&screens, QStringList{ arguments.first() } + selectors));
        });
        const int result = app.exec();
        if (result || selectors == QStringList{ "-datatags" })
            return result;
        return writeCaptureRecord() ? 0 : 2;
    }
    if (screenshots) {
        if (!test::screenshotJobs(QCoreApplication::applicationFilePath(), staging->path(),
                                  captureDirectory, lightGallery, captures, selection))
            return 2;
    } else {
        if (lightTests)
            arguments = { arguments.first(), "primaryViews" };
        else if (screenTests)
            arguments.removeAt(1);
        QTimer::singleShot(0, &app, [&] {
            mainthread::checkEventsOnly(true);
            app.exit(QTest::qExec((lightTests || screenTests) ? static_cast<QObject *>(&screens)
                                                              : &tests,
                                  arguments));
        });
        return app.exec();
    }
    QFile fixture(book);
    if (!caseGallery) {
        // The expected captures follow from the declared screens, viewports
        // and themes. A case run checks only the screens it captured, when
        // the gallery page is generated.
        QSet<QString> expected(selectedScenes.cbegin(), selectedScenes.cend());
        if (lightGallery) {
            expected = primaryScreens;
        } else if (selection.isEmpty()) {
            QFile catalog(QStringLiteral(KOBALT_TEST_CORPUS) + "/screenshot-catalog.json");
            if (!catalog.open(QIODevice::ReadOnly))
                return 2;
            expected = test::galleryScreens(QJsonDocument::fromJson(catalog.readAll()).array());
        }
        const auto problems = test::screenshotCoverage(captures, expected);
        for (const auto &problem : problems)
            qCritical().noquote() << problem;
        if (!problems.isEmpty()) {
            qCritical() << "The gallery is incomplete:" << problems.size() << "problems";
            return 2;
        }
    }
    if (!fixture.open(QIODevice::ReadOnly))
        return 2;
    const QJsonObject manifest{
        { "schema", 1 },
        { "generator", "kobalt-desktop" },
        { "qt", qVersion() },
        { "version", KOBALT_VERSION },
        { "commit", kobaltCommit },
        { "modified", bool(KOBALT_COMMIT_MODIFIED) },
        { "book", "Trevelyan's Type Tester v1.2 with chapter-heading CSS fix" },
        { "book_file", QFileInfo(book).fileName() },
        { "book_sha256",
          QString::fromLatin1(
                  QCryptographicHash::hash(fixture.readAll(), QCryptographicHash::Sha256)
                          .toHex()) },
        { "suite",
          caseGallery                    ? "cases"
                  : !selection.isEmpty() ? "scenes"
                  : lightGallery         ? "light"
                                         : "full" },
        { "images", captures }
    };
    QSaveFile record(captureDirectory + "/manifest.json");
    const auto json = QJsonDocument(manifest).toJson();
    if (!record.open(QIODevice::WriteOnly) || record.write(json) != json.size()
        || !record.commit()) {
        return 2;
    }
    const auto html = test::screenshotGallery(captureDirectory, captures, manifest);
    if (html.isEmpty())
        return 2;
    QSaveFile index(captureDirectory + "/index.html");
    if (!index.open(QIODevice::WriteOnly) || index.write(html) != html.size() || !index.commit()) {
        return 2;
    }
    // Keep the last complete set outside TMPDIR until replacement succeeds.
    const auto previous = QFileInfo(output).absolutePath() + '/'
            + QFileInfo(staging->path()).fileName() + "-previous";
    const bool existing = QFileInfo::exists(output);
    if (existing && !QDir().rename(output, previous)) {
        return 2;
    }
    if (!QDir().rename(captureDirectory, output)) {
        if (existing && !QDir().rename(previous, output)) {
            qCritical() << "Previous screenshots retained at" << previous;
        }
        return 2;
    }
    if (existing && !QDir(previous).removeRecursively())
        qWarning() << "Cannot remove superseded screenshots:" << previous;
    qInfo().noquote() << "Saved" << captures.size() << "screenshots and manifest.json to" << output
                      << "in" << galleryTimer.elapsed() / 1000.0 << "seconds";
    if (hostile) {
        // A hostile capture must equal the normal capture of the same tree.
        output.chop(QStringLiteral("-hostile").size());
        const auto problems = test::hostileDifferences(output, output + "-hostile", captures);
        for (const auto &problem : problems)
            qCritical().noquote() << problem;
        if (!problems.isEmpty()) {
            qCritical().noquote() << problems.size() << "hostile captures differ from" << output
                                  << "- see" << output + "-hostile/differences";
            return 1;
        }
        qInfo().noquote() << "Every hostile capture matches" << output;
    }
    return 0;
}
