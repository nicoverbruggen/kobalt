#include "hosts/kobo/common/validation_book.h"
#include "check.h"
#include "hosts/kobo/common/installation.h"
#include "publication/source_lease.h"
#include "reader_inputs.h"
#include "reading/reader_session.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "support/qt_compat.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>

using namespace kobalt;

static int open(ReaderSession &session, const QJsonObject &settings,
                const std::shared_ptr<SourceLease> &lease)
{
    int outcome = -1;
    openValidationBook(session, QSize(1072, 1448), settings, lease,
                       [&](ValidationResult result) { outcome = int(result); });
    QElapsedTimer timer;
    timer.start();
    while (outcome < 0 && timer.elapsed() < 30000)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    return outcome;
}

static void check()
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary folder");
    nickel::Installation release{ root.path(), "v1", "first" };
    require(!release.validated({}), "New install skipped validation");
    require(release.record() && release.validated({}), "Repeat launch lost validation");
    require(!release.validated("pending"), "A receipt accepted an OTA candidate");
    release.version = "v2";
    require(!release.validated({}), "A manual upgrade reused old validation");
    release.version = "v1";
    release.revision = "second";
    require(!release.validated({}), "A different build reused old validation");
    release.directory = release.receipt();
    require(!release.record(), "An unwritable receipt counted as a successful installation");
    const storage::Paths paths{ root.path() };
    const QJsonObject settings{ { "new_book_text", "last" },
                                { "last_text_layout", QJsonObject{ { "font_pixels", 41 } } } };
    require(storage::writeJson(paths.preferences(), settings), "Write settings");
    // Make the live profile unavailable. The sample must still render, even
    // on a first install with no database or cache directory.
    storage::closeProfile(true);
    {
        ReaderSession session(test::readerFonts(), test::readerPlaceholder());
        const auto copy = storage::readPreferencesOnly(paths.preferences());
        require(open(session, copy.object, std::make_shared<SourceLease>())
                        == int(ValidationResult::Opened),
                "The built-in book did not open");
        require(session.title() == "Update check" && session.pages() > 0
                        && !session.image().isNull(),
                "The sample did not paint");
        require(session.fontSize() == 41, "The sample ignored the selected text settings");
    }
    {
        ReaderSession session(test::readerFonts(), test::readerPlaceholder());
        const auto lease = std::make_shared<SourceLease>();
        lease->cancel();
        require(open(session, {}, lease) == int(ValidationResult::Interrupted),
                "An interruption counted as a failed update");
    }
    {
        Q_CLEANUP_RESOURCE(validation_book_resource);
        ReaderSession session(test::readerFonts(), test::readerPlaceholder());
        require(open(session, {}, std::make_shared<SourceLease>()) == int(ValidationResult::Failed),
                "A missing sample passed validation");
        Q_INIT_RESOURCE(validation_book_resource);
    }
    require(!QFile::exists(paths.database()) && !QFile::exists(root.filePath("cache"))
                    && storage::readJson(paths.preferences()) == settings,
            "The sample modified the profile");
    storage::reopenProfile();
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    qt::later(0, &app, [&] {
        check();
        ReaderSession::drain([&] { app.quit(); });
    });
    return app.exec();
}
