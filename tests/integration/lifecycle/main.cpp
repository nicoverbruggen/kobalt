#include "suite.h"
#include "fixture.h"
#include "support/kosync_server.h"

using namespace lifecycle;

void ReaderLifecycleTests::init()
{
    directory = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/kobalt-lifecycle-XXXXXX");
    QVERIFY(directory->isValid());
    profile = directory->path();
}

void ReaderLifecycleTests::cleanup()
{
    engineActivity().pause(false);
    directory.reset();
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    NativeTestApplication app(argc, argv);
    if (QGuiApplication::platformName() != "minimal")
        return 2;
    app.setStyle("Fusion");
    ui::setStyleRootHook(nullptr);
    std::unique_ptr<test::KosyncServer> server;
    auto arguments = app.arguments();
    if (arguments.value(1) == "--dummy-server") {
        server = std::make_unique<test::KosyncServer>();
        server->start();
        qputenv("KOBALT_KOSYNC_TEST_SERVER", server->url().toUtf8());
        qputenv("KOBALT_KOSYNC_TEST_CA", server->certificate().toUtf8());
        qputenv("KOBALT_KOSYNC_TEST_USER", "reader");
        arguments.removeAt(1);
    }
    if (!qEnvironmentVariableIsEmpty("KOBALT_KOSYNC_TEST_CA")) {
        auto ssl = QSslConfiguration::defaultConfiguration();
        auto authorities = ssl.caCertificates();
        const auto certificates =
                QSslCertificate::fromPath(qEnvironmentVariable("KOBALT_KOSYNC_TEST_CA"));
        if (certificates.isEmpty())
            return 2;
        authorities.append(certificates);
        ssl.setCaCertificates(authorities);
        QSslConfiguration::setDefaultConfiguration(ssl);
    }
    app.setQuitOnLastWindowClosed(false);
    auto &assets = test::readerAssets();
    if (!assets.available() || !ui::initializeInterfaceFonts(assets))
        return 2;
    testFonts = test::readerFonts();
    testPlaceholder = test::readerPlaceholder();
    ui::setDensity(300);
    readingPpi.store(300);
    app.setFont(ui::interfaceFont());
    QTemporaryDir books(QDir::tempPath() + "/kobalt-sleep-books-XXXXXX");
    if (!books.isValid() || !prepareTextBook(books.path()))
        return 2;
    ReaderLifecycleTests tests;
    QTimer::singleShot(0, &app, [&] {
        // The test inspects saved data between events; the reader's own work
        // runs inside event delivery.
        mainthread::checkEventsOnly(true);
        app.exit(QTest::qExec(&tests, arguments));
    });
    return app.exec();
}
