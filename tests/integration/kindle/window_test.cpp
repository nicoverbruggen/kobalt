#include "app/library/library_view.h"
#include "app/reader_window.h"
#include "hosts/kindle/dictionary.h"
#include "hosts/kindle/window.h"
#include "hosts/shared/start_screen.h"
#include "storage/reader_storage.h"
#include "support/book_fixtures.h"
#include "support/engine_fixtures.h"
#include "support/input_clock.h"
#include "support/main_thread.h"
#include "support/reader_inputs.h"
#include "support/reading_density.h"
#include "ui/style/fonts.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace kobalt;

namespace kobalt::kindle {
// The dictionaries on a Kindle need libmobi, which the desktop build does not have.
std::unique_ptr<DictionaryService> installedDictionaries(const QString &, const QString &,
                                                         const QByteArray &)
{
    return {};
}
} // namespace kobalt::kindle

class KindleWindowTests final : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void finishedBookStartsAgain();

private:
    std::unique_ptr<QTemporaryDir> directory;
    std::unique_ptr<kindle::Window> window;
    QString book;

    void show();

    bool settled() const
    {
        return window->readerWindow() && window->readerWindow()->isVisible()
                && !window->readerWindow()->automation().busy();
    }

    QJsonObject state() const { return window->readerWindow()->automation().inspect(); }
};

void KindleWindowTests::init()
{
    directory = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/kobalt-kindle-XXXXXX");
    QVERIFY(directory->isValid());
    const auto library = directory->filePath("documents");
    QVERIFY(QDir().mkpath(library));
    QVERIFY(test::writeBook(library, "text.epub", test::engineBook()));
    book = library + "/text.epub";
}

void KindleWindowTests::cleanup()
{
    if (window) {
        window->closeBook();
        QTRY_VERIFY(window->idle());
    }
    window.reset();
    directory.reset();
}

void KindleWindowTests::show()
{
    window = std::make_unique<kindle::Window>(storage::Paths{ directory->filePath("profile") },
                                              test::readerFonts(), test::readerPlaceholder(),
                                              directory->filePath("documents"));
    window->resize(1072, 1448);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window.get()));
}

// A book marked as finished in the Library opens at the start, as on the other devices.
void KindleWindowTests::finishedBookStartsAgain()
{
    show();
    QSignalSpy opened(window.get(), &kindle::Window::bookOpened);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(settled());
    const int first = state().value("page").toInt();
    test::skipPageTurnWindow();
    window->readerWindow()->pageButton(1);
    QTRY_VERIFY(settled() && state().value("page").toInt() == first + 1);
    window->closeBook();
    QTRY_VERIFY(window->idle());
    auto *start = window->findChild<shell::StartScreen *>();
    QVERIFY(start && start->library());
    start->library()->markBook(QFileInfo(book).absoluteFilePath(), library::Book::Mark::Finished);
    window->openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY(settled());
    QCOMPARE(state().value("page").toInt(), first);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "minimal:enable_fonts:freetype");
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setQuitOnLastWindowClosed(false);
    auto &assets = test::readerAssets();
    if (!assets.available() || !ui::initializeInterfaceFonts(assets))
        return 2;
    ui::setDensity(300);
    readingPpi.store(300);
    app.setFont(ui::interfaceFont());
    KindleWindowTests tests;
    QTimer::singleShot(0, &app, [&] {
        mainthread::checkEventsOnly(true);
        app.exit(QTest::qExec(&tests, argc, argv));
    });
    return app.exec();
}

#include "window_test.moc"
