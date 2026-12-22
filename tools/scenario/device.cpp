#include "device.h"
#include "files.h"
#include "player.h"
#include "build_info.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QTimer>
#include <memory>

namespace kobalt::scenario {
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
    const auto fixture = catalog.value("books").toObject().value("benchmark").toObject();
    book = directory + "/kobalt-eval/kobalt-benchmark.kepub.epub";
    if (!QFile::exists(book) && !QFile::copy(":/eval/" + fixture.value("file").toString(), book))
        return false;
    if (!pairedBook(directory, book, fixture.value("sha256").toString()))
        return false;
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

void DeviceRun::start(QWidget &window, ReaderLifecycleController &controller, QGraphicsView &canvas,
                      const ReaderHostServices &services, std::function<void(const QString &)> open)
{
    auto dictionary =
            services.integrations.dictionary ? services.integrations.dictionary() : nullptr;
    const bool dictionaries = dictionary && !dictionary->choices().isEmpty();
    QTimer::singleShot(0, &window, [this, &window, &controller, &canvas, open, dictionaries] {
        auto writer = std::make_shared<storage::RecordWriter>();
        Host host;
        host.reader = [&] { return controller.window(); };
        host.idle = [&] { return controller.idle(); };
        host.busy = [&] {
            auto *reader = controller.window();
            return reader && reader->automation().busy();
        };
        host.opens = [](const QString &key) { return key == "benchmark"; };
        host.open = [&](const QString &key) {
            if (!host.opens(key))
                return false;
            open(book);
            return true;
        };
        host.forget = [&](const QString &) {
            controller.discardPreparedFonts();
            return clearCaches(*writer, storage::Paths{ directory + "/profile/config" });
        };
        host.dictionary = [dictionaries] { return dictionaries; };
        host.locate = [&](QWidget *widget, const QPoint &point) -> QPair<QWindow *, QPointF> {
            auto *reader = controller.window();
            if (!reader)
                return {};
            auto *viewport = canvas.viewport();
            const auto at = canvas.mapFromScene(widget->mapTo(reader, point));
            return { viewport->window()->windowHandle(), viewport->mapTo(viewport->window(), at) };
        };
        QElapsedTimer timer;
        timer.start();
        const auto results = run(catalog, host);
        header["duration_ms"] = timer.elapsed();
        header["result_count"] = int(results.size());
        saveResults(*writer, directory + "/scenarios.jsonl", header, results,
                    [writer, &window](bool saved) {
                        if (!saved)
                            qCritical("Could not save benchmark results");
                        window.close();
                    });
    });
}
} // namespace kobalt::scenario
