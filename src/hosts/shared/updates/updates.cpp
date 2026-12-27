#include "ota.h"
#include "dialog_theme.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/controls/progress_bar.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/metrics.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QPointer>
#include <QThread>
#include <QSet>
#include <QSqlDatabase>
#include <QFileInfo>

namespace kobalt::readerota {
namespace {
// Only accessed on the GUI thread. aboutToQuit drains any outstanding
// operations before the application releases storage to the firmware.
QSet<QThread *> workers;

template <typename Work, typename Done>
void run(Work work, Done done)
{
    auto result = std::make_shared<decltype(work())>();
    auto *thread = QThread::create([work, result] { *result = work(); });
    thread->setParent(qApp);
    workers.insert(thread);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, thread, [thread] {
        mainthread::AllowBlocking closing("application quits");
        mainthread::blocking("Drain reader update");
        thread->requestInterruption();
        thread->wait();
    });
    QObject::connect(
            thread, &QThread::finished, qApp,
            [thread, result, done] {
                workers.remove(thread);
                thread->deleteLater();
                done(*result);
            },
            Qt::QueuedConnection);
    thread->start();
}

enum class Phase { Idle, Preparing, Restarting, Ready };

void offerExit(QWidget *parent, const QPalette &palette)
{
    auto *choice = new ui::ChoiceModal(
            parent,
            { strings::get("about.reader_update_ready"), strings::get("about.update_title"), {} },
            { strings::get("about.update_not_now"), "updateLater" },
            { strings::get("reader.exit"), "exitAfterUpdate" });
    applyDialogTheme(choice, palette);
    choice->dismissed = [choice] {
        choice->hide();
        choice->deleteLater();
    };
    QObject::connect(choice->secondaryButton(), &QPushButton::clicked, choice, choice->dismissed);
    QObject::connect(choice->primaryButton(), &QPushButton::clicked, choice, [choice, parent] {
        choice->dismissed();
        parent->close();
    });
    choice->show();
    choice->raise();
    choice->fitCard();
    choice->secondaryButton()->setFocus();
}

class UpdateNotice final : public ui::NoticeModal
{
public:
    explicit UpdateNotice(QWidget *window)
        : NoticeModal(
                  window,
                  { strings::get("about.update_storage"), strings::get("about.update_title"), {} },
                  { strings::get("common.ok"), "closeUpdateResult" }),
          progressRow(new QWidget(card())),
          bar(new ui::ProgressBar(progressRow))
    {
        primaryButton()->hide();
        bar->setObjectName("readerUpdateProgress");
        auto *row = new QVBoxLayout(progressRow);
        row->setContentsMargins(ui::metrics::chrome::inset, 0, ui::metrics::chrome::inset,
                                ui::metrics::notice::cardMargins.bottom());
        row->addWidget(bar);
        card()->rows()->addWidget(progressRow);
    }

    void progress(UpdateStep step, int percent)
    {
        const char *key = nullptr;
        switch (step) {
        case UpdateStep::Download:
            key = "about.update_download";
            break;
        case UpdateStep::Verify:
            key = "about.update_verify";
            break;
        case UpdateStep::Unpack:
            key = "about.update_unpack";
            break;
        case UpdateStep::Install:
            key = "about.update_install";
            break;
        }
        const auto text = strings::get(key);
        if (descriptionLabel()->text() != text) {
            descriptionLabel()->setText(text);
            fitCard();
        }
        bar->setValue(percent);
    }

    QWidget *progressRow;
    ui::ProgressBar *bar;
};

bool transfer(const Installation &app, const QUrl &feed, const Release &release,
              const QPointer<UpdateNotice> &notice)
{
    QElapsedTimer painted;
    UpdateStep last = UpdateStep::Download;
    int previous = -1;
    return downloadRelease(app, feed, release, [&](UpdateStep step, qint64 count, qint64 total) {
        const int percent = total > 0 ? int(qMin(count, total) * 100 / total) : 100;
        // Limit e-ink updates before queueing work on the GUI thread. Always
        // show phase changes, even when the previous operation was short.
        if (step == last && painted.isValid() && (previous == percent || painted.elapsed() < 250))
            return;
        last = step;
        previous = percent;
        painted.start();
        qt::invoke(
                qApp,
                [notice, step, percent] {
                    if (notice)
                        notice->progress(step, percent);
                },
                Qt::QueuedConnection);
    });
}

void download(QWidget *window, const Installation &app, const QUrl &feed, const Release &release,
              const std::shared_ptr<Phase> &phase, const QPalette &palette, Restart restart)
{
    if (!window || *phase != Phase::Idle)
        return;
    *phase = Phase::Preparing;
    auto *notice = new UpdateNotice(window);
    applyDialogTheme(notice, palette);
    notice->show();
    notice->raise();
    notice->fitCard();
    const QPointer<UpdateNotice> guard(notice);
    run([app, feed, release, guard] { return transfer(app, feed, release, guard); },
        [guard, phase, palette, restart, build = release.build, target = app.target](bool ready) {
            *phase = ready ? (restart ? Phase::Restarting : Phase::Ready) : Phase::Idle;
            if (!guard)
                return;
            if (ready) {
                if (restart) {
                    // Submit the final frame before closing the input barrier.
                    // A save failure can still require an interactive retry.
                    guard->descriptionLabel()->setText(strings::get("about.reader_restarting"));
                    guard->bar->setValue(100);
                    guard->fitCard();
                    guard->repaint();
                }
                auto *parent = guard->parentWidget();
                guard->hide();
                guard->deleteLater();
                if (restart)
                    restart(build, [phase, target] {
                        // Kindle already scheduled this package for the next launch.
                        *phase = target == Target::Kindle ? Phase::Ready : Phase::Idle;
                    });
                else
                    offerExit(parent, palette);
                return;
            }
            guard->descriptionLabel()->setText(strings::get("about.reader_update_failed"));
            guard->progressRow->hide();
            guard->primaryButton()->show();
            guard->dismissed = [guard] {
                guard->hide();
                guard->deleteLater();
            };
            QObject::connect(guard->primaryButton(), &QPushButton::clicked, guard.data(),
                             guard->dismissed);
            guard->fitCard();
            guard->primaryButton()->setFocus();
        });
}
} // namespace

bool readyForProfile(const Installation &running, const QUrl &feed, bool &updated)
{
    updated = false;
    if (!running.slot.isEmpty()) {
        // Load the bundled driver before permitting any profile migration.
        const auto connection = QStringLiteral("reader-startup");
        bool opened = false;
        {
            auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
            database.setDatabaseName(QStringLiteral(":memory:"));
            opened = database.open();
        }
        QSqlDatabase::removeDatabase(connection);
        if (!opened) {
            qCritical("Cannot open the SQLite database for the reader startup check");
            return false;
        }
    }
    return (feed.isEmpty() && running.slot.isEmpty()
            && !QFileInfo::exists(running.profile() + "/.reader-build"))
            || confirm(running, &updated);
}

bool transferActive()
{
    return !workers.isEmpty();
}

void cancelTransfers()
{
    for (auto *worker : workers)
        worker->requestInterruption();
}

CheckForUpdate updater(QWidget *host, const Installation &app, const QUrl &feed,
                       SyncNetworkFactory network, std::function<QPalette()> palette,
                       Restart restart)
{
    if (feed.isEmpty() || !network)
        return {};
    auto radio = std::shared_ptr<SyncNetwork>(network());
    auto phase = std::make_shared<Phase>(Phase::Idle);
    return [window = QPointer<QWidget>(host), app, feed, radio, phase, restart,
            palette](UpdateChannel channel, UpdateCheckMode mode, UpdateOffer done) {
        if (!window)
            return;
        if (*phase == Phase::Ready && mode == UpdateCheckMode::Manual) {
            done({}, {});
            if (window)
                offerExit(window, palette());
            return;
        }
        if (*phase != Phase::Idle) {
            done(strings::get(*phase == Phase::Ready ? "about.reader_update_ready"
                                                     : "about.update_prepare"),
                 {});
            return;
        }
        const auto connected = [window, app, feed, channel, done, phase, restart,
                                palette](bool ok) {
            if (!window)
                return;
            if (!ok) {
                done(strings::get("about.update_failed"), {});
                return;
            }
            run([feed] { return fetchFeed(feed); },
                [window, app, feed, channel, done, phase, restart,
                 palette](const QByteArray &bytes) {
                    if (!window)
                        return;
                    Release release;
                    if (!selectRelease(bytes, channel, app.installed, release, app.target))
                        done(strings::get("about.update_failed"), {});
                    else if (!release.build)
                        done(strings::get("about.update_current"), {});
                    else
                        done(strings::get(app.target == Target::PocketBook
                                                  ? "about.pocketbook_update_offer"
                                                  : restart ? "about.reader_restart_offer"
                                                            : "about.reader_update_offer")
                                     .arg(release.version),
                             [window, app, feed, release, phase, restart, palette] {
                                 if (window)
                                     download(window, app, feed, release, phase, palette(),
                                              restart);
                             });
                });
        };
        if (mode == UpdateCheckMode::Automatic)
            connected(radio->connected());
        else
            radio->prepare(true, connected);
    };
}
} // namespace kobalt::readerota
