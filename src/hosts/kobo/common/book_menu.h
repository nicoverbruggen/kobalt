#pragma once
#include "publication/book_provider.h"
#include <QElapsedTimer>
#include <QString>
#include <functional>
class QFileInfo;
class QMenu;

namespace kobalt {
bool previewBook(const void *volume);
const BookProviders &bookProviders();
// Metadata only: enough to show feedback, never permission to read a book.
bool readerBookFormatSupported(const void *volume);
bool isKoboCloudBook(const void *volume);
enum class ReaderBookRoute { Unsupported, Direct, Protected, Failed, Remembered };

// Capture on the GUI thread before checking files on the scan worker.
using RememberedBooks = std::function<bool(const QString &, const QFileInfo &)>;
RememberedBooks rememberedBooks();
ReaderBookRoute readerBookRoute(const void *volume, QString *identity = nullptr,
                                QString *path = nullptr, const BookProvider **provider = nullptr,
                                BookInspection *inspection = nullptr);
// Check the format and local path without opening the EPUB. The accepted
// opening performs full inspection after its loading view has painted.
ReaderBookRoute readerBookCandidateRoute(const void *volume, QString *identity = nullptr,
                                         QString *path = nullptr);
void rememberNativeBook(const QString &identity, const QString &path, bool protectedBook);
void configureBookMenu(std::function<bool()> available, std::function<bool()> preferred,
                       const BookProviders &providers = BookProviders::builtIn());

struct OpeningTap
{
    // Qt 5.2 can report a default-constructed timer as valid.
    OpeningTap()
    {
        press.invalidate();
        release.invalidate();
    }

    QElapsedTimer press;
    QElapsedTimer release;
};

OpeningTap takeOpeningTap();

enum class RecentReader { Kobalt, Nickel };
bool matchesRecentBook(const void *volume, const QString &identity, RecentReader reader);

// Nickel can authorize a book asynchronously. Keep the cancellation
// destination and passage with this choice. Back uses the live preference.
struct LibraryOpening
{
    bool fromLibrary = false;
    QString passage{};
    QString fingerprint{};
    OpeningTap tap{};
    RecentReader reader = RecentReader::Kobalt;
    // The reader chose an empty database over a damaged one.
    bool startFresh = false;
};

void chooseReaderForOpening(const QString &identity, LibraryOpening opening = {});
bool readerChoice(const void *volume, bool preferred, LibraryOpening *opening = nullptr);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
extern void (*nativeBookMenu)(void *, void *, const void *, QMenu *, const QString &,
                              const QString &, const void *);
#else
extern void (*nativeBookMenu)(void *, void *, const void *, QMenu *, const QString &,
                              const QString &, bool, const void *);
#endif
} // namespace kobalt
