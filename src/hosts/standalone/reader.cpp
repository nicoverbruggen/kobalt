#include "reading/appearance_settings.h"
#include "support/reading_density.h"
#include "reading/rendering_mode.h"
#include "support/strings.h"
#include "support/main_thread.h"
#include "ui/style/private_text.h"
#include "support/diagnostics.h"
#include "reader.h"
#include "app/reader_interface.h"
#include "app/messages/opening_message.h"
#include "app/messages/recovery_message.h"
#include "reading/reading_book.h"
#include "storage/annotation_database.h"
#include "publication/native_resources.h"
#include "publication/local_resources.h"
#include <QDir>
#include <QBuffer>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QTimer>
#include <QUrl>
#include <utility>
#ifdef Q_OS_ANDROID
#  include <QCoreApplication>
#  include <QStandardPaths>
#  include <QJniObject>
#  include <QtCore/qnativeinterface.h>
#endif

namespace kobalt::standalone {
namespace {
QString recentText(QString text)
{
    // Keep metadata and the optional cover below the 256 KiB record limit.
    text.truncate(4096);
    if (!text.isEmpty() && text.at(text.size() - 1).isHighSurrogate())
        text.chop(1);
    return text;
}
} // namespace

ReaderController::ReaderController(storage::Paths paths, EngineFontInputs fonts,
                                   QString placeholder,
                                   std::function<ReaderHostServices()> services,
                                   std::function<void(Qt::ScreenOrientation)> rotate,
                                   QOrientationSensor *sensor,
                                   std::function<void(bool)> rotationOwnership,
                                   std::function<bool()> nativeRotationAllowed, QObject *parent)
    : QObject(parent),
      paths(std::move(paths)),
      fonts(std::move(fonts)),
      placeholder(std::move(placeholder)),
      services(std::move(services)),
      orientation(sensor, std::move(rotate), std::move(rotationOwnership),
                  std::move(nativeRotationAllowed))
{
    prepareProfile();
}

void ReaderController::prepareProfile()
{
    storage::ProfileRecovery recovery;
    storage::prepareProfile(paths, &recovery);
    storageFailed = recovery.storageFailed;
    if (recovery.recovered())
        recoveryNotice = profileRecoveryNotice(recovery, paths.directory + "/backups");
}

ReaderController::~ReaderController()
{
    Q_ASSERT(idle());
}

QJsonObject ReaderController::lastBook() const
{
    auto book = storage::readRecord(paths.directory, "last-book",
                                    paths.directory + "/last-book.json", 256 * 1024)
                        .object;
    const QFileInfo file(book.value("path").toString());
    if (!file.isFile() || !file.isReadable())
        return {};
    return book;
}

QString ReaderController::identity(const QString &path) const
{
    const auto absolute = QFileInfo(path).absoluteFilePath();
    return identityOf ? identityOf(absolute) : QUrl::fromLocalFile(absolute).toString();
}

QJsonObject ReaderController::savedState(const QString &path) const
{
    // Known exception: the library reads a book's progress on the main thread.
    mainthread::AllowBlocking allow("library progress");
    const auto identity = this->identity(path);
    const auto saved = storage::readBookState(paths, identity).object;
    return saved.value("book").toString() == identity ? saved : QJsonObject();
}

QJsonObject ReaderController::preferences() const
{
    return appearance::readerPreferences(storage::readPreferences(paths.preferences()).object, {});
}

bool ReaderController::resetBook(const QString &path)
{
    if (!idle() || path.isEmpty())
        return false;
    const auto identity = this->identity(path);
    // Reset progress and reading preferences, retaining this book's privacy choice.
    const auto saved = storage::readBookState(paths, identity, paths.bookState(identity));
    if (saved.status != storage::ReadStatus::Ok && saved.status != storage::ReadStatus::Missing)
        return false;
    QJsonObject reset = qt::object({ { "book", identity } });
    if (saved.object.value("hide_book_on_sleep_screen").toBool(false))
        reset["hide_book_on_sleep_screen"] = true;
    // Moved sleep-screen positions belong to the book, like its privacy choice.
    const auto positions = saved.object.value("sleep_positions").toObject();
    if (!positions.isEmpty())
        reset["sleep_positions"] = positions;
    return storage::writeBookState(paths, identity, reset);
}

ReaderHostServices ReaderController::windowServices(QSize pixels) const
{
    auto host = services();
    host.display.phoneLayout = isPhoneScreen(pixels, readingPpi.load());
    if (host.display.backButtonLabel.isEmpty())
        host.display.backButtonLabel = strings::get("library.exit_to_library");
    host.display.preparedControls = preparedControls;
    return host;
}

void ReaderController::prepareReaderControls(QSize pixels)
{
    if (window_ || (phase != Phase::Idle && phase != Phase::Opening))
        return;
    auto host = windowServices(pixels);
    const auto theme = preferences();
    reader::prepareControls(preparedControls, host, orientation.automaticAvailable(), &theme);
}

void ReaderController::open(const QString &path, QSize pixels, QString sourceKey,
                            bool restartAtStart, QString position, QImage thumbnail)
{
    if (phase == Phase::Reading && path == current)
        return;
    BookOpen request{ path,   std::move(sourceKey), std::move(position),
                      pixels, restartAtStart,       std::move(thumbnail) };
    if (!idle()) {
        pending = std::move(request);
        retire();
        return;
    }
    begin(std::move(request));
}

void ReaderController::begin(BookOpen book)
{
    const auto &path = book.path;
    auto pixels = book.pixels;
    restartAtStart = book.restartAtStart;
    currentSourceKey = std::move(book.sourceKey);
    openingPosition = std::move(book.position);
    // Known exception: opening from the library prepares the profile on the
    // main thread, also while another book is still open.
    mainthread::AllowBlocking allow("library opening");
    phase = Phase::Opening;
    openingStarted.start();
    markMemoryBase();
    retirementNotified = false;
    if (storageFailed)
        prepareProfile();
    if (storageFailed) {
        emit failed(strings::get("error.profile_storage_failed"));
        retire();
        return;
    }
    if (!historyProfile && annotationDatabaseEnabled()) {
        QString error;
        historyProfile = ReadingHistory::openProfile(paths.directory, &error);
        if (!historyProfile) {
            emit failed(error == "profile-in-use" ? strings::get("error.profile_already_in_use")
                                                  : strings::get("error.saved_data_unavailable"));
            retire();
            return;
        }
    }
    current = path;
    lease = std::make_shared<SourceLease>();
    source = native::openLocalPublication(path);
    if (!source) {
        emit failed(tr("This file could not be opened as an unprotected EPUB."));
        retire();
        return;
    }
    const auto identity = this->identity(path);
    QDir().mkpath(paths.directory);
    const auto statePath = paths.bookState(identity);
    const auto stored = storage::readBookState(paths, identity);
    if (stored.status != storage::ReadStatus::Ok && stored.status != storage::ReadStatus::Missing) {
        emit failed(strings::get("error.saved_data_unavailable"));
        retire();
        return;
    }
    auto saved = stored.object;
    // Keep checkpoints from the Android prototype when the file identity
    // matches. New checkpoints use the shared identity-based storage naming.
    if (stored.status == storage::ReadStatus::Missing) {
        const auto previous = QFileInfo(paths.directory).absolutePath() + "/state/"
                + QFileInfo(path).completeBaseName() + ".json";
        const auto legacy = storage::readJsonFile(previous);
        if (legacy.object.value("book").toString() == identity) {
            const auto imported = storage::readBookState(paths, identity, previous);
            if (imported.status != storage::ReadStatus::Ok) {
                emit failed(strings::get("error.saved_data_unavailable"));
                retire();
                return;
            }
            saved = imported.object;
        }
    }
    if (saved.value("book").toString() != identity)
        saved = {};
    const auto settings = appearance::readerPreferences(
            storage::readPreferences(paths.preferences()).object, saved);
    renderingMode::apply(settings);
    saved["dark_mode"] = settings.value("dark_mode").toBool(false);
    saved["bold_reading"] = settings.value("bold_reading").toString("off");
    saved["avoid_wasteful_styling"] = settings.value("avoid_wasteful_styling").toBool(true);
    orientation.configure(settings);
    // The first layout leaves out the cutout bands, as the reader window does.
    const auto host = services();
    if (host.display.rotatesReaderCanvas
        && (orientation.manual() == Qt::LandscapeOrientation
            || orientation.manual() == Qt::InvertedLandscapeOrientation))
        pixels.transpose();
    QSize body = pixels;
    if (const auto &safeArea = host.display.safeArea) {
        const auto safe = safeArea(pixels);
        body.rheight() -= safe.top + safe.bottom;
    }
    const auto viewport = readerInterface().readingViewport(body, settings);
    // A kept session still has this book loaded; another book needs a new one.
    // Only a reload keeps one, and a reload keeps the reader's place.
    const bool reload = kept && keptPath == path;
    if (reload)
        opening = std::move(kept);
    else
        opening = std::make_unique<ReaderSession>(fonts, placeholder);
    kept.reset();
    keptPath.clear();
    QPointer<ReaderController> guard(this);
    OpenRequest request{ identity, path, viewport, saved, {}, lease, source->resources(lease) };
    request.dictionariesPath = userDictionaryDirectory;
    request.documentCachePath = documentCacheDirectory;
    request.positions = hostPositions;
    const auto observed = std::exchange(hostProgress, ReadingProgress{});
    const auto previous = hostPositions
            ? ReadingProgress::fromJson(saved.value("nickel_progress").toObject())
            : ReadingProgress{};
    if (openingPosition.isEmpty() && observed.valid && !observed.location.isEmpty()
        && (!previous.valid || previous.book != observed.book
            || previous.location != observed.location || observed.modified != previous.modified))
        request.exactHostPassage = observed.location;
#ifdef Q_OS_ANDROID
    // Materialize the selected document trees before the engine discovers
    // fonts. This factory runs on the opening worker, after the old reader drains.
    const auto resources = request.resources;
    request.resources = [resources](const QMap<QString, qint64> &sizes, const QString &font,
                                    std::shared_ptr<std::atomic_bool> rejected) {
        mainthread::BlockingOperation operation("android-resource-folder-refresh");
        if (QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
                    "refreshUserFolders")) {
            // Posted before this worker's opening completion constructs the next reader.
            QMetaObject::invokeMethod(
                    qApp,
                    [] {
                        ui::forgetPrivateInterfaceFonts(
                                QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                + "/user-folders/fonts");
                    },
                    Qt::QueuedConnection);
        }
        return resources(sizes, font, std::move(rejected));
    };
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    request.syncFilename =
            context.callObjectMethod("syncFilename", "(Ljava/lang/String;)Ljava/lang/String;",
                                     QJniObject::fromString(path).object<jstring>())
                    .toString();
    // An absent legacy name must not silently identify the internal hashed filename.
    if (request.syncFilename.isNull())
        request.syncFilename = QStringLiteral("");
#endif
    request.restartAtStart = restartAtStart;
    request.keepPosition = reload;
    request.userStyleSheetPath = paths.directory + "/userstyle.css";
#ifdef Q_OS_ANDROID
    request.customPinsPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + "/user-folders/custom-pins";
#else
    request.customPinsPath = paths.customPins();
#endif
    request.appearanceDefaults = appearance::bookDefaults(settings);
    opening->setPublisherPageNumbers(settings.value("publisher_page_numbers").toBool());
    // Only ask the engine for the last-book image on a Library cache miss.
    request.captureThumbnail = book.thumbnail.isNull();
    std::function<void(QImage)> openingCover;
    if (!reload && book.thumbnail.isNull() && host.hardware.brand != ReaderBrand::Kobo
        && host.hardware.brand != ReaderBrand::Tolino
        && settings.value("show_opening_cover").toBool(true)) {
        openingCover = [guard](QImage cover) {
            if (guard && guard->phase == Phase::Opening)
                emit guard->openingCover(std::move(cover));
        };
    }
    opening->open(
            std::move(request),
            [guard, identity, statePath, pixels, observed, previous,
             thumbnail = std::move(book.thumbnail)](const OpeningResult &result) {
                if (!guard || guard->phase != Phase::Opening)
                    return;
                mainthread::AllowBlocking allow("library opening");
                if (!result.ready()) {
                    emit guard->failed(openingMessage(result));
                    guard->retire();
                    return;
                }
                emit guard->openingProgress(openingBarEngine);
                if (!guard || guard->phase != Phase::Opening)
                    return;
                QJsonObject last =
                        qt::object({ { "path", guard->current },
                                     { "title", recentText(guard->opening->title()) },
                                     { "author", recentText(guard->opening->author()) } });
                QByteArray cover;
                QBuffer buffer(&cover);
                buffer.open(QIODevice::WriteOnly);
                auto recent = thumbnail.isNull() ? guard->opening->coverThumbnail() : thumbnail;
                if (recent.width() > 120 || recent.height() > 180)
                    recent = recent.scaled(120, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                if (recent.save(&buffer, "PNG") && cover.size() <= 128 * 1024)
                    last["cover"] = QString::fromLatin1(cover.toBase64());
                storage::writeRecord(guard->paths.directory, "last-book",
                                     guard->paths.directory + "/last-book.json", last, 256 * 1024);
                const auto hash = guard->opening->sourceHash();
                auto book = std::make_unique<ReadingBook>(
                        std::move(guard->opening), statePath, guard->paths, identity, hash, nullptr,
                        observed.valid ? observed : previous, observed, guard->currentSourceKey);
                auto services = guard->windowServices(pixels);
                services.lifecycle.startupNotice =
                        std::exchange(guard->recoveryNotice, ReaderNotice{});
                // A plain window, as a widget without a parent ends up. Built
                // with these flags, it is not styled a second time.
                services.display.windowFlags = Qt::Window;
                // Read the setting again: it can change while the Library is shown.
                readerInterface().setLargeText(
                        services.display.textScale ? services.display.textScale() : 1);
                const double engine = guard->openingStarted.nsecsElapsed() / 1e6;
                QElapsedTimer creating;
                creating.start();
                auto *window = createReaderWindow(std::move(book), &guard->orientation,
                                                  std::move(services));
                window->setAttribute(Qt::WA_DeleteOnClose, false);
                window->reloadInterrupted = [guard] {
                    if (guard)
                        emit guard->reloadInterrupted();
                };
                window->setWindowModality(Qt::NonModal);
                window->resize(pixels);
                guard->window_ = window;
                emit guard->openingProgress(openingBarWindow);
                if (!guard || guard->phase != Phase::Opening || guard->window_ != window)
                    return;
                window->finished = [guard](std::unique_ptr<ReaderSession> retained) {
                    if (guard && guard->window_)
                        guard->closing = guard->window_->closingTiming();
                    // Show the host's captured frame before this close event hides
                    // the reader and queued resource cleanup begins.
                    if (guard)
                        guard->notifyRetirement();
                    // The window knows whether this close is still a reload:
                    // sleep or a cancelled close step abandons it.
                    if (guard && guard->window_ && guard->window_->reloadRequested()) {
                        // Reopen the same book on the session that still has it loaded.
                        guard->kept = std::move(retained);
                        guard->keptPath = guard->current;
                        QTimer::singleShot(0, guard, [guard] {
                            if (guard)
                                guard->retire();
                        });
                        return;
                    }
                    retained.reset();
                    if (guard)
                        QTimer::singleShot(0, guard, [guard] {
                            if (guard) {
                                emit guard->exitRequested();
                                guard->close();
                            }
                        });
                };
                QPointer<ReaderWindow> pendingWindow(window);
                const auto lease = guard->lease;
                const double created = creating.nsecsElapsed() / 1e6;
                QElapsedTimer waiting;
                waiting.start();
                // On Kobo, Nickel sends the painted window step to the screen
                // from its event loop, and preparing the presentation can wait
                // for Nickel. Give the loop one pass first.
                qt::later(0, guard, [guard, pendingWindow, lease, engine, created, waiting] {
                    if (!guard || !pendingWindow || guard->phase != Phase::Opening
                        || guard->window_ != pendingWindow || guard->lease != lease) {
                        return;
                    }
                    pendingWindow->preparePresentation([guard, pendingWindow, lease, engine,
                                                        created, waiting](bool ready) {
                        if (!guard || !pendingWindow || guard->phase != Phase::Opening
                            || guard->window_ != pendingWindow || guard->lease != lease) {
                            return;
                        }
                        if (!ready || !lease || lease->revoked()) {
                            guard->retire();
                            return;
                        }
                        guard->phase = Phase::Reading;
                        if (!guard->openingPosition.isEmpty())
                            pendingWindow->showPosition(std::exchange(guard->openingPosition, {}));
                        pendingWindow->setOpeningTiming(
                                guard->openingStarted,
                                qt::object({ { "engine_ms", engine },
                                             { "window_ms", created },
                                             { "wait_ms", waiting.nsecsElapsed() / 1e6 } }));
                        // The window step already filled the bar.
                        if (guard && guard->phase == Phase::Reading && pendingWindow)
                            emit guard->opened();
                    });
                });
            },
            [guard, lastStage = OpeningStage::Content, lastPercent = -1,
             painted = QElapsedTimer{}](OpeningStage stage, int percent) mutable {
                if (!guard || guard->phase != Phase::Opening)
                    return;
                percent = qBound(0, percent, 100);
                if (stage < lastStage || (stage == lastStage && percent <= lastPercent))
                    return;
                // Match Kobo's progress cadence to avoid excessive e-ink redraws.
                if (stage == lastStage && percent != 100 && painted.isValid()
                    && painted.elapsed() < 200)
                    return;
                lastStage = stage;
                lastPercent = percent;
                painted.start();
                const qint64 elapsed =
                        guard->openingStarted.isValid() ? guard->openingStarted.elapsed() : 0;
                emit guard->openingProgress(openingProgressPercent(stage, percent, elapsed));
            },
            std::move(openingCover),
            [guard] {
                if (guard && guard->phase == Phase::Opening)
                    emit guard->reopeningBook();
            });
    // The engine has its request. A cold external launch has no Library
    // interval in which to build the controls.
    if (guard && guard->phase == Phase::Opening)
        reader::prepareControls(guard->preparedControls, guard->windowServices(pixels),
                                guard->orientation.automaticAvailable(), &settings);
}

bool ReaderController::reload(QSize pixels)
{
    if (phase != Phase::Reading || !window_ || !window_->canReload())
        return false;
    // The host captures the frame before the close changes it.
    emit reloadStarted();
    pending = { current, currentSourceKey, {}, pixels, false, {} };
    if (window_->closeForReload())
        return true;
    // The window has reported the interruption already.
    pending = {};
    return false;
}

void ReaderController::close()
{
    requestClose(false);
}

void ReaderController::closeForShutdown()
{
    requestClose(true);
}

void ReaderController::requestClose(bool allowFailedSave)
{
    pending = {};
    kept.reset();
    keptPath.clear();
    if (idle())
        emit closed();
    else
        retire(allowFailedSave);
}

void ReaderController::notifyRetirement()
{
    if (std::exchange(retirementNotified, true))
        return;
    emit retiring();
}

void ReaderController::retire(bool allowFailedSave)
{
    // A mandatory shutdown can supersede an interactive save-error prompt.
    const bool supersede = phase == Phase::Closing && allowFailedSave && window_;
    if (phase == Phase::Closing && !supersede)
        return;
    const bool reading = phase == Phase::Reading || supersede;
    phase = Phase::Closing;
    notifyRetirement();
    QPointer<ReaderController> guard(this);
    if (reading && window_)
        window_->prepareShutdown(
                [guard] {
                    if (guard && guard->window_)
                        guard->release();
                },
                allowFailedSave);
    else
        release();
}

void ReaderController::release()
{
    if (lease)
        lease->cancel();
    if (auto *window = window_.data()) {
        window->finished = {};
        // Removing child widgets sends events through the host's application filter.
        window_.clear();
        delete window;
    }
    opening.reset();
    QPointer<ReaderController> guard(this);
    ReaderSession::drain([guard] {
        if (!guard)
            return;
        guard->source.reset();
        releaseResourceConnections([guard] {
            if (!guard)
                return;
            guard->lease.reset();
            guard->current.clear();
            guard->phase = Phase::Idle;
            reportBookClose(std::exchange(guard->closing, {}));
            if (!guard->pending.path.isEmpty())
                guard->begin(std::exchange(guard->pending, {}));
            else
                emit guard->closed();
        });
    });
}
} // namespace kobalt::standalone
