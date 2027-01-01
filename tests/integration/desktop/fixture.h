#pragma once

#include "render/image_damage.h"
#include "platform/api/reader_refresh.h"
#include "reading/header_footer.h"
#include "support/host_presentation.h"
#include "platform/posix/diagnostics.h"
#include "hosts/kobo/common/browser_handoff.h"
#include "app/reader/annotations/annotation_exporter.h"
#include "app/reader/activity/activity_view.h"
#include "storage/record_writer.h"
#include "tools/scenario/files.h"
#include <QStatusBar>
#include <QSlider>
#include <QWheelEvent>
#include <QScrollBar>
#include <QScrollArea>
#include <QtGui/private/qeventpoint_p.h>
#include "ui/controls/rows/list_header.h"
#include <future>
#include <initializer_list>
#include "ui/controls/keyboard.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include "app/reader/views/reading_page.h"
#include "app/reader/settings/appearance_preview.h"
#include "render/page_content.h"
#include "render/page_refresh_regions.h"
#include "app/reader/views/kosync_notice.h"
#include "app/reader/views/sync_choice.h"
#include "hosts/desktop/window.h"
#include <QVariantAnimation>
#include "hosts/desktop/engine_monitor.h"
#include "engine/engine_worker.h"
#include "reading/style_sample.h"
#include "reading/swipe_limits.h"
#include <QTableWidget>
#include <QResizeEvent>
#include "hosts/desktop/services.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "hosts/shared/start_screen.h"
#include "assets/font_catalog.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "hosts/shared/window_geometry.h"
#include <QStackedLayout>
#include <QProgressBar>
#include "hosts/android/boox_frame_queue.h"
#include "hosts/android/light.h"
#include "app/library/library_view.h"
#include "library/library_store.h"
#include "library/book_metadata.h"
#include "support/reading_density.h"
#include "reading/appearance_settings.h"
#include "settings/text_presets.h"
#include "reading/rendering_mode.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "storage/reading_history.h"
#include "storage/annotation_database.h"
#include <QSqlQuery>
#include <QSqlDatabase>
#include "storage/bookmark_store.h"
#include "storage/highlight_store.h"
#include "publication/zip_resource.h"
#include "support/book_fixtures.h"
#include "support/engine_fixtures.h"
#include "support/font_fixtures.h"
#include "support/input_clock.h"
#include "support/kosync_reply.h"
#include <QNetworkAccessManager>
#include "support/literary_book.h"
#include "support/epub_fixture.h"
#include "support/screenshot_gallery.h"
#include "support/hostile_host.h"
#include "hosts/kobo/common/native_font_scale.h"
#include "hosts/pocketbook/integration.h"
#include "support/screenshot_runner.h"
#include "support/percentage_text.h"
#include "engine/blaze/adapter/engine_document.h"
#include "ui/controls/page_scrubber.h"
#include "ui/controls/loading.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/annotations/bookmark_list.h"
#include "app/reader/panels/search_panel.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/dialogs/text_size_dialog.h"
#include "ui/controls/paged_text.h"
#include <lvtinydom.h>

#include <algorithm>
#include <QApplication>
#include <QAccessible>
#include <csignal>
#include <cerrno>
#include <QAction>
#include <QMenu>
#include <QMessageBox>
#include <QCheckBox>
#include <QBuffer>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGraphicsView>
#include <QLabel>
#include "app/reader/sleep/sleep_screen.h"
#include <QLineEdit>
#include <QTextEdit>
#include <QIntValidator>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QPainter>
#include <QSaveFile>
#include <QSignalSpy>
#include <QSignalBlocker>
#include <QSet>
#include <QStyleHints>
#include <QMutex>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>
#include <cstdlib>
#include <tuple>
#include <QTimer>
#include <QTimerEvent>

#include "storage/saved_words.h"
#include "engine/engine_activity.h"
#include "support/qt_compat.h"
#include <QScopeGuard>
#include <QSemaphore>
#include <QThread>
#include <atomic>
#include <memory>
#include <optional>

using namespace kobalt;

namespace desktop_tests {
inline AssetBundle *assets;
inline FontCopies *copies;
inline const QString book = QStringLiteral(KOBALT_TEST_BOOK);
inline QString captureDirectory;
inline QJsonArray captures;
inline QJsonObject captureBook;
// Scenes a scene-filtered gallery worker captures; empty captures every scene.
inline QStringList captureOnly;

EngineFontInputs fixtureFonts(QString sideloadDirectory = {});

QString fixturePlaceholder();

class BlockedFile
{
public:
    explicit BlockedFile(QString path) : path(std::move(path)), backup(this->path + ".saved")
    {
        // Kobalt keeps the profile database open. Close it so the next
        // operation meets the blocked path, as it would after USB export.
        storage::closeProfile();
        moved = QFile::rename(this->path, backup);
        blocked = moved && QDir().mkdir(this->path);
    }

    ~BlockedFile() { restore(); }

    bool active() const { return blocked; }

    bool restore()
    {
        if (blocked && !QDir().rmdir(path))
            return false;
        blocked = false;
        if (moved && !QFile::rename(backup, path))
            return false;
        moved = false;
        return true;
    }

private:
    QString path, backup;
    bool moved = false, blocked = false;
};

using test::writeBook;

test::BookFiles columnPairsBook(int before);

bool createBook(const QString &directory, const QString &filename = "text.epub");

// Gallery rows named "-large" capture the light theme with 125% interface
// text, as Large Print or a system font size sets it.
// Copies an EPUB as a different book with the same pages. An exact copy would start
// with the saved record of the original.
bool copyAsOtherBook(const QString &from, const QString &to);
bool largeTextVariant();

// Exercise the reader's production light handlers without platform hardware.
// Defines every word, so lookups reach My Words without an installed dictionary.
class DefiningDictionary final : public DictionaryService
{
public:
    QVector<DictionaryChoice> choices() const override
    {
        return { { "fixture", "English fixture", "en", true } };
    }

    bool select(const QString &, const QString &, QString *) override { return true; }

    DictionaryResult lookup(const QString &, const QString &word) override
    {
        DictionaryResult result;
        result.word = word;
        result.received = result.restored = true;
        result.dictionary = "English fixture";
        result.dictionaryId = "fixture";
        // A name from the book has no entry.
        if (word != "Kaladin")
            result.html = "<p><b>" + word.toHtmlEscaped()
                    + "</b> A word the test dictionary defines.</p>";
        return result;
    }
};

void defineEveryWord(ReaderHostServices &services);

struct GestureLightState
{
    bool available = true, warmthSupported = true, failChanges = false, active = false;
    bool warmthScheduleSupported = true;
    bool automatic = true, originalAutomatic = true;
    int brightness = 40, warmth = 30, maximumWarmth = 100, changes = 0;
    // Hosts with coarse brightness levels round to a multiple of this.
    int brightnessStep = 1;
    int savedBrightness = -1, savedWarmth = -1, initialBrightness = 40;
};

class GestureLight final : public LightControls
{
public:
    explicit GestureLight(std::shared_ptr<GestureLightState> state) : state(std::move(state)) { }

    bool initialize() override { return state->available; }

    bool hasWarmth() const override { return state->warmthSupported; }

    int warmth() const override { return state->warmth; }

    int warmthMinimum() const override { return 0; }

    int warmthMaximum() const override { return state->maximumWarmth; }

    int warmthStep() const override { return 1; }

    bool hasAutomaticWarmth() const override
    {
        return hasWarmth() && state->warmthScheduleSupported;
    }

    bool automaticWarmth() const override { return state->automatic; }

    int setWarmth(int value) override
    {
        ++state->changes;
        if (state->failChanges)
            return -1;
        state->automatic = false;
        return state->warmth = value;
    }

    bool saveWarmth() override
    {
        state->savedWarmth = state->warmth;
        return true;
    }

    bool setAutomaticWarmth(bool value) override
    {
        state->automatic = value;
        return true;
    }

    bool beginGesture() override
    {
        if (!initialize())
            return false;
        state->active = true;
        state->initialBrightness = state->brightness;
        return true;
    }

    int setGestureLevel(int value) override
    {
        ++state->changes;
        if (state->failChanges || value < 0 || value > 100)
            return -1;
        const int step = qMax(1, state->brightnessStep);
        return state->brightness = qBound(0, qRound(double(value) / step) * step, 100);
    }

    void finishGesture(bool save) override
    {
        if (save)
            state->savedBrightness = state->brightness;
        else
            state->brightness = state->initialBrightness;
        state->active = false;
    }

    int brightness() const override { return state->brightness; }

    int brightnessStep() const override { return state->brightnessStep; }

    bool gesturing() const override { return state->active; }

private:
    std::shared_ptr<GestureLightState> state;
};

class LightFeedbackEvents final : public QObject
{
public:
    explicit LightFeedbackEvents(QWidget *reader, QWidget *notice) : notice(notice)
    {
        reader->installEventFilter(this);
        notice->installEventFilter(this);
    }

    int shows = 0, hides = 0, flashes = 0;
    qint64 lastVisibleMilliseconds = 0;

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == notice) {
            if (event->type() == QEvent::Show) {
                ++shows;
                visibleTime.start();
            } else if (event->type() == QEvent::Hide) {
                ++hides;
                lastVisibleMilliseconds = visibleTime.isValid() ? visibleTime.elapsed() : 0;
            }
        } else if (platform::RefreshHintChange::is(event, platform::RefreshHint::Cleanup)
                   && platform::screenCleanupPending(static_cast<QWidget *>(object))) {
            ++flashes;
        }
        return false;
    }

private:
    QWidget *notice;
    QElapsedTimer visibleTime;
};

// Supplies controlled progress to the production reader without an external account.
class ChoiceProgressHttp final : public QNetworkAccessManager
{
public:
    explicit ChoiceProgressHttp(std::shared_ptr<QByteArray> body) : body(std::move(body)) { }

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *) override
    {
        return new test::KosyncReply(request, *body, operation == GetOperation ? 200 : 500,
                                     QNetworkReply::NoError, this);
    }

private:
    std::shared_ptr<QByteArray> body;
};

// Activity's today in every fixture. Captures and checks use this date.
inline const QDate activityToday(2026, 11, 14);

// Deliver the timeout before a queued short release.
inline void latePageTap(QWidget *page, QPoint point)
{
    QTest::mousePress(page, Qt::LeftButton, Qt::NoModifier, point);
    auto *timer = page->findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(timer && timer->isActive());
    QTimerEvent event(timer->id());
    QCoreApplication::sendEvent(timer, &event);
    QTest::lastMouseTimestamp += 85;
    QTest::mouseRelease(page, Qt::LeftButton, Qt::NoModifier, point);
}

// For setup gestures, deliver the armed hold timer's event before releasing the mouse.
// Leave non-default durations to the tests that exercise the long-press setting.
inline void finishPageHold(QWidget *page)
{
    auto *timer = page->findChild<QTimer *>("readingPageHoldTimer");
    if (!timer || !timer->isActive() || !timer->isSingleShot()
        || timer->interval() != ui::metrics::lookup::holdMilliseconds)
        return;
    // QTest uses its own clock. Advance it by the same interval as the timer.
    QTest::lastMouseTimestamp += timer->interval();
    QTimerEvent event(timer->id());
    QCoreApplication::sendEvent(timer, &event);
}

struct Fixture
{
    QTemporaryDir directory{ QDir::tempPath() + "/kobalt-profile-XXXXXX" };
    storage::Paths paths{ directory.path() };
    bool prepared = false;
    std::atomic_int clockReads{ 0 };
    const EngineFontInputs fontInputs;
    desktop::Window window;

    // `library` fills the profile with a synthetic library; `reading` marks one book in progress.
    explicit Fixture(bool dark = false, bool variableFont = false, bool library = false,
                     bool reading = true, bool annotationExports = false,
                     bool readerSettings = false,
                     std::function<void(ReaderHostServices &)> configure = {},
                     QString fontDirectory = {}, bool recentBooks = false)
        : fontInputs(fixtureFonts(variableFont ? directory.path() + "/fonts"
                                               : std::move(fontDirectory))),
          window(
                  prepare(dark, variableFont, library, reading, recentBooks), fontInputs,
                  fixturePlaceholder(),
                  [this] {
                      ++clockReads;
                      return QStringLiteral("09:00");
                  },
                  [this, annotationExports, readerSettings,
                   configure](ReaderHostServices &services) {
                      if (annotationExports)
                          services.integrations.annotationExporter = [this](QWidget *reader) {
                              return reader::directoryAnnotationExporter(
                                      reader, paths.directory + "/Kobalt/Annotations",
                                      platform::writeLocalExport, paths.directory);
                          };
                      // Dictionary management belongs to application hosts. Its
                      // gallery rows use the same reader sizes without Kobo chrome.
                      if (readerSettings)
                          services.display.devicePreview = [] { return false; };
                      services.lifecycle.inputMilliseconds = test::inputMilliseconds;
                      // Activity's dates stay fixed, so its captures keep their pixels.
                      services.lifecycle.activityMilliseconds = [] {
                          return QDateTime(activityToday, QTime(9, 41)).toMSecsSinceEpoch();
                      };
                      // Captures date new bookmarks and annotations at the
                      // fixture's 09:00. Each read adds a millisecond, so
                      // marks made one after another keep their order until
                      // they are saved with whole seconds.
                      if (!captureDirectory.isEmpty())
                          services.lifecycle.localDateTime = [reads = std::make_shared<qint64>(0)] {
                              return QDateTime(activityToday, QTime(9, 0)).addMSecs((*reads)++);
                          };
                      if (configure)
                          configure(services);
                  })
    {
        window.resize(920, 800);
        window.show();
        if (largeTextVariant()) {
            auto *textSize = window.findChild<QComboBox *>("desktopTextSizePicker");
            textSize->setCurrentIndex(textSize->findData(125));
        }
    }

    storage::Paths prepare(bool dark, bool variableFont, bool library, bool reading,
                           bool recentBooks)
    {
        paths.stateReport = directory.path() + "/state.json";
        if (library || recentBooks)
            prepareLibrary(reading, recentBooks);
        prepared = directory.isValid()
                && storage::writeJson(paths.preferences(),
                                      { { "dark_mode", dark }, { "highlight_help_seen", true } });
        if (variableFont)
            prepared = prepared && QDir().mkpath(directory.path() + "/fonts")
                    && QFile::copy(QStringLiteral(KOBALT_TEST_VARIABLE_FONT),
                                   directory.path() + "/fonts/Amstelvar.ttf");
        return paths;
    }

    // Invented books and authors exercise series, sorting and cover layouts.
    // The folder does not exist, so
    // the start-up check keeps these books instead of rescanning them.
    void prepareLibrary(bool reading, bool recentBooks = false)
    {
        struct Run
        {
            const char *series, *author;
            QStringList titles;
            QColor color;
            double megabytes;
        };

        const QVector<Run> runs{
            { "The Neralis Cycle",
              "Aven Teral",
              { "Lanterns over Neralis", "The Glass Orchard", "A Map of Quiet Rivers",
                "The Seventh Weather", "When the Copper Moons Return" },
              QColor("#1e3a5a"),
              9 },
            { "The Clockwork Marsh",
              "Mira Vennik",
              { "The Clockwork Marsh", "The Brass Heron", "An Invitation from the Tides",
                "The Silent Ferry", "Twelve Keys for Winter", "The Cartographer's Bell",
                "Where the Moss Remembers", "A Door beneath the Rain" },
              QColor("#c04a6a"),
              1.2 },
            { "The Amber Compass",
              "Oren Kelwick",
              { "North of the Amber Compass", "A Crown of Paper Birds", "The Travelling Harbour",
                "The Last Bridge to Velora", "The Compass Comes Home" },
              QColor("#2a3a8a"),
              0.8 },
            { "Postcards from Tessel",
              "Sela Dornet",
              { "A Small Trouble in Tessel", "The Mayor's Missing Tuesday",
                "Tea with the Weather Bureau", "The Unlicensed Comet", "A Parcel for Yesterday",
                "The Museum of Almost Everything", "Three Unreasonable Umbrellas",
                "The Midnight Queue", "The Borrowed Lighthouse", "A Very Local Eclipse",
                "The Committee for Lost Socks", "Tessel at Closing Time" },
              QColor("#3a6a2a"),
              0.6 },
            { "The Veylan Routes",
              "Jorin Astrel",
              { "Departure from Veylan", "The Empty Transit", "Signals through the Salt",
                "The Long Way to Oravel", "All Routes Lead to Morning" },
              QColor("#5a3a1a"),
              3 },
            { "",
              "Aven Teral",
              { "The Orchard beyond the Weather", "A House for Unwritten Letters" },
              QColor("#6a2a2a"),
              2 },
        };
        QDir().mkpath(directory.path() + "/library-covers");
        QJsonArray books;
        int number = 0;
        for (const auto &run : runs)
            for (int i = 0; i < run.titles.size(); ++i, ++number) {
                const auto key = QString("/kobalt-fixture-library/%1.epub").arg(number);
                const auto cover = QString("cover-%1.png").arg(number);
                QImage image(240, 360, QImage::Format_RGB32);
                image.fill(run.color.lighter(100 + 12 * (i % 4)));
                QPainter painter(&image);
                painter.setPen(Qt::white);
                painter.setFont(QFont(ui::interfaceFont().family(), 22));
                painter.drawText(image.rect().adjusted(16, 16, -16, -16),
                                 Qt::AlignTop | Qt::TextWordWrap, run.titles[i]);
                painter.end();
                image.save(directory.path() + "/library-covers/" + cover);
                QJsonObject book{ { "key", key },
                                  { "folder", "/kobalt-fixture-library" },
                                  { "name", run.titles[i] + ".epub" },
                                  { "title", run.titles[i] },
                                  { "author", run.author },
                                  { "cover", cover },
                                  { "size", run.megabytes * (1 + i % 3) * 1024 * 1024 },
                                  { "added", double(1700000000000LL + number * 1000) },
                                  { "metadata", library::metadataVersion } };
                if (*run.series) {
                    book["series"] = run.series;
                    book["series_index"] = i + 1;
                }
                // Reading the first series: two finished, the third in progress.
                if (reading && number < 3) {
                    book["opened"] = double(1710000000000LL + number * 1000);
                    book["percent"] = number < 2 ? 100 : 38;
                    book["finished"] = number < 2;
                }
                if (recentBooks && number < 14) {
                    const auto path = directory.filePath(QString::number(number) + ".epub");
                    QVERIFY(QFile::copy(desktop_tests::book, path));
                    book["key"] = path;
                    // Keep the familiar five titles first, with more books for wide screens.
                    const int order =
                            number < 3 || number == 5 || number == 13 ? number + 14 : number;
                    book["opened"] = double(1710000000000LL + order * 1000);
                    book["percent"] = (number * 17 + 12) % 100;
                    book["finished"] = false;
                }
                books.append(book);
            }
        storage::writeJson(
                directory.path() + "/library.json",
                QJsonObject{ { "schema", 1 },
                             { "folders",
                               QJsonArray{ QJsonObject{ { "key", "/kobalt-fixture-library" },
                                                        { "label", "Books" } } } },
                             { "books", books } });
    }

    ~Fixture()
    {
        window.close();
        if (!QTest::qWaitFor([this] { return window.idle(); }, 30000)) {
            QTest::qFail("Reader did not drain while closing", __FILE__, __LINE__);
        }
    }

    QJsonObject state()
    {
        auto *reader = window.readerWindow();
        if (!reader)
            return storage::readJson(paths.stateReport);
        return reader->automation().inspect();
    }

    // Applying a preview can still block page input after the session goes idle.
    bool readingReady()
    {
        const auto current = state();
        return !current.value("busy").toBool(true)
                && !current.value("appearance_applying").toBool(true)
                && !visible("readingMenuControlsTop");
    }

    bool turnPage(int direction)
    {
        auto *reader = window.readerWindow();
        if (!reader)
            return false;
        const auto previous = state();
        // Separate deliberate setup turns from duplicate input rejected by the reader.
        test::skipPageTurnWindow();
        reader->pageButton(direction);
        return QTest::qWaitFor(
                [&] {
                    const auto current = state();
                    const auto position = current.value("position");
                    return !current.value("busy").toBool() && !position.toString().isEmpty()
                            && (position != previous.value("position")
                                || current.value("page") != previous.value("page"));
                },
                5000);
    }

    bool click(QWidget *target, QPoint position = QPoint(-1, -1))
    {
        auto *reader = window.readerWindow();
        auto *canvas = window.findChild<QGraphicsView *>();
        if (reader && target && !target->isVisible() && !revealCardRow(target))
            return false;
        // A narrow Settings panel lists its sections, and an open section has
        // a back cell in place of the close cell. Return to the list first.
        if (reader && target && !target->isVisible()
            && (target->objectName() == "settingsClose"
                || (target->parentWidget()
                    && target->parentWidget()->objectName() == "settingsRail"))) {
            auto *back = reader->findChild<QPushButton *>("settingsBack");
            if (back && back->isVisible() && !click(back))
                return false;
        }
        if (!reader || !canvas || !target || !target->isVisible() || !target->isEnabled()) {
            return false;
        }
        if (position.x() < 0) {
            position = target->rect().center();
            // A taller typography panel can cover the page's center. Use
            // exposed paper to dismiss it, as a person would, and never send
            // a page tap to an unrelated control above it.
            if (target->objectName() == "readingPage") {
                for (int y : { position.y(), target->height() / 3, target->height() / 4 }) {
                    const QPoint candidate(position.x(), y);
                    if (reader->childAt(target->mapTo(reader, candidate)) == target) {
                        position = candidate;
                        break;
                    }
                }
                if (reader->childAt(target->mapTo(reader, position)) != target)
                    return false;
            }
        }
        if (!reveal(target))
            return false;
        const auto point = canvas->mapFromScene(target->mapTo(reader, position));
        if (!canvas->viewport()->rect().contains(point)) {
            return false;
        }
        QTest::mouseClick(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        return true;
    }

    QWidget *widget(const char *name)
    {
        auto *reader = window.readerWindow();
        auto *widget = reader ? reader->findChild<QWidget *>(name) : nullptr;
        return widget ? widget : window.findChild<QWidget *>(name);
    }

    // A card taller than the screen pages its rows; turn to the target's page.
    bool revealCardRow(QWidget *target)
    {
        for (auto *overlay = target->parentWidget(); overlay; overlay = overlay->parentWidget()) {
            auto *modal = dynamic_cast<ui::ModalOverlay *>(overlay);
            if (!modal || !modal->isVisible())
                continue;
            const auto name =
                    modal->objectName().isEmpty() ? QStringLiteral("card") : modal->objectName();
            auto *previous = modal->findChild<QPushButton *>(name + "Previous");
            auto *next = modal->findChild<QPushButton *>(name + "Next");
            if (!previous && name.endsWith(QStringLiteral("Popup"))) {
                const auto prefix = name.left(name.size() - 5);
                previous = modal->findChild<QPushButton *>(prefix + "Previous");
                next = modal->findChild<QPushButton *>(prefix + "Next");
            }
            while (!target->isVisible() && previous && previous->isVisible()
                   && previous->isEnabled())
                if (!click(previous))
                    return false;
            while (!target->isVisible() && next && next->isVisible() && next->isEnabled())
                if (!click(next))
                    return false;
            QCoreApplication::processEvents();
            return target->isVisible();
        }
        return true;
    }

    // Pages a sheet until its clip shows the whole target, as a person would.
    bool reveal(QWidget *target)
    {
        auto *reader = window.readerWindow();
        if (!reader || !target)
            return false;
        if (!target->isVisible() && !revealCardRow(target))
            return false;
        const std::pair<const char *, const char *> pagers[] = {
            { "headerFooterClip", "headerFooter" },
            { "appearanceClip", "appearance" },
            { "settingsPageClip", "settingsOptions" }
        };
        for (const auto &[clipName, name] : pagers) {
            auto *clip = reader->findChild<QWidget *>(clipName);
            if (!clip || !clip->isVisible() || !clip->isAncestorOf(target))
                continue;
            const auto fits = [&] {
                return clip->rect().contains(QRect(target->mapTo(clip, QPoint()), target->size()));
            };
            auto *previous = reader->findChild<QPushButton *>(QString(name) + "Previous");
            auto *next = reader->findChild<QPushButton *>(QString(name) + "Next");
            if (!fits()) {
                while (previous && previous->isVisible() && previous->isEnabled())
                    if (!click(previous))
                        return false;
                while (!fits() && next && next->isVisible() && next->isEnabled())
                    if (!click(next))
                        return false;
                if (!fits())
                    return false;
            }
        }
        return true;
    }

    bool press(const char *name) { return click(widget(name)); }

    // The Text and Layout controls are built when Layout first opens.
    // Opening and closing it makes them exist while the book is read.
    bool buildAppearance()
    {
        if (!press("readingPage") || !QTest::qWaitFor([&] { return visible("navigationLayout"); })
            || !press("navigationLayout")
            || !QTest::qWaitFor([&] { return visible("headerFooter"); })
            || !press("navigationLayout") || !press("readingPage"))
            return false;
        return QTest::qWaitFor([&] {
            return !visible("readingMenuControlsTop") && !state().value("busy").toBool();
        });
    }

    // Visit Sync and return to the reading page before requesting a sync.
    bool buildKosyncPage()
    {
        if (!press("readingPage")
            || !QTest::qWaitFor([&] { return visible("readingMenuSettings"); })
            || !press("readingMenuSettings")
            || !QTest::qWaitFor([&] { return visible("settingsClose"); })
            || !press("settingsKosync") || !widget("kosyncNow") || !press("settingsClose"))
            return false;
        return QTest::qWaitFor([&] {
            return !visible("readingMenuControlsTop") && !state().value("busy").toBool();
        });
    }

    // Every visible search result row has loaded its details. A row that has
    // not stays blank and disabled.
    bool searchResultsReady()
    {
        for (const auto *row : window.readerWindow()->findChildren<QPushButton *>(
                     QRegularExpression("^searchResult\\d+$")))
            if (row->isVisible() && !row->isEnabled())
                return false;
        return true;
    }

    // A result row appears before its details load and stays disabled until
    // then, so a press right after it appears can be ignored.
    bool pressSearchResult()
    {
        return QTest::qWaitFor(
                       [&] {
                           return visible("searchResult0") && widget("searchResult0")->isEnabled();
                       },
                       30000)
                && press("searchResult0");
    }

    // A dictionary action: its cell, or the row of the same action in the
    // narrow sheet's menu.
    bool lookupAction(const char *cell, const char *row)
    {
        if (!visible("dictionaryActions"))
            return press(cell);
        return press("dictionaryActions") && QTest::qWaitFor([&] { return visible(row); }, 3000)
                && press(row);
    }

    bool editDictionary()
    {
        if (visible("dictionaryEditWord"))
            return press("dictionaryEditWord");
        return lookupAction("dictionaryEdit", "dictionaryMenuEdit");
    }

    bool dismissDictionary()
    {
        if (visible("dictionaryClose"))
            return press("dictionaryClose");
        auto *reader = window.readerWindow();
        auto *page = static_cast<ReadingPage *>(widget("readingPage"));
        if (!reader || !page)
            return false;
        const int top = page->topHeight();
        const int bodyHeight = page->height() - top - page->bottomHeight();
        for (const int row : { 1, 5, 9 })
            for (const int column : { 1, 5, 9 }) {
                const QPoint body(page->width() * column / 10, bodyHeight * row / 10);
                const auto point = body + QPoint(0, top);
                if (reader->childAt(page->mapTo(reader, point)) == page
                    && !page->annotationContains(body))
                    return click(page, point);
            }
        return false;
    }

    bool bookmarkAction(const char *action)
    {
        return press("bookmarkMore0") && QTest::qWaitFor([&] { return visible(action); }, 5000)
                && press(action);
    }

    bool pressAnnotationExport(const char *action = "annotationExportHtml")
    {
        if (!press("annotationMore"))
            return false;
        if (!QTest::qWaitFor([this, action] { return visible(action); }))
            return false;
        return press(action);
    }

    bool drag(QWidget *target, QPoint from, QPoint to, bool holdFirst = false)
    {
        auto *reader = window.readerWindow();
        auto *canvas = window.findChild<QGraphicsView *>();
        if (!reader || !canvas || !target)
            return false;
        const auto start = canvas->mapFromScene(target->mapTo(reader, from));
        const auto end = canvas->mapFromScene(target->mapTo(reader, to));
        if (!canvas->viewport()->rect().contains(start)
            || !canvas->viewport()->rect().contains(end))
            return false;
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, start);
        bool recognized = true;
        if (holdFirst) {
            finishPageHold(target);
            QTest::mouseMove(canvas->viewport(), start + QPoint(1, 0));
            recognized = QTest::qWaitFor(
                    [this] { return state().value("annotation_dragging").toBool(); }, 2000);
        }
        for (int i = 1; i <= 8; ++i) {
            QTest::mouseMove(canvas->viewport(), start + (end - start) * i / 8);
            QTest::qWait(5);
        }
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, end);
        return recognized;
    }

    // Presses, moves and holds so that a check or capture can see the drag in progress.
    bool holdDrag(QWidget *target, QPoint from, QPoint to, const std::function<bool()> &whileHeld)
    {
        auto *reader = window.readerWindow();
        auto *canvas = window.findChild<QGraphicsView *>();
        if (!reader || !canvas || !target)
            return false;
        const auto start = canvas->mapFromScene(target->mapTo(reader, from));
        const auto end = canvas->mapFromScene(target->mapTo(reader, to));
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(canvas->viewport(), end);
        const bool result = whileHeld();
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, end);
        return result;
    }

    bool selectWord(QWidget *target, QPoint position)
    {
        auto *reader = window.readerWindow();
        auto *canvas = window.findChild<QGraphicsView *>();
        auto *page = target && target->objectName() == "readingPage"
                ? static_cast<ReadingPage *>(target)
                : nullptr;
        if (!reader || !canvas || !page)
            return false;
        const auto at = canvas->mapFromScene(target->mapTo(reader, position));
        bool recognized = false;
        auto original = page->annotationDragStarted;
        page->annotationDragStarted = [&](QPoint point, int boundary) {
            recognized = true;
            return original(point, boundary);
        };
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        finishPageHold(page);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
        page->annotationDragStarted = original;
        return recognized;
    }

    bool startAnnotation(QWidget *target, QPoint position)
    {
        if (visible("dictionary") && !dismissDictionary())
            return false;
        if (visible("annotationPopover") && !press("annotationCancel"))
            return false;
        if (!press("readingPage")
            || !QTest::qWaitFor([this] { return visible("readingMenuAnnotate"); }, 2000)
            || !press("readingMenuAnnotate") || !selectWord(target, position))
            return false;
        // A new selection in highlight mode opens its menu when the finger lifts.
        return QTest::qWaitFor(
                [this] { return visible("annotationEdit") || visible("annotationSave"); }, 2000);
    }

    bool hold(QWidget *target, QPoint position)
    {
        return selectWord(target, position)
                && QTest::qWaitFor([this] { return visible("selectionLink"); }, 2000)
                && press("selectionLink");
    }

    bool visible(const char *name)
    {
        const auto *item = widget(name);
        return item && item->isVisible();
    }

    QString storedPath(const QString &filename)
    {
        if (annotationDatabaseEnabled())
            return paths.database();
        QDirIterator files(paths.annotations(), { filename }, QDir::Files,
                           QDirIterator::Subdirectories);
        return files.hasNext() ? files.next() : QString();
    }

    QJsonArray stored(const QString &filename, const QString &key)
    {
        if (!annotationDatabaseEnabled())
            return storage::readJson(storedPath(filename)).value(key).toArray();
        const auto current = state();
        const auto identity = current.value("book").toString();
        const auto fingerprint = current.value("fingerprint").toString().toLatin1();
        QJsonArray rows;
        if (key == "highlights") {
            HighlightStore store(paths.annotations(), identity, fingerprint, "Fixture",
                                 paths.database());
            if (!store.load())
                qFatal("Cannot read saved SQLite highlights");
            for (const auto &row : store.highlights())
                rows.append(highlightJson(row));
        } else {
            BookmarkStore store(paths.annotations(), identity, fingerprint, "Fixture",
                                paths.database());
            if (!store.load())
                qFatal("Cannot read saved SQLite bookmarks");
            for (const auto &row : store.bookmarks())
                rows.append(bookmarkJson(row));
        }
        return rows;
    }

    template <class Result, class Query>
    Result coordinateQuery(const QString &path, Result fallback, Query query)
    {
        auto *page = static_cast<ReadingPage *>(widget("readingPage"));
        if (!page)
            return fallback;
        const auto current = state();
        const auto size = page->image.size();
        const auto fonts = fontInputs;

        struct Pending
        {
            Result value;
            std::atomic_bool done{ false };
        };

        auto pending = std::make_shared<Pending>();
        pending->value = fallback;
        // Even a separate model shares CREngine's global fonts and caches.
        // Keep its construction, queries and destruction on the reader's queue.
        qt::invoke(
                engineWorker(),
                [pending, path, current, size, fonts, query]() mutable {
                    {
                        EngineJob activity;
                        QFile input(path);
                        EngineDocument coordinates(fonts);
                        QString error;
                        if (input.open(QIODevice::ReadOnly)
                            && coordinates.open(input.readAll(), size, current, &error)
                            && coordinates.goTo(current.value("position").toString()))
                            pending->value = query(coordinates);
                    }
                    pending->done.store(true);
                },
                Qt::QueuedConnection);
        if (!QTest::qWaitFor([pending] { return pending->done.load(); }, 5000)) {
            QTest::qFail("Coordinate probe did not finish on the engine worker", __FILE__,
                         __LINE__);
            return fallback;
        }
        return pending->value;
    }

    QPoint selectionHandleTarget(QPoint point, bool start)
    {
        auto *page = static_cast<ReadingPage *>(widget("readingPage"));
        if (!page)
            return { -1, -1 };
        const int top = page->topHeight();
        return coordinateQuery(
                book, QPoint(-1, -1), [point, start, top](EngineDocument &coordinates) {
                    const auto token = coordinates.annotationTokenAt(point - QPoint(0, top));
                    const auto geometry = coordinates.annotationGeometry(token.start, token.end);
                    const auto edge = start ? geometry.start : geometry.end;
                    return (edge.first + edge.last) / 2 - edge.outward * ui::px(4) + QPoint(0, top);
                });
    }

    AnnotationPageEdges pageEdges(const QString &path = book)
    {
        return coordinateQuery(path, AnnotationPageEdges{}, [](EngineDocument &coordinates) {
            return coordinates.annotationPageEdges();
        });
    }

    // Resolve words on the same page in one temporary engine document.
    QVector<QPoint> wordPoints(int count)
    {
        auto *page = static_cast<ReadingPage *>(widget("readingPage"));
        if (!page)
            return {};
        const int top = page->topHeight();
        const auto size = page->image.size();
        return coordinateQuery(
                book, QVector<QPoint>{}, [count, top, size](EngineDocument &coordinates) {
                    QVector<QPoint> points;
                    QSet<QString> seen;
                    QVector<QRect> sampledWords;
                    for (int y = size.height() / 3; y < size.height() * 2 / 3; y += 12)
                        for (int x = size.width() / 3; x < size.width() * 2 / 3; x += 12) {
                            const QPoint sample(x, y);
                            // Adjacent samples often land in the same already counted word.
                            if (std::any_of(sampledWords.cbegin(), sampledWords.cend(),
                                            [sample](QRect rect) { return rect.contains(sample); }))
                                continue;
                            const auto word = coordinates.wordAt(sample);
                            if (!word.rectangles.isEmpty() && !seen.contains(word.start)) {
                                seen.insert(word.start);
                                points.append(word.rectangles.first().center() + QPoint(0, top));
                                if (points.size() == count)
                                    return points;
                                sampledWords += word.rectangles;
                            }
                        }
                    return points;
                });
    }

    QPoint wordPoint(int ordinal = 0)
    {
        return wordPoints(ordinal + 1).value(ordinal, QPoint(-1, -1));
    }

    QVector<QRect> wordRects(const QStringList &words)
    {
        auto *page = static_cast<ReadingPage *>(widget("readingPage"));
        if (!page)
            return QVector<QRect>(words.size());
        const int top = page->topHeight();
        return coordinateQuery(
                book, QVector<QRect>(words.size()), [words, top](EngineDocument &coordinates) {
                    QVector<QRect> result;
                    for (const auto &text : words) {
                        QRect found;
                        const auto matches = coordinates.searchPage(text, coordinates.page());
                        for (const auto &hit : matches.hits) {
                            for (const auto &rect : coordinates.rangeRects(hit.start, hit.end)) {
                                const auto word = coordinates.wordAt(rect.center());
                                if (word.text == text && !word.rectangles.isEmpty()) {
                                    found = word.rectangles.first().translated(0, top);
                                    break;
                                }
                            }
                            if (!found.isEmpty())
                                break;
                        }
                        result.append(found);
                    }
                    return result;
                });
    }

    QPoint linkPoint(const QString &path, const QString &label,
                     std::optional<LinkKind> kind = std::nullopt)
    {
        auto *page = static_cast<ReadingPage *>(widget("readingPage"));
        if (!page)
            return { -1, -1 };
        const int top = page->topHeight();
        return coordinateQuery(path, QPoint(-1, -1), [label, kind, top](EngineDocument &model) {
            for (const auto &link : model.pageLinks()) {
                const auto details = model.linkDetails(link.source);
                if (details.label == label && (!kind || details.kind == *kind)
                    && !link.rectangles.isEmpty())
                    return link.rectangles.first().center() + QPoint(0, top);
            }
            return QPoint(-1, -1);
        });
    }
};

void variants();

// Gallery profiles include landscape captures of the same devices.
void selectPreview(Fixture &fixture, int preset);

// Runs the reader's armed light feedback timer and then its notice hide timer
// now, instead of waiting for them. Returns false when a timer is missing.
bool runLightTimers(QWidget *reader);

// The phone in portrait and in landscape.
bool phonePreset(int preset);

QString screenshotDevice(int preset);

// The gallery variants: every viewport, with the themes that
// test::screenshotThemes declares for it. A gallery capture uses every
// variant. A test run uses one row per profile, both themes and 125% text,
// because the behaviour does not depend on the remaining combinations;
// KOBALT_TEST_ALL_VARIANTS=1 runs them all.
void screenshotVariants();

QString screenshotTheme(bool dark);

QSize screenshotSize(int preset);

// The portrait phone keeps its 60-pixel camera band above the Library, as
// Android keeps its status bar there.
QSize librarySize(int preset);

QString screenshotVariant(int preset, bool dark);

bool hasText(const QImage &source);

QRect returnInkBounds(const QImage &image, const QRect &area, bool lightInk);

bool visibleReturnCaption(const QImage &button, const QLabel *title, const QColor &color);

bool writeCaptureRecord();

enum class CaptureTiming { AfterEvents, CurrentFrame };
bool capture(Fixture &fixture, const QString &name, QWidget *nativeScreen = nullptr,
             CaptureTiming timing = CaptureTiming::AfterEvents);

// Captures each page of a paged list. READY, when given, must hold before
// each capture, for lists that fill their rows after a page turn.
void capturePages(Fixture &fixture, const QString &name, const char *prefix, int limit = 20,
                  const std::function<bool()> &ready = {});

void captureReturnPressed(Fixture &fixture, const QString &name);

void advanceIntoBody(Fixture &fixture);

// Creation dates are visible in the bookmark list. Store a fixed timestamp,
// then let the app load it normally, so captures match between runs.
// Words for My Words captures, with fixed dates. The book is closed while they
// are written and opened again, so the reader lists them at once.
void seedSavedWords(Fixture &fixture);

void fixBookmarkDates(Fixture &fixture);

// Two and a half months of reading for Activity, up to activityToday: daily
// totals, sessions in several books, their saved progress and saved words.
// The open book has two sessions between real chapter positions, so its page
// shows progress. The writes run off the main thread, as the reader's do.
void seedActivity(Fixture &fixture, const QString &previous, const QString &position);

QString labelText(Fixture &fixture, const char *name);

// Stats, its Activity row and every Activity section, opened as a person would.
// `pages` captures every page of a paged screen; a run without screenshots
// passes one that does nothing.
template <class Scene, class Pages>
void activityTour(Fixture &fixture, const Scene &scene, const Pages &pages)
{
    // The open book's seeded sessions run from the previous page to this one.
    if (fixture.visible("navigationStats"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("navigationStats"));
    const auto position = fixture.state().value("position").toString();
    QVERIFY(fixture.turnPage(-1));
    QTRY_VERIFY(fixture.state().value("position").toString() != position);
    const auto earlier = fixture.state().value("position").toString();
    QVERIFY(fixture.turnPage(1));
    QTRY_COMPARE(fixture.state().value("position").toString(), position);
    seedActivity(fixture, earlier, position);
    if (QTest::currentTestFailed())
        return;
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationStats"));
    QVERIFY(fixture.press("navigationStats"));
    // Short screens open Activity from a fourth column instead of the row.
    QTRY_VERIFY(fixture.visible("graphActivity") || fixture.visible("graphActivityCell"));
    const char *entry = fixture.visible("graphActivity") ? "graphActivity" : "graphActivityCell";
    QTRY_COMPARE(fixture.widget(entry)->accessibleDescription(),
                 QString("42 min today · 12-day streak"));
    QVERIFY(scene("stats-activity"));
    QVERIFY(fixture.press(entry));
    // The first opening explains that the history covers this device.
    QTRY_VERIFY(fixture.visible("activityWelcome"));
    // The history loads after the open book's session is saved.
    QTRY_VERIFY(fixture.visible("activityOverview"));
    QVERIFY(scene("stats-activity-welcome"));
    QPointer<QWidget> activity = fixture.widget("activity");
    QPointer<QWidget> todayFigure = fixture.widget("activityTodayFigure");
    QVERIFY(activity && todayFigure);
    QVERIFY(fixture.press("activityWelcomeClose"));
    QTRY_VERIFY(!fixture.visible("activityWelcome"));
    QTRY_VERIFY(fixture.visible("activityOverview"));
    QCOMPARE(labelText(fixture, "activityTodayFigure"), QString("42"));
    QCOMPARE(labelText(fixture, "activityStreakFigure"), QString("12"));
    QVERIFY(scene("stats-activity-overview"));
    QVERIFY(fixture.press("activityCalendarTab"));
    QTRY_VERIFY(fixture.visible("activityCalendar"));
    QCOMPARE(labelText(fixture, "activityLongestFigure"), QString("31"));
    QVERIFY(scene("stats-activity-calendar"));
    // The Calendar stays on October through the reload below.
    QVERIFY(fixture.press("activityMonthsPrevious"));
    QTRY_COMPARE(labelText(fixture, "activityMonthTotalCaption"), QString("October"));
    QVERIFY(fixture.press("activityRecordsTab"));
    QTRY_VERIFY(fixture.visible("activityRecords"));
    QVERIFY(scene("stats-activity-records"));
    QVERIFY(fixture.press("activityAllMilestones"));
    QTRY_VERIFY(fixture.visible("activityMilestonesScreen"));
    QVERIFY(fixture.visible("activityBack"));
    QVERIFY(!fixture.visible("activityBooksTab"));
    pages("stats-activity-milestones", "activityMilestones");
    if (QTest::currentTestFailed())
        return;
    QVERIFY(fixture.press("activityBack"));
    QTRY_VERIFY(fixture.visible("activityRecords"));
    QVERIFY(fixture.press("activityBooksTab"));
    QTRY_VERIFY(fixture.visible("activityBooks"));
    // Covers load for the shown page in the background.
    QTRY_COMPARE(fixture.widget("activityBooks")->property("activity_covers_pending").toInt(), 0);
    pages("stats-activity-books", "activityBooks");
    if (QTest::currentTestFailed())
        return;
    if (fixture.widget("activityBooksPrevious")->isVisible())
        while (fixture.widget("activityBooksPrevious")->isEnabled())
            QVERIFY(fixture.press("activityBooksPrevious"));
    QCOMPARE(fixture.widget("activityBook1")->accessibleName(), QString("War and Peace"));
    QVERIFY(fixture.press("activityBook1"));
    QTRY_VERIFY(fixture.visible("activityBookPage"));
    QVERIFY(fixture.visible("activityBack"));
    QVERIFY(scene("stats-activity-book"));
    // Deleting asks first; cancelling keeps the book.
    QVERIFY(fixture.visible("activityDeleteBook"));
    QVERIFY(fixture.press("activityDeleteBook"));
    QTRY_VERIFY(fixture.visible("activityDelete"));
    QVERIFY(scene("stats-activity-delete"));
    QVERIFY(fixture.press("activityKeepBook"));
    QTRY_VERIFY(!fixture.visible("activityDelete"));
    QVERIFY(fixture.visible("activityBookPage"));
    // Hiding takes the book out of Books and into its own list.
    auto *hide = qobject_cast<QAbstractButton *>(fixture.widget("activityHideBook"));
    QVERIFY(hide && !hide->isChecked());
    QVERIFY(fixture.press("activityHideBook"));
    QTRY_VERIFY(hide->isChecked());
    QVERIFY(fixture.press("activityBack"));
    QTRY_VERIFY(fixture.visible("activityBooks"));
    QTRY_VERIFY(fixture.widget("activityBook1")->accessibleName() != "War and Peace");
    while (fixture.widget("activityBooksNext")->isVisible()
           && fixture.widget("activityBooksNext")->isEnabled())
        QVERIFY(fixture.press("activityBooksNext"));
    QTRY_VERIFY(fixture.visible("activityHiddenBooks"));
    const auto lastPage = labelText(fixture, "activityBooksPage");
    QVERIFY(!lastPage.startsWith("1 of"));
    QVERIFY(fixture.press("activityHiddenBooks"));
    QTRY_VERIFY(fixture.visible("activityHidden"));
    QCOMPARE(fixture.widget("activityHiddenBook1")->accessibleName(), QString("War and Peace"));
    QTRY_COMPARE(fixture.widget("activityHidden")->property("activity_covers_pending").toInt(), 0);
    QVERIFY(scene("stats-activity-hidden"));
    // Shown again, the book returns and the empty list closes.
    QVERIFY(fixture.press("activityHiddenBook1"));
    QTRY_VERIFY(fixture.visible("activityBookPage"));
    QVERIFY(fixture.press("activityHideBook"));
    QTRY_VERIFY(!hide->isChecked());
    QVERIFY(fixture.press("activityBack"));
    QTRY_VERIFY(fixture.visible("activityBooks"));
    // Books stays on the page that was shown, and the Calendar on its month;
    // the book is back on the first page.
    QVERIFY(!fixture.visible("activityHiddenBooks"));
    QVERIFY(!labelText(fixture, "activityBooksPage").startsWith("1 of"));
    QVERIFY(fixture.press("activityCalendarTab"));
    QTRY_COMPARE(labelText(fixture, "activityMonthTotalCaption"), QString("October"));
    QVERIFY(fixture.press("activityMonthsNext"));
    QTRY_COMPARE(labelText(fixture, "activityMonthTotalCaption"),
                 strings::get("activity.this_month"));
    QVERIFY(fixture.press("activityMonthsPrevious"));
    QTRY_COMPARE(labelText(fixture, "activityMonthTotalCaption"), QString("October"));
    QVERIFY(fixture.press("activityBooksTab"));
    QTRY_VERIFY(fixture.visible("activityBooks"));
    while (fixture.widget("activityBooksPrevious")->isVisible()
           && fixture.widget("activityBooksPrevious")->isEnabled())
        QVERIFY(fixture.press("activityBooksPrevious"));
    QTRY_COMPARE(fixture.widget("activityBook1")->accessibleName(), QString("War and Peace"));
    // The open book's page maps its sessions into the current layout. Its row
    // can be on a later page on smaller screens.
    QByteArray open;
    for (int page = 0; page < 6 && open.isEmpty(); ++page) {
        for (int index = 1; index <= 12; ++index) {
            const auto name = QString("activityBook%1").arg(index).toLatin1();
            const auto *book = fixture.widget(name.constData());
            if (book && book->isVisible() && book->accessibleName() == "Trevelyan's Type Tester") {
                open = name;
                break;
            }
        }
        if (open.isEmpty())
            QVERIFY(fixture.press("activityBooksNext"));
    }
    QVERIFY(!open.isEmpty());
    QVERIFY(fixture.press(open.constData()));
    QTRY_VERIFY(fixture.visible("activityCopies"));
    pages("stats-activity-copies", "activityCopies");
    QVERIFY(fixture.press("activityCopy1"));
    QTRY_VERIFY(fixture.visible("activityBookPage"));
    QTRY_VERIFY(static_cast<ui::ListHeader *>(fixture.widget("activityChartBand"))
                        ->leftLabel()
                        ->text()
                        .startsWith("PROGRESS"));
    QVERIFY(scene("stats-activity-open-book"));
    // The open book's activity is still being written, so it has no delete.
    QVERIFY(fixture.visible("activityHideBook"));
    QVERIFY(!fixture.visible("activityDeleteBook"));
    QVERIFY(fixture.press("activityClose"));
    QTRY_VERIFY(!fixture.visible("activity"));
    QVERIFY(fixture.visible("chapterGraph"));
    // The welcome shows once, and its choice is saved.
    QTRY_VERIFY(storage::readPreferences(fixture.paths.preferences())
                        .object.value("activity_welcome_seen")
                        .toBool(false));
    QVERIFY(fixture.press(entry));
    QTRY_VERIFY(fixture.visible("activityOverview"));
    QVERIFY(!fixture.visible("activityWelcome"));
    QVERIFY(activity && activity == fixture.widget("activity"));
    QVERIFY(todayFigure && todayFigure == fixture.widget("activityTodayFigure"));
    QVERIFY(!fixture.visible("activityBookPage") && !fixture.visible("activityBack"));
    QVERIFY(fixture.press("activityCalendarTab"));
    QTRY_COMPARE(labelText(fixture, "activityMonthTotalCaption"),
                 strings::get("activity.this_month"));
    QVERIFY(fixture.press("activityClose"));
    QTRY_VERIFY(!fixture.visible("activity"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(!fixture.visible("chapterGraph"));
}

// Reports each paint event that it sees.
class PaintCounter final : public QObject
{
public:
    explicit PaintCounter(std::function<void(QObject *, const QRegion &)> painted)
        : painted(std::move(painted))
    {
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Paint)
            painted(object, static_cast<QPaintEvent *>(event)->region());
        return false;
    }

private:
    std::function<void(QObject *, const QRegion &)> painted;
};

void openPrologueBody(Fixture &fixture);

// Exercises the existing navigation chooser and its independent swipe direction checkbox.
void swipeChoices(Fixture &fixture, const QString &name = {});

// Exercises the real EPUB hierarchy, disclosure hit areas, navigation and reopening.
void illustratedNavigation(Fixture &fixture, const QString &variant = {});

void chapterGroups(Fixture &fixture, const QString &name = {});

// Holds the engine thread until `release`, so only kept samples can appear.
struct EngineGate
{
    QSemaphore release;
    std::atomic_bool entered{ false };
};

std::shared_ptr<EngineGate> holdEngine();

bool revealSettingsOption(Fixture &fixture, const char *name);

bool openNitpicks(Fixture &fixture);

// Opens Settings on Theming, with Slightly larger text on screen.
bool openTextSizeOption(Fixture &fixture);

// A dialog that no reader member follows. The overlay rebuild waits while it
// is open. It lets input through, so that Settings stays usable under it.
std::unique_ptr<ui::ModalOverlay> blockOverlayRebuild(QWidget *reader);

int menuClockPixels(Fixture &fixture);

// Whether 115% interface text is saved, the size these checks choose.
bool slightlyLargerTextSaved(Fixture &fixture);

// Opens Text size from `row`, moves its slider to `percent` and applies it.
bool chooseTextSize(Fixture &fixture, int percent, const char *row = "settingsThemingTextSize");

// The value that a Text size row shows.
QString textSizeCaption(Fixture &fixture, const char *row = "settingsThemingTextSize");

bool revealNitpick(Fixture &fixture, const char *name);

void findFootnoteReference(Fixture &fixture, const QString &path, const char *phrase,
                           const char *label);
void inpageFootnotesTour(Fixture &fixture, const QString &name, bool screenshots);

void verticalJustificationTour(Fixture &fixture, const QString &name, bool screenshots);

void cancelledAppearancePreview();

// The appearance preview has laid out and drawn the newest change.
bool previewSettled(Fixture &fixture);

void textPreviewPages();

// A reader view and the reader window as it shows that view.
struct ThemeView
{
    QString name;
    QImage image;
};

// Presses a pager's previous button until the pager is on its first page.
void rewindPager(Fixture &fixture, const char *previous);

// Turns dark mode on or off in Settings, as a person would.
void toggleTheme(Fixture &fixture);

// The Text and Layout panels, headers and footers, Chapters, Stats and each
// page of each Settings section, opened as a person would.
void grabThemeViews(Fixture &fixture, QVector<ThemeView> *views);

// Names each view whose pixels differ, with the changed area and its most
// frequent colour changes. Empty when all views match.
QString themeViewDifferences(const QVector<ThemeView> &expected, const QVector<ThemeView> &actual);

struct PreviewPaints : QObject
{
    int count = 0;

    bool eventFilter(QObject *, QEvent *event) override
    {
        count += event->type() == QEvent::Paint;
        return false;
    }
};

// The toolbar and the panel cover the page's margins. A margin control shows the
// whole page between them, and it leaves when the Layout tab closes.
void marginPreviewTour(Fixture &fixture, const std::function<bool(const QString &)> &scene);

// Text presets in the Text panel: the bar opens the cards, a card applies its
// text, a change marks the preset and offers Update and Save as new, and All
// shows large previews with each preset's actions. The tour leaves the cards
// closed and the book's text as it found it.
template <typename Scene>
void textPresetsTour(Fixture &fixture, const Scene &scene, bool screenshots)
{
    const auto settled = [&fixture] { return !fixture.state().value("busy").toBool(); };
    const auto original = fixture.state();
    // Only phones in landscape leave out the presets bar.
    auto *reader = fixture.window.readerWindow();
    if (isShortHeight(reader->height(), ui::density())) {
        QVERIFY(!fixture.visible("textPresetToggle"));
        return;
    }
    QVERIFY(fixture.visible("textPresetToggle"));
    QVERIFY(!fixture.visible("textPreset_kobalt"));
    QVERIFY(fixture.press("textPresetToggle"));
    QTRY_VERIFY(fixture.visible("textPreset_kobalt"));
    QVERIFY(fixture.visible("textPresetAll") && !fixture.visible("textPresetUpdate"));
    const auto kobaltName = strings::get("text_presets.example_kobalt");
    // The book starts at the defaults, which Kobalt matches.
    QCOMPARE(fixture.widget("textPresetToggle")->accessibleDescription(), kobaltName);
    QVERIFY(scene("text-presets"));
    if (!screenshots) {
        // A preset applies to the preview; closing the panel keeps it.
        const auto applied = [&](const char *card, const QString &face, const QString &label) {
            QVERIFY(fixture.press(card));
            QTRY_COMPARE(fixture.widget("textPresetToggle")->accessibleDescription(), label);
            QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY(!fixture.visible("appearanceFont"));
            QTRY_VERIFY_WITH_TIMEOUT(
                    fixture.state().value("font_face").toString() == face && settled(), 30000);
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY(fixture.visible("navigationText"));
            QVERIFY(fixture.press("navigationText"));
            QTRY_VERIFY(fixture.visible("appearanceFont"));
            // The row stays open.
            QTRY_VERIFY(fixture.visible("textPreset_kobalt"));
            QCOMPARE(fixture.widget("textPresetToggle")->accessibleDescription(), label);
        };
        applied("textPreset_modern", "NV Jost", strings::get("text_presets.example_modern"));
        if (QTest::currentTestFailed())
            return;
        applied("textPreset_kobalt", "Libron", kobaltName);
        if (QTest::currentTestFailed())
            return;
    }
    // A change after a preset marks it and offers to update it or save a new one.
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("textPresetUpdate") && settled(), 30000);
    QCOMPARE(fixture.widget("textPresetToggle")->accessibleDescription(), kobaltName + "*");
    QCOMPARE(fixture.window.readerWindow()->findChild<QPushButton *>("textPresetUpdate")->text(),
             strings::get("text_presets.update"));
    // The preview page follows the larger text after the model is idle.
    QTRY_VERIFY_WITH_TIMEOUT(previewSettled(fixture), 30000);
    QVERIFY(scene("text-presets-changed"));
    QVERIFY(fixture.press("textPresetSaveAs"));
    QTRY_VERIFY(fixture.visible("textPresetNameInput"));
    auto *input = fixture.window.readerWindow()->findChild<QLineEdit *>("textPresetNameInput");
    QVERIFY(input);
    QCOMPARE(input->text(), QString("Libron 11.5"));
    QTRY_VERIFY_WITH_TIMEOUT(previewSettled(fixture), 30000);
    QVERIFY(scene("text-presets-save"));
    if (screenshots) {
        QVERIFY(fixture.press("textPresetNameCancel"));
        QTRY_VERIFY(!fixture.visible("textPresetName"));
        // Include an otherwise identical pair to show the effect of hyphenation.
        QVERIFY(fixture.press("textPreset_kobalt"));
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
        QVERIFY(fixture.press("appearanceHyphenation_on"));
        QTRY_VERIFY_WITH_TIMEOUT(fixture.visible("textPresetSaveAs") && settled(), 30000);
        QVERIFY(fixture.press("textPresetSaveAs"));
        QTRY_VERIFY(fixture.visible("textPresetNameInput"));
        auto *hyphenatedName =
                fixture.window.readerWindow()->findChild<QLineEdit *>("textPresetNameInput");
        QVERIFY(hyphenatedName);
        hyphenatedName->setText("Hyphenation on");
        QVERIFY(fixture.press("textPresetNameSave"));
        QTRY_VERIFY(!fixture.visible("textPresetName"));
        QTRY_COMPARE(fixture.widget("textPresetToggle")->accessibleDescription(),
                     QString("Hyphenation on"));
    } else {
        // A taken name keeps the dialog open; a new one saves and selects the preset.
        input->setText("kobalt");
        QVERIFY(fixture.press("textPresetNameSave"));
        QTRY_VERIFY(fixture.visible("textPresetNameNote"));
        QVERIFY(fixture.visible("textPresetName"));
        input->setText("Evening");
        QVERIFY(fixture.press("textPresetNameSave"));
        QTRY_VERIFY(!fixture.visible("textPresetName"));
        QTRY_COMPARE(fixture.widget("textPresetToggle")->accessibleDescription(),
                     QString("Evening"));
        QVERIFY(!fixture.visible("textPresetUpdate"));
        QTRY_COMPARE(textpresets::load(storage::readJson(fixture.paths.preferences())).size(),
                     textpresets::examples().size() + 1);
        const auto saved = textpresets::load(storage::readJson(fixture.paths.preferences()));
        QCOMPARE(saved.first().name, QString("Evening"));
        QCOMPARE(saved.first().quarterPoints, 46);
    }
    QVERIFY(fixture.press("textPresetAll"));
    QTRY_VERIFY(fixture.visible("textPresetGallery"));
    QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
    if (screenshots) {
        // Previews render on the engine worker; give each one its paint.
        QTest::qWait(100);
        QTRY_VERIFY_WITH_TIMEOUT(settled(), 30000);
        QVERIFY(scene("text-presets-all"));
    }
    // A long press on a tile opens its actions instead of applying it.
    auto *grid = fixture.widget("textPresetGrid");
    QVERIFY(grid);
    // A phone in portrait shows one tile per row, so the second tile is
    // below the first, not beside it.
    const bool singleColumn = isNarrowWidth(grid->width(), ui::density());
    const QPoint second = singleColumn ? QPoint(grid->width() / 2, grid->height() / 2)
                                       : QPoint(grid->width() * 3 / 4, grid->height() / 6);
    QTest::mousePress(grid, Qt::LeftButton, {}, second);
    QTRY_VERIFY(fixture.visible("textPresetActions"));
    QTest::mouseRelease(grid, Qt::LeftButton, {}, second);
    QVERIFY(fixture.visible("textPresetGallery"));
    QVERIFY(scene("text-presets-actions"));
    if (screenshots) {
        QTest::keyClick(fixture.widget("textPresetActions"), Qt::Key_Escape);
        QTRY_VERIFY(!fixture.visible("textPresetActions"));
    } else {
        // Rename is the header's edit cell; it opens the name dialog on the preset's name.
        QVERIFY(fixture.press("textPresetRename"));
        QTRY_VERIFY(!fixture.visible("textPresetActions"));
        QTRY_VERIFY(fixture.visible("textPresetNameInput"));
        QCOMPARE(fixture.window.readerWindow()
                         ->findChild<QLineEdit *>("textPresetNameInput")
                         ->text(),
                 // Save current text is first, then the newest custom preset.
                 QString("Evening"));
        QVERIFY(fixture.press("textPresetNameCancel"));
        QTRY_VERIFY(!fixture.visible("textPresetName"));
    }
    QVERIFY(fixture.press("textPresetGalleryClose"));
    QTRY_VERIFY(!fixture.visible("textPresetGallery"));
    // Leave the text and the closed cards as they were.
    if (screenshots) {
        // Kobalt is the text the book started with. The size buttons can be
        // on the panel's second page on short screens.
        QVERIFY(fixture.press("textPreset_kobalt"));
        QTRY_VERIFY_WITH_TIMEOUT(settled() && !fixture.visible("textPresetUpdate"), 30000);
    }
    QVERIFY(fixture.press("textPresetToggle"));
    QTRY_VERIFY(!fixture.visible("textPreset_kobalt"));
    if (screenshots)
        QCOMPARE(fixture.state().value("font_pixels"), original.value("font_pixels"));
}

// The same real-widget tour supplies integration checks and screenshot scenes.
void formattingWarningTour(Fixture &fixture, const QString &name = {});

void memoryLimitWarningTour(Fixture &fixture, const QString &name = {});

void tour(Fixture &fixture, const QString &name, bool screenshots);
void checkPercentageFormat(int preset, bool dark, bool screenshots);

int previewBodyLineCount(QWidget *previewMap);

void checkHeaderFooterSizes(int preset, bool dark);

// The plain menu shows the current book progress and hides it when a panel opens.
void checkMenuBookProgress(int preset, bool dark);

// Stats keeps full-size pins clear of its figures, chart and navigation.
void checkStatsPins(Fixture &fixture, int pins);

void checkResourceFolders(int preset, bool dark);

void checkCustomPinnedBookmarks(int preset, bool dark);

void checkPinnedBookmarks(int preset, bool dark);

void checkPageAnimationCompatibility(int preset, bool dark);

void checkImageViewer(int preset, bool dark, bool screenshots);

// Exercise the production settings modal and preserve unrelated button profiles.
void buttonMapping(Fixture &fixture, const QString &name, bool volume);

void checkAndroidBrightness(int preset, bool dark, bool supportsWarmth, bool screenshots = false);

// The end handle extends across a page turn and can end the draft back on the previous page.
void checkAnnotationPageEndMenu(int preset, bool dark, bool vertical = false,
                                bool smallText = false);

void checkReadingCards(int preset, bool dark, bool vertical, bool customFont = false);
} // namespace desktop_tests
