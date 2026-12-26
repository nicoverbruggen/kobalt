#pragma once
#include "platform/api/reader_orientation.h"
#include "platform/api/reader_host_services.h"
#include "reading/reader_session.h"
#include "reading/reading_timer.h"
#include "app/reader_window.h"
#include "storage/reader_storage.h"
#include "storage/reading_history.h"
#include "storage/record_writer.h"
#include "support/save_wait.h"
#include <QPointer>

namespace kobalt {
namespace library {
class Store;
}

// Own one file-backed reader, its opening request and the lease until engine work drains.
// The host owns the application, the Library and the return destination.
// A newer document replaces a pending opening; closing always cancels it.
class ReaderLifecycleController : public QObject
{
    Q_OBJECT
public:
    enum class Startup { Idle, OpeningBook };
    // `rotate` and the optional sensor, ownership and permission functions
    // are those of ReaderOrientation. Kobo passes its own, as for Nickel books.
    ReaderLifecycleController(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
                              std::function<ReaderHostServices()> services,
                              std::function<void(Qt::ScreenOrientation)> rotate,
                              QOrientationSensor *sensor = nullptr,
                              std::function<void(bool)> rotationOwnership = {},
                              std::function<bool()> nativeRotationAllowed = {},
                              QObject *parent = nullptr, Startup startup = Startup::Idle);
    ~ReaderLifecycleController() override;
    // Reject a saved passage if the inspected book no longer matches it.
    void open(const QString &path, QSize pixels, QString sourceKey = {},
              bool restartAtStart = false, QString position = {}, QImage thumbnail = {},
              QString passageFingerprint = {});

    void setHostProgress(PositionCodec positions, ReadingProgress progress)
    {
        hostPositions = positions;
        hostProgress = std::move(progress);
    }

    void setUserDictionaryDirectory(QString path) { userDictionaryDirectory = std::move(path); }

    void setReadingClock(ReadingTimer::Clock clock) { readingClock = std::move(clock); }

    // Called on the GUI thread for each opening. The resource factory it
    // installs runs on the engine worker and must own its inputs.
    void setOpeningResources(std::function<void(OpenRequest &)> configure)
    {
        configureOpeningResources = std::move(configure);
    }

    // An empty directory disables the parsed-book disk cache. In-memory
    // reuse is independent of whether the host permits writing files.
    void setDocumentCacheDirectory(QString path) { documentCacheDirectory = std::move(path); }

    void discardPreparedFonts() { preparedFonts.reset(); }

    // Called at Library startup and on return. Nickel already prepares fonts
    // in its coordinator, even when the device model is unknown.
    enum class Preparation { ControlsOnly, ControlsAndFonts };
    void prepareReaderControls(QSize pixels, Preparation mode = Preparation::ControlsAndFonts);
    enum class CloseReason { Interactive, Usb, Shutdown };
    void requestClose(CloseReason reason);
    void close();
    // Firmware has withdrawn input, so a failed final save cannot ask for a retry.
    void closeForShutdown();
    // Builds a new reader window for the open book, for example after the
    // interface text size changed. The old window closes and saves as when
    // leaving the book. The engine keeps the book loaded, so the new window
    // opens at the same place without reading the book again. Returns false,
    // and does nothing, while the window cannot close at once.
    bool reload(QSize pixels);
    // Forgets the book that a reload would open again. Another book replaces it.
    void cancelReload();
    // Install on an opened Library reader. Once closed, let the host open
    // the chosen book through the same route as a tap in the Library.
    void enableRecentBooks(library::Store &store,
                           std::function<bool(const QString &)> canOpenLocked = {});
    QString takeRecentBook(const library::Store &store);

    bool switchingBooks() const { return !recentTarget.isEmpty(); }

    QJsonObject lastBook() const;
    // The state the reader saved for the book at this path.
    QJsonObject savedState(const QString &path) const;
    // Reset only this book's checkpoint. Annotations and global preferences stay intact.
    bool resetBook(const QString &path);
    // Reader preferences such as dark mode, shared by every book.
    QJsonObject preferences() const;

    QString preferencesPath() const { return paths.preferences(); }

    ReaderHostServices libraryServices(QSize size) const { return windowServices(size); }

    const EngineFontInputs &fontInputs() const { return fonts; }

    ReaderWindow *window() const { return window_; }

    // Why books cannot open now.
    storage::ProfileRecovery::Problem problem() const { return profileProblem; }

    // What was reset in saved data. The Library or the next reader shows it,
    // whichever opens first. Empty once it was shown.
    const ReaderNotice &recoveryNotice() const { return recoveryNotice_; }

    void setRecoveryNotice(ReaderNotice notice) { recoveryNotice_ = std::move(notice); }

    bool reading() const { return phase == Phase::Reading; }

    bool idle() const { return phase == Phase::Idle; }

    const QString &path() const { return current; }

    const QString &sourceKey() const { return currentSourceKey; }

    // How a book file is named in saved data. By default a file URL; Kobo's
    // Kobalt Library uses Nickel's ContentID so both readers share a book's data.
    void setIdentity(std::function<QString(const QString &path)> identity)
    {
        identityOf = std::move(identity);
    }

signals:
    void databaseReplaced();
    void opened();
    void openingProgress(int percent, OpeningStage stage);
    void openingCover(QImage image);
    void reopeningBook();
    // A reload is about to close the window. The host can keep its last
    // frame on screen until the new window has opened.
    void reloadStarted();
    // The reload's close needs the screen again, or was abandoned. Remove
    // anything that covers the reader.
    void reloadInterrupted();
    void failed(QString error);
    // Emitted before shutdown can remove the reader from its canvas.
    void retiring();
    void closed();
    void exitRequested();

private:
    enum class Phase { Idle, Opening, Reading, Closing, Releasing, CheckingRecent };
    Phase phase = Phase::Idle;
    int activeDrains = 0;
    storage::Paths paths;
    storage::RecordWriter recentWriter;
    SaveWait recentWait{ this };
    EngineFontInputs fonts;
    QString placeholder, current, currentSourceKey, openingPosition, userDictionaryDirectory,
            documentCacheDirectory;
    QString recentTarget;
    QPointer<library::Store> recentStore;

    struct BookOpen
    {
        QString path, sourceKey, position;
        QSize pixels;
        bool restartAtStart = false;
        QImage thumbnail;
        QString passageFingerprint{};
    } pending;

    std::shared_ptr<ReadingHistory::Profile> historyProfile;
    bool restartAtStart = false;
    PositionCodec hostPositions;
    ReadingProgress hostProgress;
    ReadingTimer::Clock readingClock;
    std::function<ReaderHostServices()> services;
    std::function<void(OpenRequest &)> configureOpeningResources;
    std::function<QString(const QString &path)> identityOf;
    QString identity(const QString &path) const;
    ReaderOrientation orientation;
    std::unique_ptr<ReaderSession> opening;
    // The engine session a reload keeps for the reopening of the same book.
    std::unique_ptr<ReaderSession> kept;
    QString keptPath;

    // This session has never opened a document. Only a live reload can
    // transfer a loaded engine between two reader windows.
    std::unique_ptr<ReaderSession> preparedFonts;
    void prepareFonts();

    QPointer<ReaderWindow> window_;
    std::shared_ptr<SourceLease> lease;
    void begin(BookOpen request);
    struct InspectedBook;
    void openInspected(BookOpen book, InspectedBook input);
    std::shared_ptr<reader::PreparedControls> preparedControls;
    // The latest size and settings that the controls are prepared for.
    QSize controlPixels;
    QJsonObject controlTheme;
    bool controlPartQueued = false;
    void prepareControlPart();
    ReaderHostServices windowServices(QSize pixels) const;
    // Repairs saved data or moves it aside. While there is a problem, books do not open.
    void prepareProfile();
    storage::ProfileRecovery::Problem profileProblem = storage::ProfileRecovery::Problem::None;
    ReaderNotice recoveryNotice_;
    bool retirementNotified = false;
    // When the current opening began, and the stages of the current close.
    std::unique_ptr<OpeningDiagnostics> openingDiagnostics;
    QElapsedTimer openingStarted;
    ActionTiming closing;
    void notifyRetirement();
    void retire(CloseReason reason = CloseReason::Interactive);
    void release();
    void finishRelease();
};
} // namespace kobalt
