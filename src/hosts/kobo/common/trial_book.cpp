#include "trial_book.h"
#include "publication/local_resources.h"
#include "reading/appearance_settings.h"
#include "reading/open_request.h"
#include "reading/reader_session.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace kobalt {
TrialBook prepareTrialBook(const QString &directory)
{
    const auto failed = [](const char *step, const QString &detail) {
        diagnostic("trial-book-failed",
                   { { "step", QString::fromLatin1(step) }, { "detail", detail } },
                   DiagnosticSeverity::Error);
        return TrialBook();
    };
    QFile bundled(QStringLiteral(":/kobalt/trial-book"));
    if (!bundled.open(QIODevice::ReadOnly))
        return failed("read", {});
    TrialBook book{ directory + QStringLiteral("/trial-book"), {} };
    const auto bytes = bundled.readAll();
    QSaveFile copy(book.path);
    if (!QDir().mkpath(directory) || !copy.open(QIODevice::WriteOnly)
        || copy.write(bytes) != bytes.size() || !copy.commit())
        return failed("write", copy.errorString());
    QString error;
    book.source = native::openLocalPublication(book.path, &error);
    if (!book.source)
        return failed("open", error);
    return book;
}

void openTrialBook(ReaderSession &session, const TrialBook &book, QSize screen,
                   const std::shared_ptr<SourceLease> &lease,
                   std::function<void(TrialOpening)> done)
{
    session.setScreenSize(screen);
    OpenRequest request{ QStringLiteral("trial-book"), book.path, screen, {}, {}, lease,
                         book.source->resources(lease) };
    request.appearanceDefaults =
            appearance::bookDefaults(appearance::readerPreferences({}, {}), session.marginLimit());
    session.open(
            std::move(request), [&session, done = std::move(done)](const OpeningResult &result) {
                if (result.ready()) {
                    const bool shown = session.pages() > 0 && !session.image().isNull();
                    done(shown ? TrialOpening::Opened : TrialOpening::Failed);
                    return;
                }
                const auto kind = result.failure()->kind;
                // Sleep, USB and another opening take the storage or the engine away.
                done(kind == OpeningFailureKind::Cancelled || kind == OpeningFailureKind::Revoked
                                     || kind == OpeningFailureKind::HostUnavailable
                             ? TrialOpening::Interrupted
                             : TrialOpening::Failed);
            });
}
} // namespace kobalt
