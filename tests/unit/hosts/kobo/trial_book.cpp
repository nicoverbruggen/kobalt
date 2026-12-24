#include "hosts/kobo/common/trial_book.h"
#include "check.h"
#include "publication/source_lease.h"
#include "reader_inputs.h"
#include "reading/reader_session.h"
#include "support/qt_compat.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>

using namespace kobalt;

namespace {
int open(ReaderSession &session, const TrialBook &book, const std::shared_ptr<SourceLease> &lease)
{
    int outcome = -1;
    openTrialBook(session, book, QSize(1072, 1448), lease,
                  [&](TrialOpening result) { outcome = int(result); });
    QElapsedTimer timer;
    timer.start();
    while (outcome < 0 && timer.elapsed() < 30000)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    return outcome;
}

void check()
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary folder");
    const auto cache = root.filePath("cache");
    const auto book = prepareTrialBook(cache);
    require(book.source && QFile::exists(book.path) && !book.path.contains('.' + QString("epub")),
            "The built-in book was not prepared");
    {
        ReaderSession session(test::readerFonts(), test::readerPlaceholder());
        require(open(session, book, std::make_shared<SourceLease>()) == int(TrialOpening::Opened),
                "The built-in book did not open");
        require(session.title() == "Update check" && session.pages() > 0, "Another book opened");
    }
    {
        ReaderSession session(test::readerFonts(), test::readerPlaceholder());
        const auto lease = std::make_shared<SourceLease>();
        lease->cancel();
        require(open(session, book, lease) == int(TrialOpening::Interrupted),
                "A check without its storage counted as a failed update");
    }
    {
        // Damage a page after the inspection. The version must not pass on an error page.
        const auto damaged = prepareTrialBook(cache);
        QFile file(damaged.path);
        require(file.open(QIODevice::ReadWrite), "Open the copy");
        auto bytes = file.readAll();
        require(file.seek(bytes.indexOf("book/one.xhtml") + 20)
                        && file.write(QByteArray(40, 'x')) == 40,
                "Damage the copy");
        file.close();
        ReaderSession session(test::readerFonts(), test::readerPlaceholder());
        require(open(session, damaged, std::make_shared<SourceLease>())
                        == int(TrialOpening::Failed),
                "A page that cannot be read passed the check");
    }
    require(QFile::rename(cache, root.filePath("moved")), "Move the folder");
    QFile blocked(cache);
    require(blocked.open(QIODevice::WriteOnly), "Block the folder");
    require(!prepareTrialBook(cache).source, "A book that cannot be written passed the check");
}
} // namespace

// The built-in book that a Kobo opens after an update shows its pages, and a lost storage is not a failure.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // Run inside the event loop, so quitting stops the engine worker.
    qt::later(0, &app, [&] {
        check();
        ReaderSession::drain([&] { app.quit(); });
    });
    return app.exec();
}
