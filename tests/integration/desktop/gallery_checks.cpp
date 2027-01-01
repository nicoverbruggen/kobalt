#include "suite.h"

#include "fixture.h"
#include "support/screenshot_gallery.h"
#include "support/screenshot_runner.h"

using namespace desktop_tests;

// Checks that a failed gallery worker stops the run quickly, ends the other workers and leaves no captures.
void DesktopTests::galleryWorkerFailure()
{
    QTemporaryDir directory(QDir::tempPath() + "/gallery workers-XXXXXX");
    QVERIFY(directory.isValid());
    const auto script = directory.path() + "/worker.sh";
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray source = R"SH(#!/bin/sh
if [ "$3" = "-datatags" ]; then
    printf 'ScreenshotTests fixture 1-light\nScreenshotTests fixture 1-dark\n'
    exit 0
fi
if [ "$3" = "fixture:1-light" ]; then
    echo $$ > "$2/pid"
    exec sleep 30
fi
# Fail only after proving the other case is running concurrently.
root=${2%/*}
i=0
while [ ! -f "$root/worker-0/pid" ] && [ "$i" -lt 100 ]; do
    sleep 0.01
    i=$((i + 1))
done
[ -f "$root/worker-0/pid" ] || exit 9
exit 7
)SH";
    QCOMPARE(file.write(source), source.size());
    file.close();
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const auto previous = qgetenv("KOBALT_GALLERY_JOBS");
    const bool wasSet = qEnvironmentVariableIsSet("KOBALT_GALLERY_JOBS");
    const auto restore = qScopeGuard([&] {
        if (wasSet)
            qputenv("KOBALT_GALLERY_JOBS", previous);
        else
            qunsetenv("KOBALT_GALLERY_JOBS");
    });
    qputenv("KOBALT_GALLERY_JOBS", "2");
    QJsonArray images;
    QElapsedTimer timer;
    timer.start();
    QTest::ignoreMessage(QtCriticalMsg, QRegularExpression("fixture:1-dark.*"));
    QVERIFY(!test::screenshotJobs(script, directory.path(), directory.path(), false, images));
    QVERIFY(timer.elapsed() < 5000);
    QFile pidFile(directory.path() + "/worker-0/pid");
    QVERIFY(pidFile.open(QIODevice::ReadOnly));
    bool ok = false;
    const auto pid = pidFile.readAll().trimmed().toLongLong(&ok);
    QVERIFY(ok && pid > 0);
    errno = 0;
    QCOMPARE(::kill(pid_t(pid), 0), -1);
    QCOMPARE(errno, ESRCH);
    QVERIFY(images.isEmpty());
    qputenv("KOBALT_GALLERY_JOBS", "0");
    QTest::ignoreMessage(QtCriticalMsg, "KOBALT_GALLERY_JOBS must be between 1 and 32");
    QVERIFY(!test::screenshotJobs(script, directory.path(), directory.path(), false, images));
}

void DesktopTests::gallerySceneSelection()
{
    // A lower process limit must not give a single worker the full gallery.
    QStringList cases;
    for (int i = 0; i < 1157; ++i)
        cases.append("case:" + QString::number(i));
    auto expected = cases;
    expected.sort();
    for (int jobs : { 1, 2, 8, 32 }) {
        const auto batches = test::screenshotBatches(cases, jobs);
        QStringList assigned;
        for (const auto &batch : batches) {
            QVERIFY(!batch.isEmpty());
            QVERIFY(batch.size() <= 150);
            assigned.append(batch);
        }
        assigned.sort();
        QCOMPARE(assigned, expected);
    }

    QTemporaryDir directory(QDir::tempPath() + "/gallery scenes-XXXXXX");
    QVERIFY(directory.isValid());
    const auto script = directory.path() + "/worker.sh";
    QFile file(script);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray source = R"SH(#!/bin/sh
if [ "$3" = "-datatags" ]; then
    printf 'ScreenshotTests fixture 1-light\nScreenshotTests fixture 1-dark\n'
    exit 0
fi
: > "$2/$3.png"
printf '[{"file":"%s.png","scene":"%s"}]' "$3" "$KOBALT_GALLERY_CAPTURE" > "$2/part.json"
)SH";
    QCOMPARE(file.write(source), source.size());
    file.close();
    QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const auto destination = directory.path() + "/images";
    QVERIFY(QDir().mkpath(destination));
    QJsonArray images;
    QVERIFY(test::screenshotJobs(script, directory.path(), destination, false, images,
                                 { { "fixture:1-dark", { "about", "license" } } }));
    // Only the selected case ran, in its own worker, with its scenes.
    QCOMPARE(images.size(), 1);
    QCOMPARE(images.first().toObject()["file"].toString(), QString("fixture:1-dark.png"));
    QCOMPARE(images.first().toObject()["scene"].toString(), QString("about,license"));
    QVERIFY(!QFileInfo::exists(directory.path() + "/worker-1"));
    images = {};
    QTest::ignoreMessage(QtCriticalMsg,
                         QRegularExpression("Screenshot case no longer exists: fixture:2-light.*"));
    QVERIFY(!test::screenshotJobs(script, directory.path(), destination, false, images,
                                  { { "fixture:2-light", { "about" } } }));
    QVERIFY(images.isEmpty());
}

// Checks gallery generation and its rejection of changed bytes, invalid PNGs, stale dimensions and incomplete captures.
void DesktopTests::galleryIntegrity()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QJsonArray images;
    QMap<QString, QByteArray> originals;
    for (const auto &device : test::screenshotDevices()) {
        for (const auto &theme : test::screenshotThemes(device)) {
            QImage image(screenshotSize(test::screenshotDevices().indexOf(device) + 1),
                         QImage::Format_RGB32);
            image.fill(theme == "dark" ? Qt::black : Qt::white);
            image.setDotsPerMeterX(11811);
            image.setDotsPerMeterY(11811);
            const auto name = device + '-' + theme + "-reading.png";
            QVERIFY(image.save(directory.path() + '/' + name));
            QFile file(directory.path() + '/' + name);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto bytes = file.readAll();
            originals[name] = bytes;
            images.append(
                    QJsonObject{ { "file", name },
                                 { "device", device },
                                 { "theme", theme },
                                 { "scene", "reading" },
                                 { "screen", "reading" },
                                 { "capture_page", 1 },
                                 { "group", "Reading" },
                                 { "capture", "screen" },
                                 { "ppi", 300 },
                                 { "width", image.width() },
                                 { "height", image.height() },
                                 { "sha256",
                                   QString::fromLatin1(QCryptographicHash::hash(
                                                               bytes, QCryptographicHash::Sha256)
                                                               .toHex()) } });
        }
    }
    const auto write = [&](const QString &name, const QByteArray &bytes) {
        QFile file(directory.path() + '/' + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
    };
    const auto manifest = [&](const QJsonArray &shots) {
        write("manifest.json",
              QJsonDocument(QJsonObject{ { "generator", "kobalt-desktop" }, { "images", shots } })
                      .toJson());
    };
    const auto run = [&](int expected) {
        QProcess child;
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.setWorkingDirectory(directory.path());
        child.start(QCoreApplication::applicationFilePath(), { "--gallery", directory.path() });
        const bool finished = child.waitForFinished(10000);
        if (!finished) {
            child.kill();
            child.waitForFinished();
        }
        QVERIFY(finished);
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), expected);
        if (expected != 0)
            QVERIFY(child.readAll().contains("Screenshot bytes, dimensions or density differ"));
    };
    manifest(images);
    run(0);
    QFile html(directory.path() + "/index.html");
    QVERIFY(html.open(QIODevice::ReadOnly));
    const auto previous = html.readAll();
    html.close();
    QVERIFY(!previous.isEmpty());
    const auto retained = [&] {
        QFile file(directory.path() + "/index.html");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), previous);
    };
    const auto name = images[0].toObject()["file"].toString();
    // A changed file must not be embedded under the old checksum.
    const QByteArray broken = "broken PNG";
    write(name, broken);
    run(2);
    retained();
    // Matching a corrupt file's hash still does not make it a valid PNG.
    auto changed = images;
    auto shot = changed[0].toObject();
    shot["sha256"] = QString::fromLatin1(
            QCryptographicHash::hash(broken, QCryptographicHash::Sha256).toHex());
    changed[0] = shot;
    manifest(changed);
    run(2);
    retained();
    // Valid bytes with stale dimensions must also preserve the old page.
    write(name, originals[name]);
    changed = images;
    shot = changed[0].toObject();
    shot["width"] = shot["width"].toInt() + 1;
    changed[0] = shot;
    manifest(changed);
    run(2);
    retained();
    // The coverage check names every missing capture, and every capture
    // of a screen, viewport or variant that the gallery does not declare.
    QVERIFY(test::screenshotCoverage(images, { "reading" }).isEmpty());
    const auto absent = test::screenshotCoverage(images, { "reading", "about" });
    QCOMPARE(absent.size(), images.size());
    QVERIFY(absent.contains(
            "Missing capture: screen about, viewport phone-landscape, variant dark, page 1"));
    QCOMPARE(test::screenshotCoverage(images, { "about" }).first(),
             QString("Capture of an undeclared screen: six-inch-light-reading.png"));
    // Only phone landscape leaves out the presets bar.
    const auto presets = test::screenshotCoverage(images, { "reading", "text-presets" });
    QVERIFY(presets.contains("Missing capture: screen text-presets, viewport phone, "
                             "variant dark, page 1"));
    QVERIFY(presets.contains("Missing capture: screen text-presets, viewport six-inch-landscape, "
                             "variant dark, page 1"));
    for (const auto &problem : presets)
        QVERIFY2(!problem.contains("phone-landscape"), qPrintable(problem));
    const auto entry = [](const QString &device, const QString &theme, int page) {
        return QJsonObject{ { "file",
                              device + '-' + theme + "-reading-" + QString::number(page) + ".png" },
                            { "device", device },
                            { "theme", theme },
                            { "screen", "reading" },
                            { "capture_page", page } };
    };
    // A second light page needs a second dark page. 125% text may add
    // pages, but they are numbered without a gap too.
    auto paged = images;
    paged.append(entry("six-inch", "light", 2));
    paged.append(entry("six-inch", "large", 3));
    QCOMPARE(
            test::screenshotCoverage(paged, { "reading" }),
            QStringList(
                    { "Missing capture: screen reading, viewport six-inch, variant dark, page 2",
                      "Missing capture: screen reading, viewport six-inch, variant large, page 2" }));
    paged.append(entry("six-inch", "dark", 2));
    paged.append(entry("six-inch", "large", 2));
    QVERIFY(test::screenshotCoverage(paged, { "reading" }).isEmpty());
    // Phone mode has no 125% text variant.
    paged.append(entry("phone", "large", 1));
    QCOMPARE(test::screenshotCoverage(paged, { "reading" }),
             QStringList{
                     "Capture of an undeclared viewport or variant: phone-large-reading-1.png" });
}
