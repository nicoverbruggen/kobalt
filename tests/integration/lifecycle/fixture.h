#pragma once

#include "app/reader/settings/sleep_editor.h"
#include "platform/api/reader_refresh.h"
#include "platform/api/reader_root.h"
#include "library/cover_thumbnails.h"
#include "app/reader/annotations/annotation_exporter.h"
#include "app/reader/panels/search_panel.h"
#include <QVariant>
#include <QSqlQuery>
#include "storage/annotation_database.h"
#include "storage/record_writer.h"
#include "storage/highlight_store.h"
#include "storage/sleep_snapshot.h"
#include "settings/session_timeout.h"
#include "hosts/kobo/common/last_read_book.h"
#include "hosts/kobo/common/reader_coordinator.h"
#include "hosts/kobo/common/sync_exclusion.h"
#include "hosts/kobo/common/browser_handoff.h"
#include "support/paint_regions.h"
#include <QElapsedTimer>
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "app/reader_interface.h"
#include "app/reader/settings/sleep_gallery.h"
#include "app/reader_window.h"
#include "ui/controls/page_scrubber.h"
#include <QtGui/private/qeventpoint_p.h>
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "app/reader/views/reading_page.h"
#include "render/page_content.h"
#include "app/reader/annotations/bookmark_list.h"
#include "app/reader/settings/appearance_preview.h"
#include "app/reader/settings/settings_panel.h"
#include "support/strings.h"
#include "app/reader/views/kosync_notice.h"
#include "app/reader/views/sync_choice.h"
#include "app/reader/views/image_viewer.h"
#include "app/reader/sleep/sleep_screen.h"
#include "hosts/shared/canvas.h"
#include "hosts/desktop/services.h"
#include "hosts/kobo/common/engine_positions.h"
#include "platform/api/reader_orientation.h"
#include "publication/local_resources.h"
#include "publication/native_resources.h"
#include "reading/appearance_settings.h"
#include "reading/reading_book.h"
#include "support/reading_density.h"
#include "render/sleep_frame.h"
#include "reading/reader_session.h"
#include "reading/rendering_mode.h"
#include "reading/style_sample.h"
#include "sync/kosync.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include <QLocale>
#include "engine/engine_activity.h"
#include "engine/engine_worker.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "app/messages/recovery_message.h"
#include "app/messages/benchmark_message.h"
#include "support/reader_inputs.h"
#include "support/book_fixtures.h"
#include "support/engine_fixtures.h"
#include "support/host_presentation.h"
#include "support/input_clock.h"
#include "support/kosync_reply.h"
#include "support/reading_bridge_fixture.h"
#include "support/percentage_text.h"

#include <QApplication>
#include <QBuffer>
#include <QTcpServer>
#include <QSslConfiguration>
#include <QSslCertificate>
#include <QTcpSocket>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QLabel>
#include <QLineEdit>
#include <QTextEdit>
#include <QIntValidator>
#ifndef KOBALT_NO_SENSORS
#  include <QOrientationSensor>
#endif
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScreen>
#include <qpa/qwindowsysteminterface.h>
#ifndef KOBALT_NO_SENSORS
#  include <QSensorBackend>
#  include <QSensorManager>
#endif
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSlider>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QStyle>
#include <QTemporaryDir>
#include <QSettings>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QTime>
#include <QTimeZone>
#include <QUrl>
#include <QCryptographicHash>
#include <QtEndian>
#include <atomic>
#include <utility>
#include <zlib.h>

#ifndef KOBALT_NO_SENSORS
namespace kobalt::test {
class Backend : public QSensorBackend
{
public:
    QOrientationReading reading;
    quint64 timestamp = 0;

    explicit Backend(QSensor *sensor) : QSensorBackend(sensor) { setReading(&reading); }

    void start() override { }

    void stop() override { }

    void sample(QOrientationReading::Orientation value)
    {
        reading.setOrientation(value);
        reading.setTimestamp(++timestamp);
        newReadingAvailable();
    }
};

class Factory : public QSensorBackendFactory
{
public:
    Backend *backend = nullptr;

    QSensorBackend *createBackend(QSensor *sensor) override
    {
        return backend = new Backend(sensor);
    }
};

struct SensorRegistration
{
    explicit SensorRegistration(const QByteArray &id, Factory *factory) : id(id)
    {
        QSensorManager::registerBackend(QOrientationSensor::sensorType, id, factory);
    }

    ~SensorRegistration() { QSensorManager::unregisterBackend(QOrientationSensor::sensorType, id); }

    SensorRegistration(const SensorRegistration &) = delete;
    SensorRegistration &operator=(const SensorRegistration &) = delete;
    const QByteArray id;
};
} // namespace kobalt::test

#endif

using namespace kobalt;
using test::PaintRegions;

namespace lifecycle {
struct SyncNetworkState
{
    bool connected = false, interactive = false;
    int requests = 0, cancellations = 0, releases = 0;
    std::function<void(bool)> completed;
};

class TestSyncNetwork final : public SyncNetwork
{
public:
    explicit TestSyncNetwork(std::shared_ptr<SyncNetworkState> state) : state(std::move(state)) { }

    bool connected() const override { return state->connected; }

    void prepare(bool interactive, std::function<void(bool)> done) override
    {
        ++state->requests;
        state->interactive = interactive;
        state->completed = std::move(done);
    }

    void cancel() override
    {
        if (state->completed)
            ++state->cancellations;
        state->completed = {};
    }

    void release() override { ++state->releases; }

private:
    std::shared_ptr<SyncNetworkState> state;
};

// Answers the reader's KOSync requests without a server: no remote progress
// for a GET, and the uploaded document for a PUT. While `hold` is set, new
// replies wait in `held` until the test finishes them.
struct KosyncHttpState
{
    int requests = 0, uploads = 0;
    int readStatus = 200, uploadStatus = 200;
    QByteArray readBody = "{}";
    QByteArray uploadBody, discoveryPage, bookmarkProbe;
    QJsonObject lastUpload;
    QString lastUploadPath;
    QNetworkRequest lastAuthentication;
    bool hold = false;
    QList<QPointer<test::KosyncReply>> held;
};

class KosyncHttp final : public QNetworkAccessManager
{
public:
    explicit KosyncHttp(std::shared_ptr<KosyncHttpState> state) : state(std::move(state)) { }

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *data) override
    {
        if (request.rawHeader("Accept") == "text/html") {
            if (request.url().path() == "/" && !state->discoveryPage.isEmpty())
                return new test::KosyncReply(request, state->discoveryPage, 200,
                                             QNetworkReply::NoError, this);
            return new test::KosyncReply(request, {}, 404, QNetworkReply::ContentNotFoundError,
                                         this);
        }
        if (request.url().path().endsWith("/api/v1/bookmarks/" + QString(32, '0'))) {
            return new test::KosyncReply(request, state->bookmarkProbe,
                                         state->bookmarkProbe.isEmpty() ? 404 : 200,
                                         QNetworkReply::NoError, this);
        }
        ++state->requests;
        if (request.url().path().endsWith("/users/auth"))
            state->lastAuthentication = request;
        QByteArray body = state->readBody;
        if (operation == PutOperation) {
            ++state->uploads;
            const auto upload =
                    QJsonDocument::fromJson(data ? data->readAll() : QByteArray()).object();
            state->lastUpload = upload;
            state->lastUploadPath = request.url().path();
            body = QJsonDocument(QJsonObject{ { "document", upload.value("document") },
                                              { "timestamp", 1 } })
                           .toJson(QJsonDocument::Compact);
            if (!state->uploadBody.isEmpty())
                body = state->uploadBody;
        }
        auto *reply = new test::KosyncReply(
                request, body, operation == PutOperation ? state->uploadStatus : state->readStatus,
                operation != PutOperation && state->readStatus == 404
                        ? QNetworkReply::ContentNotFoundError
                        : QNetworkReply::NoError,
                this, state->hold);
        if (state->hold)
            state->held.append(reply);
        return reply;
    }

private:
    std::shared_ptr<KosyncHttpState> state;
};

// Observe queued reply delivery without delaying the worker or sleeping.
class NativeTestApplication final : public QApplication
{
public:
    using QApplication::QApplication;
    std::function<void(QObject *, QEvent *)> beforeEvent, afterEvent;

    bool notify(QObject *object, QEvent *event) override
    {
        const auto before = beforeEvent;
        if (before)
            before(object, event);
        mainthread::EventDelivery delivery;
        const bool handled = QApplication::notify(object, event);
        const auto after = afterEvent;
        if (after)
            after(object, event);
        return handled;
    }
};

inline const QSize nativeSize(1264, 1680);
inline EngineFontInputs testFonts;
inline QString testPlaceholder;
inline QString profile;
inline QString textBook;
inline std::atomic_bool delayShutdownEncoding{ false }, releaseShutdownEncoding{ false },
        shutdownEncodingReturned{ false };

// A delayed encoding holds the engine worker until the test releases it, so
// the mapping outlasts the reader's deadline without a fixed sleep. The bound
// keeps a failed test from holding the worker for good.
QString shutdownPosition(const Engine &model, QString *error);

bool prepareTextBook(const QString &directory);
QString coverBook();

QDateTime testLocalTime(int milliseconds);

storage::Paths testPaths();

QString fixture();

// Compose real publication, session, book and window objects. Keeping the session
// handle here permits deterministic worker cancellation and failed-apply tests
// without exposing the reader's private implementation or copying its controller.
class ReaderFixture final : public QObject
{
    Q_OBJECT
public:
    ReaderFixture(storage::Paths paths, EngineFontInputs fonts, QString placeholder)
        : paths(std::move(paths)),
          fonts(std::move(fonts)),
          placeholder(std::move(placeholder)),
          orientation(nullptr, [](Qt::ScreenOrientation) { })
    {
    }

    ~ReaderFixture() override
    {
        shutdown();
        if (!QTest::qWaitFor([this] { return idle(); }, 10000))
            qFatal("Reader lifecycle fixture did not drain");
    }

    ReaderWindow *window() const { return window_; }

    ReaderSession *session() const { return session_; }

    ReadingBook *book() const { return book_; }

    bool idle() const { return !active; }

    ReaderOrientation *rotation = nullptr;
    std::shared_ptr<test::HostProgress> progress;
    PositionCodec positions;
    bool importHostProgress = false;
    bool benchmarkTypography = false;
    ReadingHistory::UtcClock utc;
    ReadingTimer::Clock readingClock;
    std::function<void(ReaderHostServices &)> configureServices;
    std::function<ResourceFactory(std::shared_ptr<SourceLease>)> resources;

    void open(const QString &path, QSize size = nativeSize,
              std::unique_ptr<ReaderSession> kept = {})
    {
        Q_ASSERT(idle());
        source = native::openLocalPublication(path);
        if (!source) {
            emit failed("Cannot open local publication");
            return;
        }
        active = true;
        lease = std::make_shared<SourceLease>();
        const auto identity = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString();
        const auto statePath = paths.bookState(identity);
        auto saved = storage::readBookState(paths, identity, statePath).object;
        const auto preferences =
                appearance::readerPreferences(storage::readJson(paths.preferences()), saved);
        saved["dark_mode"] = preferences.value("dark_mode").toBool();
        saved["bold_reading"] = preferences.value("bold_reading").toString("off");
        for (const auto *key : appearance::normalizationKeys)
            saved[key] = appearance::normalizationSettings(preferences).value(key);
        (rotation ? rotation : &orientation)->configure(preferences);
        opening = kept ? std::move(kept) : std::make_unique<ReaderSession>(fonts, placeholder);
        session_ = opening.get();
        OpenRequest request{
            identity, path,  readerInterface().readingViewport(size, preferences),   saved,
            {},       lease, resources ? resources(lease) : source->resources(lease)
        };
        opening->setScreenSize(size);
        request.appearanceDefaults = appearance::bookDefaults(preferences, opening->marginLimit());
        request.positions = positions;
        if (benchmarkTypography)
            request.temporaryAppearance = appearance::benchmarkTypography();
        if (importHostProgress) {
            const auto baseline =
                    ReadingProgress::fromJson(saved.value("nickel_progress").toObject());
            if (preferNativeProgress(progress->current, baseline)
                || nickel::retryLegacyCfi(progress->current, baseline, saved)) {
                request.localFallbackPosition = request.saved.take("position").toString();
                request.platformLocation = progress->current.location;
            }
        }
        session_->open(
                std::move(request),
                [this, identity, statePath, size](OpeningResult outcome) {
                    if (closing)
                        return;
                    if (!outcome.ready()) {
                        emit failed("Cannot prepare publication");
                        shutdown();
                        return;
                    }
                    const auto hash = session_->sourceHash();
                    const auto baseline = progress ? progress->current : ReadingProgress{};
                    auto book = std::make_unique<ReadingBook>(
                            std::move(opening), statePath, paths, identity, hash,
                            progress ? test::hostReadingBridge(progress) : nullptr, baseline,
                            baseline, QString(), utc, readingClock);
                    book_ = book.get();
                    auto services = desktop::readerHostServices();
                    services.display.desktopUi = false;
                    services.lifecycle.suspended = [] { return false; };
                    services.lifecycle.clock = [] { return QStringLiteral("09:00"); };
                    services.integrations.openBrowser = [](const QUrl &, QWidget *, BrowserMode) {
                        return false;
                    };
                    services.lifecycle.inputMilliseconds = test::inputMilliseconds;
                    if (configureServices)
                        configureServices(services);
                    window_ =
                            createReaderWindow(std::move(book), rotation ? rotation : &orientation,
                                               std::move(services));
                    window_->setAttribute(Qt::WA_DeleteOnClose, false);
                    window_->setWindowFlags(Qt::Widget);
                    window_->setWindowModality(Qt::NonModal);
                    window_->resize(size);
                    window_->finished = [this](std::unique_ptr<ReaderSession>) {
                        QTimer::singleShot(0, this, [this] { shutdown(); });
                    };
                    emit opened();
                },
                {}, {}, [this] { emit reused(); });
    }

    void releaseParkedReader()
    {
        window_->releaseBook();
        window_.clear();
        book_ = nullptr;
        retire();
    }

    void shutdown(bool usb = false)
    {
        if (!active || closing)
            return;
        closing = true;
        // Release injected save failures before fixture cleanup. The real USB
        // barrier deliberately refuses to dispose a reader with failed saves.
        if (progress) {
            progress->failWrite = progress->writeBlocked = progress->holdFinish =
                    progress->failFinish = false;
            progress->completeFinish(true);
        }
        if (window_ && usb)
            window_->prepareUsb([this] { retire(); }, true);
        else if (window_)
            window_->prepareShutdown([this] { retire(); });
        else
            retire();
    }

signals:
    void reused();
    void opened();
    void closed();
    void failed(QString error);

private:
    void retire()
    {
        if (lease)
            lease->cancel();
        if (window_) {
            window_->finished = {};
            delete window_.data();
            book_ = nullptr;
        }
        opening.reset();
        ReaderSession::drain([this] {
            source.reset();
            releaseResourceConnections([this] {
                lease.reset();
                active = closing = false;
                emit closed();
            });
        });
    }

    storage::Paths paths;
    EngineFontInputs fonts;
    QString placeholder;
    ReaderOrientation orientation;
    std::unique_ptr<native::PublicationEndpoint> source;
    std::shared_ptr<SourceLease> lease;
    std::unique_ptr<ReaderSession> opening;
    QPointer<ReaderSession> session_;
    ReadingBook *book_ = nullptr;
    QPointer<ReaderWindow> window_;
    bool active = false, closing = false;
};

// These tests need the completed layout, not the delay before Hybrid starts it.
[[nodiscard]] inline auto skipPaginationQuietPeriod()
{
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    return qScopeGuard([quiet] { renderingMode::setBuildQuietMilliseconds(quiet); });
}

struct CloseHost
{
    ReaderFixture &host;

    ~CloseHost()
    {
        host.shutdown();
        if (!QTest::qWaitFor([this] { return host.idle(); }, 10000))
            qFatal("Reader lifecycle test did not drain");
    }
};

// The reader's armed timers apart from its minute clock: repeating timers and
// single-shot timers due within a minute. The follow-up work after a turn or
// an opening uses such timers and ends on its own. A test that proves that
// nothing more happens waits for this list to empty instead of for a time.
QStringList activeReaderTimers(ReaderWindow *window);

// Runs the reader's armed sync deadline now instead of waiting for it.
// Returns false when no single-shot deadline with this interval is armed: 10 s
// for a sync, 2 s for the final sync at close or sleep.
bool runKosyncDeadline(ReaderWindow *window, int interval = 10000);

// The position-mapping deadline of the reader's shutdown request:
// a single-shot 2 s timer. Returns nullptr when there is not exactly one.
QTimer *transitionMappingDeadline(ReaderWindow *window);

class Canvas final : public shell::WidgetCanvas
{
public:
    Canvas(ReaderWindow *reader, QSize size) : WidgetCanvas(nullptr)
    {
        reader->setFixedSize(size);
        setContent(reader);
        setSceneRect(QRectF(QPointF(), size));
    }

    QWidget *surface() const { return content; }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        WidgetCanvas::resizeEvent(event);
        fitInView(sceneRect(), Qt::KeepAspectRatio);
    }
};

// A panel that the reader builds on first use counts as hidden until then.
bool panelVisible(QWidget *window, const char *name);

bool clickAt(Canvas &canvas, QPoint point);

bool click(Canvas &canvas, QWidget *widget);

QWidget *openSettings(ReaderFixture &host, const char *section = nullptr);

// Visit Sync so its status and actions can be observed while the book is read.
bool buildKosyncPage(ReaderFixture &host);

QPushButton *sizeStep(ReaderFixture &host);

QJsonObject inspectReader(ReaderFixture &host);

int sliderX(const QSlider *slider, int value);

// One continuous press, move and release through the window, as a finger
// drag arrives on the device. Events go through Qt's grab and enabled checks.
void drag(Canvas &canvas, QSlider *slider, int from, int to,
          const std::function<void()> &moved = {});

// The same gesture by track position, for sliders whose stops are evenly
// spaced rather than proportional to their values.
void dragAcross(Canvas &canvas, QSlider *slider, qreal from, qreal to,
                const std::function<void()> &moved = {});

} // namespace lifecycle
