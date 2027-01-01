#include "reading/appearance_settings.h"
#include "support/reading_density.h"
#include "reading/rendering_mode.h"
#include "support/strings.h"
#include "support/main_thread.h"
#include "support/diagnostics.h"
#include "reader_lifecycle_controller.h"
#include "library/library_store.h"
#include "app/reader_interface.h"
#include "app/messages/opening_message.h"
#include "app/messages/recovery_message.h"
#include "storage/profile_database.h"
#include "reading/reading_book.h"
#include "storage/annotation_database.h"
#include "publication/native_resources.h"
#include "publication/book_provider.h"
#include "publication/local_resources.h"
#include <QDir>
#include <QBuffer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QGuiApplication>
#include <QTimer>
#include <QUrl>
#include <utility>

namespace kobalt {
namespace {
QString recentText(QString text)
{
    // Keep metadata and the optional cover below the 256 KiB record limit.
    text.truncate(4096);
    if (!text.isEmpty() && text.at(text.size() - 1).isHighSurrogate())
        text.chop(1);
    return text;
}

bool saveLastBook(const QString &directory, QJsonObject last, QImage recent)
{
    QByteArray cover;
    QBuffer buffer(&cover);
    buffer.open(QIODevice::WriteOnly);
    if (recent.width() > 120 || recent.height() > 180)
        recent = recent.scaled(120, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (recent.save(&buffer, "PNG") && cover.size() <= 128 * 1024)
        last["cover"] = QString::fromLatin1(cover.toBase64());
    return storage::writeRecord(directory, "last-book", directory + "/last-book.json", last,
                                256 * 1024);
}
} // namespace

ReaderLifecycleController::ReaderLifecycleController(
        storage::Paths paths, EngineFontInputs fonts, QString placeholder,
        std::function<ReaderHostServices()> services,
        std::function<void(Qt::ScreenOrientation)> rotate, QOrientationSensor *sensor,
        std::function<void(bool)> rotationOwnership, std::function<bool()> nativeRotationAllowed,
        QObject *parent, Startup startup)
    : QObject(parent),
      paths(std::move(paths)),
      fonts(std::move(fonts)),
      placeholder(std::move(placeholder)),
      services(std::move(services)),
      orientation(sensor, std::move(rotate), std::move(rotationOwnership),
                  std::move(nativeRotationAllowed))
{
    // A direct launch already has verified assets. The engine can discover
    // typefaces while the host prepares its profile and first window.
    if (startup == Startup::OpeningBook)
        prepareFonts();
    prepareProfile();
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        connect(app, &QGuiApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState state) {
                    if (state == Qt::ApplicationSuspended || state == Qt::ApplicationHidden)
                        discardPreparedFonts();
                });
}

void ReaderLifecycleController::prepareProfile()
{
    storage::ProfileRecovery recovery;
    storage::prepareProfile(paths, &recovery);
    if (profileProblem == storage::ProfileRecovery::Problem::FreshDatabase && !recovery.failed()) {
        // Preparation allows a missing file on first use. After a backup,
        // keep the error until the Library can actually use a replacement.
        if (!storage::profileTransaction(paths.directory, [](QSqlDatabase &) { return true; }))
            return;
        recovery.database = true;
    }
    profileProblem = recovery.problem;
    if (recovery.database) {
        historyProfile.reset();
        emit databaseReplaced();
    }
    if (recovery.needsNotice())
        recoveryNotice_ = profileRecoveryNotice(recovery);
}

ReaderLifecycleController::~ReaderLifecycleController()
{
    Q_ASSERT(idle());
}

QJsonObject ReaderLifecycleController::lastBook() const
{
    auto book = storage::readRecord(paths.directory, "last-book",
                                    paths.directory + "/last-book.json", 256 * 1024)
                        .object;
    const QFileInfo file(book.value("path").toString());
    if (!file.isFile() || !file.isReadable())
        return {};
    return book;
}

QString ReaderLifecycleController::identity(const QString &path) const
{
    const auto absolute = QFileInfo(path).absoluteFilePath();
    return identityOf ? identityOf(absolute) : QUrl::fromLocalFile(absolute).toString();
}

QJsonObject ReaderLifecycleController::savedState(const QString &path) const
{
    // Known exception: the library reads a book's progress on the main thread.
    mainthread::AllowBlocking allow("library progress");
    const auto identity = this->identity(path);
    const auto saved = storage::readBookState(paths, identity).object;
    return saved.value("book").toString() == identity ? saved : QJsonObject();
}

QJsonObject ReaderLifecycleController::preferences() const
{
    return appearance::readerPreferences(storage::readPreferences(paths.preferences()).object, {});
}

bool ReaderLifecycleController::resetBook(const QString &path)
{
    if (!idle() || path.isEmpty())
        return false;
    const auto identity = this->identity(path);
    const auto saved = storage::readBookState(paths, identity, paths.bookState(identity));
    if (saved.status != storage::ReadStatus::Ok && saved.status != storage::ReadStatus::Missing)
        return false;
    QJsonObject reset = qt::object({ { "book", identity } });
    // Keep an upgraded document's original key for My Words and history.
    // After a rename the reader verifies it against the content fingerprint.
    const auto original = saved.object.value("fingerprint").toString();
    const auto content = saved.object.value("document_fingerprint").toString();
    const auto *provider = BookProviders::builtIn().resolve({ path, identity });
    if (original.size() == 64 && provider && provider->input == BookProvider::Input::Document) {
        // A pre-upgrade record has only the basename key. Keep it until
        // inspection can verify the normalized bytes at the next open.
        reset["schema"] = saved.object.value("schema");
        reset["fingerprint"] = original;
        if (content.size() == 64) {
            reset["document_fingerprint"] = content;
            if (saved.object.value("uses_document_key").toBool())
                reset["uses_document_key"] = true;
        }
    }
    if (saved.object.value("hide_book_on_sleep_screen").toBool(false))
        reset["hide_book_on_sleep_screen"] = true;
    // Moved sleep-screen positions belong to the book, like its privacy choice.
    const auto positions = saved.object.value("sleep_positions").toObject();
    if (!positions.isEmpty())
        reset["sleep_positions"] = positions;
    return storage::writeBookState(paths, identity, reset);
}

ReaderHostServices ReaderLifecycleController::windowServices(QSize pixels) const
{
    auto host = services();
    host.display.phoneLayout = isPhoneScreen(pixels, readingPpi.load());
    if (host.display.backButtonLabel.isEmpty())
        host.display.backButtonLabel = strings::get("library.exit_to_library");
    host.display.preparedControls = preparedControls;
    return host;
}

void ReaderLifecycleController::prepareFonts()
{
    preparedFonts = std::make_unique<ReaderSession>(fonts, placeholder);
    preparedFonts->prepareFonts();
}

void ReaderLifecycleController::prepareReaderControls(QSize pixels, Preparation mode)
{
    if (window_ || (phase != Phase::Idle && phase != Phase::Opening))
        return;
    const auto state = QGuiApplication::applicationState();
    if (mode == Preparation::ControlsAndFonts && idle() && !preparedFonts
        && state != Qt::ApplicationSuspended && state != Qt::ApplicationHidden)
        prepareFonts();
    controlPixels = pixels;
    controlTheme = preferences();
    prepareControlPart();
}

// Creates one part per pass of the event loop, so input can run in between. An
// opening creates the missing parts at once and applies the book's theme.
void ReaderLifecycleController::prepareControlPart()
{
    const auto host = windowServices(controlPixels);
    if (reader::prepareControls(preparedControls, host.display, host.hardware, host.integrations,
                                orientation.automaticAvailable(), &controlTheme,
                                host.display.parent, true)
        || controlPartQueued)
        return;
    controlPartQueued = true;
    QTimer::singleShot(0, this, [this] {
        controlPartQueued = false;
        if (idle() && !window_)
            prepareControlPart();
    });
}

void ReaderLifecycleController::open(const QString &path, QSize pixels, QString sourceKey,
                                     bool restartAtStart, QString position, QImage thumbnail,
                                     QString passageFingerprint)
{
    if (phase == Phase::Reading && path == current)
        return;
    recentTarget.clear();
    BookOpen request{ path,           std::move(sourceKey), std::move(position),          pixels,
                      restartAtStart, std::move(thumbnail), std::move(passageFingerprint) };
    if (!idle()) {
        pending = std::move(request);
        retire();
        return;
    }
    begin(std::move(request));
}

struct ReaderLifecycleController::InspectedBook
{
    QString identity;
    std::shared_ptr<const InspectedSource> source;
    storage::JsonRead state;
    QJsonObject preferences;
    // Why the source has no resources.
    QString failure;
};

// The engine gives this reason for content that it cannot load. Nickel books
// keep the engine's own words.
static QString failedOpeningMessage(const OpeningResult &result)
{
    const auto *failure = result.failure();
    return failure && failure->kind == OpeningFailureKind::InvalidContent
                    && failure->reason == "error.the_reading_engine_could_not_open_this_epub"
            ? strings::get("opening.damaged")
            : openingMessage(result);
}

static storage::JsonRead openingState(const storage::Paths &paths, const QString &identity,
                                      const QString &path, const QByteArray &fingerprint)
{
    QDir().mkpath(paths.directory);
    auto stored = storage::readBookState(paths, identity);
    if (stored.status != storage::ReadStatus::Missing)
        return stored;

    // Import a matching Android prototype checkpoint only after the EPUB
    // passes inspection. New checkpoints use the identity-based record.
    const auto previous = QFileInfo(paths.directory).absolutePath() + "/state/"
            + QFileInfo(path).completeBaseName() + ".json";
    if (storage::readJsonFile(previous).object.value("book").toString() == identity) {
        stored = storage::readBookState(paths, identity, previous);
        if (stored.status == storage::ReadStatus::Missing)
            stored.status = storage::ReadStatus::Invalid;
        return stored;
    }
    return storage::readOpeningBookState(paths, identity, fingerprint);
}

void ReaderLifecycleController::begin(BookOpen book)
{
    const auto &path = book.path;
    restartAtStart = book.restartAtStart;
    currentSourceKey = std::move(book.sourceKey);
    openingPosition = std::move(book.position);
    // Known exception: opening from the library prepares the profile on the
    // main thread, also while another book is still open.
    mainthread::AllowBlocking allow("library opening");
    phase = Phase::Opening;
    openingStarted.start();
    openingDiagnostics = std::make_unique<OpeningDiagnostics>();
    markMemoryBase();
    retirementNotified = false;
    const auto id = identity(path);
    BookRequest request{ path, id };
    const auto *provider = BookProviders::builtIn().resolve(request);
    if (!provider) {
        emit failed(strings::get("opening.unsupported_format"));
        retire();
        return;
    }
    if (profileProblem != storage::ProfileRecovery::Problem::None || storage::profileNeedsCheck())
        prepareProfile();
    if (profileProblem != storage::ProfileRecovery::Problem::None) {
        emit failed(profileProblemMessage(profileProblem));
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
    std::shared_ptr<storage::JsonRead> prior;
    if (provider->input == BookProvider::Input::Document) {
        prior = std::make_shared<storage::JsonRead>();
        request.documentInspected =
                [prior, paths = paths, path, id, extensions = provider->extensions,
                 literalPaths = bool(identityOf)](const QByteArray &digest,
                                                  const BookRequest::LegacyDigest &legacy) {
                    *prior = storage::recoverDocumentState(paths, id, digest,
                                                           openingState(paths, id, path, digest),
                                                           extensions, legacy, literalPaths);
                };
    }
    if (provider->id == "fb2") {
        request.chapterPassage = openingPosition.contains("/DocFragment");
        request.cacheDirectory =
                documentCacheDirectory.isEmpty() ? paths.documentCache() : documentCacheDirectory;
        const auto brand = services().hardware.brand;
        request.migrateKoboCache = brand == ReaderBrand::Kobo || brand == ReaderBrand::Tolino;
        request.savedPosition = [prior, paths = paths, id](const QByteArray &fingerprint) {
            if (fingerprint.isEmpty())
                *prior = storage::readBookState(paths, id);
            return prior->object.value("position").toString();
        };
    }
    QPointer<ReaderLifecycleController> guard(this);
    ReaderSession::inspectFile(
            *provider, std::move(request), lease,
            [guard, book = std::move(book), paths = paths, lease = lease, id,
             prior](std::shared_ptr<const InspectedSource> source) {
                InspectedBook input{ id, std::move(source), {}, {}, {} };
                if (!input.source->resources) {
                    input.failure = QFileInfo::exists(book.path)
                            ? inspectionMessage(*input.source)
                            : strings::get("error.the_book_is_no_longer_available");
                } else if (!lease->revoked()) {
                    input.state = prior ? *prior
                                        : openingState(paths, id, book.path,
                                                       input.source->publication.fingerprint());
                    if (!lease->revoked()
                        && (input.state.status == storage::ReadStatus::Ok
                            || input.state.status == storage::ReadStatus::Missing))
                        input.preferences = storage::readPreferences(paths.preferences()).object;
                }
                qt::invoke(
                        QCoreApplication::instance(),
                        [guard, book, lease, input] {
                            if (guard && guard->phase == Phase::Opening && guard->lease == lease
                                && !lease->revoked())
                                guard->openInspected(book, input);
                        },
                        Qt::QueuedConnection);
            });
}

void ReaderLifecycleController::openInspected(BookOpen book, InspectedBook input)
{
    mainthread::AllowBlocking allow("library opening");
    const auto &path = book.path;
    auto pixels = book.pixels;
    if (!input.source->resources) {
        emit failed(input.failure);
        retire();
        return;
    }
    const auto content = input.source->publication.fingerprint();
    const auto &record = input.state.object;
    const auto original = record.value("fingerprint").toString().toLatin1();
    const auto verified = !input.source->filenameFingerprint.isEmpty() && !content.isEmpty()
            && original.size() == 64
            && record.value("document_fingerprint") == QString::fromLatin1(content);
    const auto filename = verified ? original : input.source->filenameFingerprint;
    // Some profiles started with only a content key. Keep their history,
    // words and annotations attached to it even after adding the basename key.
    const bool contentKey =
            verified ? record.value("uses_document_key").toBool() : original == content;
    const auto association = filename.isEmpty() || contentKey ? content : filename;
    if (!book.passageFingerprint.isEmpty()
        && book.passageFingerprint != QString::fromLatin1(association)) {
        emit failed(strings::get("words.passage_missing"));
        retire();
        return;
    }
    if (input.state.status != storage::ReadStatus::Ok
        && input.state.status != storage::ReadStatus::Missing) {
        emit failed(strings::get("error.saved_data_unavailable"));
        retire();
        return;
    }
    const auto &identity = input.identity;
    const auto statePath = paths.bookState(identity);
    auto saved = std::move(input.state.object);
    if (verified)
        saved["fingerprint"] = QString::fromLatin1(content);
    if (saved.value("book").toString() != identity)
        saved = {};
    const auto settings = appearance::readerPreferences(input.preferences, saved);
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
    const auto viewport = readerInterface().readingViewport(body, settings, host.hardware.brand);
    const bool reload = kept && keptPath == path;
    if (reload)
        opening = std::move(kept);
    else if (preparedFonts)
        opening = std::move(preparedFonts);
    else
        opening = std::make_unique<ReaderSession>(fonts, placeholder);
    discardPreparedFonts();
    kept.reset();
    keptPath.clear();
    QPointer<ReaderLifecycleController> guard(this);
    OpenRequest request{ identity, path, viewport, saved, {}, lease, input.source->resources };
    request.inspected = std::move(input.source);
    request.waitForFirstPaint = true;
    request.dictionariesPath = userDictionaryDirectory;
    request.documentCachePath = request.inspected->chapterCacheDirectory.isEmpty()
            ? documentCacheDirectory
            : request.inspected->chapterCacheDirectory;
    request.positions = hostPositions;
    const auto observed = std::exchange(hostProgress, ReadingProgress{});
    const auto previous = hostPositions
            ? ReadingProgress::fromJson(saved.value("nickel_progress").toObject())
            : ReadingProgress{};
    if (openingPosition.isEmpty() && observed.valid && !observed.location.isEmpty()
        && (!previous.valid || previous.book != observed.book
            || previous.location != observed.location || observed.modified != previous.modified))
        request.exactHostPassage = observed.location;
    if (configureOpeningResources)
        configureOpeningResources(request);
    request.restartAtStart = restartAtStart;
    request.keepPosition = reload;
    request.userStyleSheetPath = paths.directory + "/userstyle.css";
    if (request.customPinsPath.isNull())
        request.customPinsPath = paths.customPins();
    opening->setScreenSize(pixels);
    request.appearanceDefaults = appearance::bookDefaults(settings, opening->marginLimit());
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
            [guard, identity, statePath, pixels, observed, previous, association, filename,
             thumbnail = std::move(book.thumbnail)](const OpeningResult &result) {
                if (!guard || guard->phase != Phase::Opening)
                    return;
                mainthread::AllowBlocking allow("library opening");
                if (!result.ready()) {
                    emit guard->failed(failedOpeningMessage(result));
                    guard->retire();
                    return;
                }
                emit guard->openingProgress(openingBarEngine, OpeningStage::Ready);
                if (!guard || guard->phase != Phase::Opening)
                    return;
                QJsonObject last =
                        qt::object({ { "path", guard->current },
                                     { "title", recentText(guard->opening->title()) },
                                     { "author", recentText(guard->opening->author()) } });
                auto recent = thumbnail.isNull() ? guard->opening->coverThumbnail() : thumbnail;
                const auto hash = filename.isEmpty() ? guard->opening->sourceHash() : association;
                auto book = std::make_unique<ReadingBook>(
                        std::move(guard->opening), statePath, guard->paths, identity, hash, nullptr,
                        observed.valid ? observed : previous, observed, guard->currentSourceKey,
                        ReadingHistory::UtcClock{}, guard->readingClock, filename);
                auto services = guard->windowServices(pixels);
                const auto cancelled = services.lifecycle.exitCancelled;
                services.lifecycle.exitCancelled = [guard, cancelled] {
                    if (guard)
                        guard->recentTarget.clear();
                    if (cancelled)
                        cancelled();
                };
                services.lifecycle.startupNotice =
                        std::exchange(guard->recoveryNotice_, ReaderNotice{});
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
                window->openingDiagnostics = std::move(guard->openingDiagnostics);
                window->setAttribute(Qt::WA_DeleteOnClose, false);
                window->reloadInterrupted = [guard] {
                    if (guard)
                        emit guard->reloadInterrupted();
                };
                window->setWindowModality(Qt::NonModal);
                window->resize(pixels);
                guard->window_ = window;
                emit guard->openingProgress(openingBarWindow, OpeningStage::Ready);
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
                    if (!guard)
                        return;
                    if (guard->switchingBooks()) {
                        // Another open or a shutdown can supersede this request
                        // before the close event returns.
                        QTimer::singleShot(0, guard, [guard] {
                            if (guard && guard->switchingBooks())
                                guard->retire();
                        });
                        return;
                    }
                    QTimer::singleShot(0, guard, [guard] {
                        if (guard)
                            emit guard->exitRequested();
                        if (guard && guard->phase == Phase::Reading)
                            guard->close();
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
                qt::later(0, guard,
                          [guard, pendingWindow, lease, engine, created, waiting, last, recent] {
                              if (!guard || !pendingWindow || guard->phase != Phase::Opening
                                  || guard->window_ != pendingWindow || guard->lease != lease) {
                                  return;
                              }
                              pendingWindow->preparePresentation([guard, pendingWindow, lease,
                                                                  engine, created, waiting, last,
                                                                  recent](bool ready) {
                                  if (!guard || !pendingWindow || guard->phase != Phase::Opening
                                      || guard->window_ != pendingWindow || guard->lease != lease) {
                                      return;
                                  }
                                  if (!ready || !lease || lease->revoked()) {
                                      guard->retire();
                                      return;
                                  }
                                  guard->phase = Phase::Reading;
                                  // Only a presented book can replace the last-book record.
                                  // PNG encoding and the database commit run on the writer.
                                  guard->recentWriter.tryPost(
                                          [directory = guard->paths.directory, last, recent] {
                                              return saveLastBook(directory, last, recent);
                                          });
                                  if (!guard->openingPosition.isEmpty())
                                      pendingWindow->showPosition(
                                              std::exchange(guard->openingPosition, {}));
                                  pendingWindow->setOpeningTiming(
                                          guard->openingStarted,
                                          qt::object(
                                                  { { "engine_ms", engine },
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
                emit guard->openingProgress(openingProgressPercent(stage, percent, elapsed), stage);
            },
            std::move(openingCover),
            [guard] {
                if (guard && guard->phase == Phase::Opening)
                    emit guard->reopeningBook();
            });
    // The engine has its request. A cold external launch has no Library
    // interval in which to build the controls.
    if (guard && guard->phase == Phase::Opening) {
        const auto windowHost = guard->windowServices(pixels);
        reader::prepareControls(guard->preparedControls, windowHost.display, windowHost.hardware,
                                windowHost.integrations, guard->orientation.automaticAvailable(),
                                &settings, windowHost.display.parent);
    }
}

static bool listed(const library::Store &store, const QString &key)
{
    return store.recentIndex().recentBook(key) != nullptr;
}

void ReaderLifecycleController::enableRecentBooks(
        library::Store &store, std::function<bool(const QString &)> canOpenLocked)
{
    if (!reading() || !window_ || store.profileDirectory() != paths.directory)
        return;
    const QPointer<library::Store> shelf(&store);
    const QPointer<ReaderLifecycleController> guard(this);
    // An embedded window can now outlive the book that requested the row.
    const auto active = [guard, shelf, reader = window_,
                         source = std::weak_ptr<SourceLease>(lease)] {
        return guard && shelf && reader && guard->window_ == reader && guard->reading()
                && source.lock() == guard->lease && !guard->switchingBooks() && !reader->asleep()
                && reader->recentBooksEnabled();
    };
    const auto key = currentSourceKey.isEmpty() ? current : currentSourceKey;

    struct Selection
    {
        QStringList offered;
        QVector<ReaderWindow::RecentBook> cached;
        int capacity = 0;
        quint64 revision = 0;
        quint64 request = 0;
        ReaderWindow::RecentBooksReady waiting;
        bool checking = false;
    };

    const auto selection = std::make_shared<Selection>();
    window_->cancelRecentBooks = [selection, shelf] {
        if (shelf)
            shelf->cancelRecentBooks();
        ++selection->request;
        selection->waiting = {};
        selection->offered.clear();
        selection->checking = false;
    };
    window_->recentBooks = [active, guard, shelf, key,
                            selection](int capacity, ReaderWindow::RecentBooksReady ready) {
        // A lookup without a reply prepares the row. It must never replace a
        // request from the drawer or clear the choices already on screen.
        if (!ready) {
            if (selection->waiting || !selection->offered.isEmpty())
                return;
            ready = [](const auto &) { };
        }
        if (!active() || selection->checking) {
            ready({});
            return;
        }
        selection->offered.clear();
        const auto revision = shelf->indexRevision();
        if (selection->waiting && selection->capacity == capacity
            && selection->revision == revision) {
            // A tap while covers are being prepared joins that request.
            selection->waiting = std::move(ready);
            return;
        }
        const auto request = ++selection->request;
        if (!selection->cached.isEmpty() && selection->capacity == capacity
            && selection->revision == revision && guard->window_->canReload()) {
            for (const auto &book : selection->cached)
                selection->offered.append(book.key);
            ready(selection->cached);
            return;
        }
        selection->cached.clear();
        selection->capacity = capacity;
        selection->revision = revision;
        selection->waiting = std::move(ready);
        shelf->checkRecentBooks(key, {}, capacity, [=](const auto &keys, bool cacheable) {
            if (request != selection->request)
                return;
            auto reply = std::exchange(selection->waiting, {});
            if (!active() || !guard->window_->canReload())
                return;
            QVector<ReaderWindow::RecentBook> choices;
            for (const auto &entry : keys) {
                const auto &candidate = entry.first;
                const auto &index = shelf->recentIndex();
                const auto *book = index.recentBook(candidate);
                if (!book)
                    continue;
                selection->offered.append(candidate);
                choices.append({ book->key, book->displayTitle(), entry.second,
                                 index.recentOnly.contains(candidate) });
            }
            if (cacheable && revision == shelf->indexRevision()) {
                selection->cached = choices;
            }
            reply(choices);
        });
    };
    window_->removeRecentBook = [active, shelf, selection](const QString &target) {
        if (active() && !selection->checking && selection->offered.removeAll(target))
            shelf->removeFromRecent(target);
    };
    window_->openRecentBook = [active, guard, shelf, key, selection,
                               canOpenLocked](const QString &target) {
        if (!active() || selection->checking || !guard->window_->canReload()
            || !selection->offered.contains(target) || !listed(*shelf, target))
            return false;
        selection->checking = true;
        const auto request = ++selection->request;
        shelf->checkRecentBooks(key, target, 1, [=](const auto &keys, bool) {
            if (request != selection->request)
                return;
            selection->checking = false;
            if (!active() || !guard->window_->canReload())
                return;
            const auto &index = shelf->recentIndex();
            const auto *book = index.recentBook(target);
            if (keys.isEmpty() || !book
                || (index.recentOnly.contains(target)
                    && (!canOpenLocked || !canOpenLocked(book->nativeId)))) {
                selection->offered.removeAll(target);
                selection->cached.clear();
                if (guard->window_->recentBookUnavailable)
                    guard->window_->recentBookUnavailable();
                return;
            }
            // A reload that was stopped earlier must not win from this choice.
            guard->cancelReload();
            // The interactive exit can still be cancelled at a save prompt.
            guard->recentTarget = target;
            guard->recentStore = shelf;
            guard->window_->close();
        });
        return true;
    };
}

QString ReaderLifecycleController::takeRecentBook(const library::Store &store)
{
    auto key = std::exchange(recentTarget, {});
    if (key.isEmpty() || !idle() || store.profileDirectory() != paths.directory
        || !listed(store, key))
        return {};
    return key;
}

bool ReaderLifecycleController::reload(QSize pixels)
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

void ReaderLifecycleController::cancelReload()
{
    pending = {};
}

void ReaderLifecycleController::close()
{
    requestClose(CloseReason::Interactive);
}

void ReaderLifecycleController::closeForShutdown()
{
    requestClose(CloseReason::Shutdown);
}

void ReaderLifecycleController::requestClose(CloseReason reason)
{
    // Even an idle Library may have a worker preparing fonts.
    // Complete the release barrier before reporting that storage is available.
    const bool drain = idle() && preparedFonts && reason != CloseReason::Interactive;
    if (reason != CloseReason::Interactive || idle())
        discardPreparedFonts();
    recentTarget.clear();
    pending = {};
    kept.reset();
    keptPath.clear();
    if (drain) {
        phase = Phase::Releasing;
        release();
    } else if (idle())
        emit closed();
    else
        retire(reason);
}

void ReaderLifecycleController::notifyRetirement()
{
    if (std::exchange(retirementNotified, true))
        return;
    emit retiring();
}

void ReaderLifecycleController::retire(CloseReason reason)
{
    // The old reader is already gone. A new open or Back can replace the
    // pending selection without waiting for a document provider.
    if (phase == Phase::CheckingRecent) {
        if (recentStore)
            recentStore->cancelRecentBooks();
        if (reason == CloseReason::Interactive) {
            finishRelease();
        } else {
            // A shutdown can supersede an interactive close after the first drain.
            phase = Phase::Releasing;
            release();
        }
        return;
    }
    // USB and shutdown can replace an interactive Retry prompt. Once the
    // firmware owns the close, later requests share its original deadline.
    const bool forced = reason != CloseReason::Interactive;
    if (phase == Phase::Releasing || (phase == Phase::Closing && (!forced || !window_)))
        return;
    const bool save = phase == Phase::Reading || phase == Phase::Closing;
    const auto next = forced ? Phase::Releasing : Phase::Closing;
    phase = next;
    QPointer<ReaderLifecycleController> guard(this);
    notifyRetirement();
    if (!guard || phase != next)
        return;
    if (!save || !window_) {
        release();
        return;
    }
    const auto done = [guard] {
        if (guard && guard->window_)
            guard->release();
    };
    if (reason == CloseReason::Usb)
        window_->prepareUsb(done, true);
    else
        window_->prepareShutdown(done, forced);
}

void ReaderLifecycleController::release()
{
    if (phase != Phase::Closing || !window_)
        discardPreparedFonts();
    if (lease)
        lease->cancel();
    if (auto *window = window_.data()) {
        window->finished = {};
        // Removing child widgets sends events through the host's application filter.
        window_.clear();
        // A persistent host page owns its hidden controls between books. Drop
        // the book before draining its engine, also on a switch from Home.
        auto *page = window->parentWidget();
        if (phase == Phase::Closing && page && window->park(page))
            window->releaseBook();
        else
            delete window;
    }
    opening.reset();
    openingDiagnostics.reset();
    ++activeDrains;
    QPointer<ReaderLifecycleController> guard(this);
    ReaderSession::drain([guard] {
        if (!guard)
            return;
        releaseResourceConnections([guard] {
            if (!guard)
                return;
            if (--guard->activeDrains > 0)
                return;
            guard->lease.reset();
            guard->current.clear();
            if (!guard->recentStore)
                guard->recentTarget.clear();
            if (!guard->switchingBooks()) {
                guard->finishRelease();
                return;
            }
            guard->phase = Phase::CheckingRecent;
            guard->recentStore->checkRecentBooks({}, guard->recentTarget, 1,
                                                 [guard](const auto &keys, bool) {
                                                     if (!guard)
                                                         return;
                                                     if (keys.isEmpty() || !guard->recentStore)
                                                         guard->recentTarget.clear();
                                                     guard->finishRelease();
                                                 });
        });
    });
}

void ReaderLifecycleController::finishRelease()
{
    // USB or shutdown can start another drain while a recent-book save is
    // pending. Whichever finishes last must report the close exactly once.
    if (activeDrains > 0 || recentWait.waiting())
        return;
    if (!recentWriter.idle()) {
        recentWait.after([this] { finishRelease(); });
        return;
    }
    recentStore.clear();
    phase = Phase::Idle;
    reportBookClose(std::exchange(closing, {}));
    if (!pending.path.isEmpty())
        begin(std::exchange(pending, {}));
    else
        emit closed();
}
} // namespace kobalt
