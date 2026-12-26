#include "device.h"
#include "files.h"
#include "player.h"
#include "app/messages/benchmark_message.h"
#include "build_info.h"
#include "dictionaries/stardict.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QTimer>
#include <memory>

namespace kobalt::scenario {
namespace {
const char *const eventLogs[] = { "events.jsonl", "events.jsonl.previous" };

QString stoppedLog(const QString &directory, const char *name)
{
    return directory + QStringLiteral("/stopped-") + QLatin1String(name);
}
} // namespace

bool DeviceRun::prepare(const QString &home)
{
    directory = QDir(home).absoluteFilePath("eval");
    if (!QDir().mkpath(directory + "/kobalt-eval"))
        return false;
    QFile source(":/eval/tools/eval/scenarios.json");
    if (!source.open(QIODevice::ReadOnly))
        return false;
    const auto bytes = source.readAll();
    catalog = QJsonDocument::fromJson(bytes).object();
    // The package embeds the books that its scenarios can open.
    const auto fixtures = catalog.value("books").toObject();
    for (auto it = fixtures.begin(); it != fixtures.end(); ++it) {
        const auto fixture = it.value().toObject();
        const QString embedded = ":/eval/" + fixture.value("file").toString();
        if (!QFileInfo(embedded).isFile())
            continue;
        const auto path = directory + "/kobalt-eval/" + QFileInfo(embedded).fileName();
        if ((!QFile::exists(path) && !QFile::copy(embedded, path))
            || !matchesDigest(path, fixture.value("sha256").toString()))
            return false;
        books[it.key()] = path;
    }
    if (!books.contains("benchmark"))
        return false;
    stopped = Journal::stoppedIn(Journal::path(directory));
    // Each run starts from the defaults. The log of a run that stopped is
    // evidence, so keep the first one until the next run starts.
    const bool keepLog = !stopped.isEmpty() && !QFile::exists(stoppedLog(directory, eventLogs[0]));
    for (const auto *name : eventLogs) {
        if (stopped.isEmpty())
            QFile::remove(stoppedLog(directory, name));
        else if (keepLog)
            QFile::rename(directory + "/profile/diagnostics/" + name, stoppedLog(directory, name));
    }
    if (!QDir(directory + "/profile").removeRecursively())
        return false;
    // Prepare the dictionary here, because the run looks for one before it
    // opens a book.
    const QDir dictionary(":/eval/tests/fixtures/validation-dictionary");
    const auto dictionaries = directory + "/profile/dictionaries";
    if (!QDir().mkpath(dictionaries))
        return false;
    for (const auto &name : dictionary.entryList(QDir::Files)) {
        const auto path = dictionaries + '/' + name;
        if (!QFile::copy(dictionary.filePath(name), path))
            return false;
    }
    FolderDictionaries::prepare(dictionaries);
    header["kind"] = "kobalt-device-run";
    header["version"] = QCoreApplication::applicationVersion();
    header["qt"] = qVersion();
    header["commit"] = kobaltCommit;
    header["modified"] = bool(KOBALT_COMMIT_MODIFIED);
    header["book"] = "benchmark";
    header["isolated_profile"] = true;
    header["suite_sha256"] = QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    return true;
}

namespace {
// The folder as a computer shows it over USB.
QString usbFolder(QString path)
{
    for (const auto *root : { "/mnt/us/", "/mnt/ext1/" })
        if (path.startsWith(QLatin1String(root)))
            return path.mid(int(qstrlen(root)));
    return path;
}

void showResult(QWidget &window, const ReaderNotice &notice)
{
    const ui::ModalContent content{ notice.message, notice.title, {} };
    const ui::ModalAction confirm{ strings::get("common.ok"), "benchmarkNoticeConfirm" };
    ui::ModalOverlay *dialog;
    QPushButton *close;
    if (notice.accepted) {
        auto *choice = new ui::ChoiceModal(&window, content, confirm,
                                           { notice.action, "benchmarkNoticeAction" });
        QObject::connect(choice->primaryButton(), &QPushButton::clicked, choice,
                         [choice, accepted = notice.accepted] {
                             choice->hide();
                             choice->deleteLater();
                             accepted();
                         });
        close = choice->secondaryButton();
        dialog = choice;
    } else {
        auto *result = new ui::NoticeModal(&window, content, confirm);
        close = result->primaryButton();
        dialog = result;
    }
    dialog->setObjectName(notice.name);
    dialog->dismissed = [&window] { window.close(); };
    QObject::connect(close, &QPushButton::clicked, &window, &QWidget::close);
    // The window under it has no theme of its own.
    ui::applyReaderPalette(dialog, ui::readerPalette(window.palette(), false));
    dialog->show();
    dialog->raise();
    close->setFocus();
}

// Sees that the window closes, for example because of USB or a signal.
class CloseWatch : public QObject
{
public:
    explicit CloseWatch(QWidget &window)
    {
        window.installEventFilter(this);
        connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { closing = true; });
    }

    bool closing = false;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        closing = closing || event->type() == QEvent::Close;
        return false;
    }
};
} // namespace

void DeviceRun::start(QWidget &window, ReaderLifecycleController &controller, QGraphicsView &canvas,
                      const ReaderHostServices &services, std::function<void(const QString &)> open)
{
    auto dictionary =
            services.integrations.dictionary ? services.integrations.dictionary() : nullptr;
    const bool dictionaries = dictionary && !dictionary->choices().isEmpty();
    const auto light = services.hardware.lightAvailable;
    // Android owns rotation and sleep. PocketBook also owns its sleep screen.
    const bool sleepScreens =
            !services.display.systemRotation && services.hardware.brand != ReaderBrand::PocketBook;
    QTimer::singleShot(
            0, &window,
            [this, &window, &controller, &canvas, services, open, dictionaries, light,
             sleepScreens] {
                Host host;
                host.reader = [&] { return controller.window(); };
                host.idle = [&] { return controller.idle(); };
                host.busy = [&] {
                    if (busy && busy())
                        return true;
                    auto *reader = controller.window();
                    return reader && reader->automation().busy();
                };
                host.opens = [&](const QString &key) { return books.contains(key); };
                host.open = [&](const QString &key) {
                    if (!host.opens(key))
                        return false;
                    open(books.value(key));
                    return true;
                };
                host.forget = [&](const QString &) {
                    controller.discardPreparedFonts();
                    return clearCaches(writer, storage::Paths{ directory + "/profile/config" });
                };
                host.dictionary = [dictionaries] { return dictionaries; };
                host.light = light;
                // Kindle turns the reader canvas. PocketBook turns the screen.
                host.rotation = [&] { return !services.display.systemRotation; };
                host.sleepScreens = [sleepScreens] { return sleepScreens; };
                host.locate = [&](QWidget *widget,
                                  const QPoint &point) -> QPair<QWindow *, QPointF> {
                    auto *reader = controller.window();
                    if (!reader)
                        return {};
                    auto *viewport = canvas.viewport();
                    const auto at = canvas.mapFromScene(widget->mapTo(reader, point));
                    return { viewport->window()->windowHandle(),
                             viewport->mapTo(viewport->window(), at) };
                };
                const auto finish = [&window, unattended = unattended](const ReaderNotice &notice) {
                    if (unattended)
                        window.close();
                    else
                        showResult(window, notice);
                };
                const auto folder = usbFolder(directory);
                const BenchmarkTitles titles(catalog);
                if (!stopped.isEmpty()) {
                    saveStoppedReport(writer, directory, [](bool) { });
                    finish(benchmarkStoppedNotice(
                            stopped, folder, titles,
                            [this, &window, &controller, &canvas, services, open] {
                                stopped.clear();
                                for (const auto *name : eventLogs)
                                    QFile::remove(stoppedLog(directory, name));
                                start(window, controller, canvas, services, open);
                            }));
                    return;
                }
                CloseWatch watch(window);
                Journal journal(writer, Journal::path(directory), header);
                Options options;
                options.checks = true;
                options.scratchProfile = true;
                options.started = [&](const QString &id) { return journal.started(id); };
                options.finished = [&](const QJsonObject &result) { journal.finished(result); };
                options.closing = [&] { return watch.closing; };
                QElapsedTimer timer;
                timer.start();
                const auto results = run(catalog, host, options);
                // The journal then says where the run stopped.
                if (watch.closing)
                    return;
                header["duration_ms"] = timer.elapsed();
                header["result_count"] = int(results.size());
                header["outcomes"] = outcomes(results);
                const auto report = [finish, results, folder, titles](bool saved) {
                    if (!saved)
                        qCritical("Could not save benchmark results");
                    finish(benchmarkNotice(results, saved, folder, titles));
                };
                if (journal.good())
                    saveResults(writer, directory + "/scenarios.jsonl", header, results, report);
                else
                    report(false);
            });
}
} // namespace kobalt::scenario
