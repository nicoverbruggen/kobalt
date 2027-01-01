#include "activity_controller.h"
#include "activity_view.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/reader/settings/preferences_store.h"
#include "library/cover_thumbnails.h"
#include "platform/api/reader_host_services.h"
#include "settings/features.h"
#include "reading/reader_session.h"
#include "reading/reading_book.h"
#include "storage/activity_records.h"
#include "storage/bookmark_store.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "platform/api/display_refresh.h"
#include "reading/reading_activity.h"
#include "reading/reading_progress.h"
#include "support/strings.h"
#include "ui/style/look.h"
#include <QDateTime>
#include <QLabel>
#include <QUrl>
#include <utility>

#ifndef KOBALT_ACTIVITY_CALENDAR_COLORS
#  define KOBALT_ACTIVITY_CALENDAR_COLORS 1
#endif

namespace kobalt::reader {
using kobalt::platform::textRefresh;

namespace {
// Today's reading for the Activity row: "Just started reading", "30 min
// today" or "1h 30m today".
QString todayCaption(qint64 milliseconds)
{
    const qint64 minutes = qMax<qint64>(0, (milliseconds + 30000) / 60000);
    if (!minutes)
        return strings::get("activity.row_started");
    return minutes < 60 ? strings::get("activity.row_minutes").arg(minutes)
                        : strings::get("activity.row_hours").arg(minutes / 60).arg(minutes % 60);
}

// Rows and pages appear as the records arrive, so each load prepares them
// for the e-ink update again.
void prepareRefresh(QWidget *view)
{
    textRefresh(view);
    for (auto *widget : view->findChildren<QWidget *>())
        textRefresh(widget);
}
} // namespace

ActivityController::ActivityController(ReadingBook &book, std::function<qint64()> clock,
                                       std::function<void()> refresh,
                                       std::function<void(const ReaderNotice &)> showNotice)
    : book(book),
      clock(std::move(clock)),
      refresh(std::move(refresh)),
      showNotice(std::move(showNotice))
{
}

ActivityController::~ActivityController()
{
    detach();
}

void ActivityController::attach(ChapterGraph &stats)
{
    graph = &stats;
    graph->setActivity(lastCaption);
}

void ActivityController::detach()
{
    ++bookRequest;
    covers.reset();
    if (graph)
        graph->activityRequested = {};
    if (panel) {
        panel->fullHistoryRequested = {};
        panel->closed = {};
        panel->hideRequested = {};
        panel->deleteRequested = {};
        panel->bookRequested = {};
        panel->coversRequested = {};
    }
    if (welcomeNotice)
        welcomeNotice->dismissed = {};
    if (deleteDialog)
        deleteDialog->dismissed = {};
    deleteDialog.clear();
    graph.clear();
    panel.clear();
    welcomeNotice.clear();
}

bool ActivityController::available(const QJsonObject &preferences) const
{
    return book.tracksReadingHistory() && features::enabled(preferences, features::Activity);
}

bool ActivityController::isOpen() const
{
    return panel && !panel->isHidden();
}

QWidget *ActivityController::view() const
{
    return panel.data();
}

bool ActivityController::ownsPageButtons(const QWidget *target) const
{
    return panel && panel.data() == target;
}

void ActivityController::addOverlays(OverlayManager::Inventory &inventory) const
{
    using Role = OverlayManager::Role;
    using Removal = OverlayManager::Removal;
    // Activity raises its own dialogs over the view.
    inventory.add({
            { welcomeNotice.data(), Role::Panel, Removal::Warnings },
            { deleteDialog.data(), Role::Panel, Removal::Warnings },
            { panel.data(), Role::Control, Removal::Warnings },
    });
}

QString ActivityController::currentBookKey() const
{
    return BookmarkStore::bookKey(book.identity(), book.fingerprint());
}

QDate ActivityController::currentDate() const
{
    return activity::localDate(clock ? clock() : QDateTime::currentMSecsSinceEpoch());
}

// Read full history when the reader visits a detail tab.
void ActivityController::load()
{
    if (!book.tracksReadingHistory())
        return;
    if (!store)
        store = std::make_unique<ActivityRecordStore>(book.paths().directory);
    using Scope = ActivityRecordStore::Scope;
    const auto scope = !isOpen()        ? Scope::Caption
            : panel->needsFullHistory() ? Scope::Full
                                        : Scope::Overview;
    const auto today = currentDate();
    const auto unsaved = book.readingDays();

    struct Result
    {
        activity::Summary summary;
        bool empty = false;
    };

    auto result = std::make_shared<Result>();
    QPointer<ActivityController> guard(this);
    store->load(
            book.readingOpeningId(), today,
            [result, today, unsaved, scope](ActivityRecords &records) {
                if (scope == Scope::Overview) {
                    result->summary = activity::summarizeOverview(records, today, unsaved);
                    result->empty = result->summary.days.isEmpty() && records.sessions.isEmpty();
                    records = {};
                } else if (scope == Scope::Full) {
                    result->summary = activity::summarize(records, today, unsaved);
                } else {
                    const auto caption = activity::summarizeCaption(records, today, unsaved);
                    result->summary.todayMilliseconds = caption.todayMilliseconds;
                    result->summary.current = caption.current;
                }
            },
            [guard, result, scope](bool ok, ActivityRecords records) {
                if (!guard)
                    return;
                if (!ok) {
                    if (scope != Scope::Caption && guard->isOpen())
                        guard->panel->setUnavailable();
                    return;
                }
                const auto time = todayCaption(result->summary.todayMilliseconds);
                guard->lastCaption = result->summary.current.days >= 2
                        ? strings::get("activity.row_streak")
                                  .arg(time)
                                  .arg(result->summary.current.days)
                        : time;
                if (guard->graph)
                    guard->graph->setActivity(guard->lastCaption);
                if (scope == Scope::Caption || !guard->isOpen())
                    return;
                if (scope == Scope::Overview) {
                    guard->panel->setOverview(std::move(result->summary), result->empty);
                } else {
                    guard->panel->setRecords(std::move(records), std::move(result->summary));
                }
                const auto currentBook = guard->currentBookKey();
                if (guard->panel->bookOpen(currentBook))
                    guard->mapBook(currentBook);
                prepareRefresh(guard->panel);
            },
            scope, unsaved);
}

// Hiding keeps the book's time and only takes it out of the lists, so it
// needs no confirmation. Both changes are written on the profile writer.
void ActivityController::hideBook(const QString &key, bool hidden)
{
    if (!isOpen() || !store)
        return;
    QPointer<ActivityController> guard(this);
    store->hide(key, hidden, [guard](bool ok) {
        if (guard)
            guard->finishEdit(ok);
    });
}

void ActivityController::deleteBook(const QString &key, const QString &title)
{
    if (!isOpen() || !store || deleteDialog || key == currentBookKey())
        return;
    auto *choice = new ui::ChoiceModal(
            panel->parentWidget(),
            { strings::get("activity.delete_detail").arg(title),
              strings::get("activity.delete_title"),
              {} },
            { strings::get("common.cancel"), "activityKeepBook" },
            { strings::get("activity.delete_confirm"), "activityConfirmDelete" });
    deleteDialog = choice;
    choice->setObjectName("activityDelete");
    choice->setDimmed(true);
    choice->setGeometry(panel->parentWidget()->rect());
    ui::setTreeLook(choice->descriptionLabel(),
                    ui::looks::font(ui::metrics::chrome::descriptionText).captionInk());
    QPointer<ActivityController> guard(this);
    const auto finish = [modal = deleteDialog, guard, key, opening = visit](bool remove) {
        if (!guard || !modal || guard->deleteDialog != modal)
            return;
        guard->deleteDialog.clear();
        modal->hide();
        modal->deleteLater();
        if (!remove || !guard || !guard->isOpen() || guard->visit != opening || !guard->store)
            return;
        guard->store->remove(key, guard->book.readingOpeningId(), [guard, key, opening](bool ok) {
            if (!guard)
                return;
            if (ok) {
                guard->book.reloadTodayReading();
                // Only the visit that asked shows the removed book.
                if (guard->isOpen() && guard->visit == opening)
                    guard->panel->closeBook(key);
                else if (!guard->isOpen())
                    guard->refresh();
            }
            guard->finishEdit(ok);
        });
    };
    connect(choice->secondaryButton(), &QPushButton::clicked, choice, [finish] { finish(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, choice, [finish] { finish(true); });
    choice->dismissed = [finish] { finish(false); };
    prepareRefresh(choice);
    choice->show();
    choice->raise();
    refresh();
}

// The result can arrive after Activity closed or opened again. A failure is
// reported either way, and the open lists and Stats read the history again.
void ActivityController::finishEdit(bool ok)
{
    if (!ok)
        showNotice({ strings::get("activity.title"), strings::get("activity.change_not_saved"),
                     QStringLiteral("activityWriteError") });
    if (isOpen() || (graph && !graph->isHidden()))
        load();
}

void ActivityController::open(QWidget *parent, const std::function<QRect()> &bounds,
                              const std::function<bool()> &colorDisplay,
                              const QJsonObject &preferences, PreferencesStore &preferenceStore)
{
    if (isOpen() || !available(preferences))
        return;
    book.session()->cancelPendingTurn();
    ++visit;
    if (!panel) {
        const bool calendarColors =
                KOBALT_ACTIVITY_CALENDAR_COLORS && colorDisplay && colorDisplay();
        panel = new ActivityView(parent, calendarColors);
        panel->fullHistoryRequested = [this] { load(); };
        panel->closed = [this] { close(); };
        panel->hideRequested = [this](const QString &key, bool hidden) { hideBook(key, hidden); };
        panel->deleteRequested = [this](const QString &key, const QString &title) {
            deleteBook(key, title);
        };
        panel->bookRequested = [this](const QString &key) { mapBook(key); };
        panel->coversRequested = [this](const QVector<activity::BookTotal> &books, QSize size) {
            loadCovers(books, size);
        };
        prepareRefresh(panel);
    }
    panel->setGeometry(bounds());
    panel->setCurrentBook(currentBookKey());
    panel->show();
    panel->raise();
    // The open book's routine save runs now instead of later, in the
    // background, so Activity lists the current session with today's time.
    // The writer thread runs jobs in the order they are posted, so the save
    // lands before the read.
    book.saveReadingActivity();
    load();
    if (!preferences.value(QStringLiteral("activity_welcome_seen")).toBool(false))
        showWelcome(preferenceStore);
    refresh();
}

// History lives on this device only and does not sync, so the first opening
// says so once. The choice is saved on the writer thread; a failed save shows
// the welcome again next time, which costs nothing.
void ActivityController::showWelcome(PreferencesStore &preferenceStore)
{
    if (welcomeNotice)
        return;
    auto *notice = new ui::NoticeModal(panel->parentWidget(),
                                       { strings::get("activity.welcome_description"),
                                         strings::get("activity.welcome_title"),
                                         {},
                                         "activityWelcomeTitle" },
                                       { strings::get("common.ok"), "activityWelcomeClose" });
    welcomeNotice = notice;
    notice->setObjectName("activityWelcome");
    notice->descriptionLabel()->setObjectName("activityWelcomeText");
    notice->setGeometry(panel->parentWidget()->rect());
    QPointer<ActivityController> guard(this);
    const auto dismiss = [guard, notice = welcomeNotice] {
        if (!guard || !notice || guard->welcomeNotice != notice)
            return;
        notice->hide();
        notice->deleteLater();
        guard->welcomeNotice.clear();
    };
    notice->dismissed = dismiss;
    connect(notice->primaryButton(), &QPushButton::clicked, this, dismiss);
    prepareRefresh(notice);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    preferenceStore.markActivityWelcomeSeen();
}

// Covers come from the book files. A sideloaded book's identity is its file;
// otherwise the source key names it when it is a path. Other books, such as
// Android's document-provider books, keep the placeholder.
void ActivityController::loadCovers(const QVector<activity::BookTotal> &books, QSize size)
{
    if (!isOpen())
        return;
    if (!covers)
        covers = std::make_unique<library::CoverThumbnails>(book.paths().previews()
                                                            + QStringLiteral("/activity-covers"));
    QVector<QPair<QString, QString>> files;
    for (const auto &item : books) {
        const QUrl identity(item.identity);
        // Nickel identities can contain literal #, ? and percent sequences.
        const auto file = item.sourceKey.startsWith('/') ? item.sourceKey
                : identity.isLocalFile()                 ? identity.toLocalFile()
                                                         : QString();
        files.append({ item.book, file });
    }
    QPointer<ActivityController> guard(this);
    covers->request(
            files, size,
            [guard](const QString &key, const QImage &cover, bool missing) {
                if (guard && guard->isOpen())
                    guard->panel->setCover(key, cover, missing);
            },
            book.paths().directory);
}

void ActivityController::close()
{
    if (!isOpen())
        return;
    ++bookRequest;
    panel->hide();
    panel->reset();
    // Covers still being read are not needed any more; the loader stops
    // without waiting, and the disk cache keeps the covers already read.
    covers.reset();
    refresh();
}

// The open book's sessions get their place in the current layout, so its page
// can show how far each session went and the progress over time.
void ActivityController::mapBook(const QString &key)
{
    const auto request = ++bookRequest;
    if (!isOpen() || key != currentBookKey())
        return;
    const auto sessions = panel->bookSessions(key, currentDate());
    QStringList positions;
    QVector<qint64> starts;
    for (const auto &item : sessions) {
        positions << item.startPosition << item.endPosition;
        starts.append(item.started);
    }
    ActivityOpenBook open;
    open.book = key;
    open.percent = book.finishedHere() ? 100 : book.session()->mainPercent();
    open.remainingMilliseconds = book.estimates().bookMilliseconds;
    panel->setOpenBook(open);
    if (positions.isEmpty())
        return;
    QPointer<ActivityController> guard(this);
    book.session()->bookmarkPages(
            positions, [guard, request, starts, open](QVector<int> pages) mutable {
                if (!guard || !guard->isOpen() || guard->bookRequest != request
                    || !guard->panel->bookOpen(open.book) || pages.size() != 2 * starts.size())
                    return;
                const int total = guard->book.session()->bookPages();
                for (int index = 0; index < starts.size(); ++index) {
                    const int start = pages[2 * index], end = pages[2 * index + 1];
                    if (start < 0 || end < 0 || total <= 0)
                        continue;
                    open.ranges.insert(
                            starts[index],
                            { pageProgressPercent(start, total), pageProgressPercent(end, total) });
                }
                guard->panel->setOpenBook(open);
                prepareRefresh(guard->panel);
                guard->refresh();
            });
}
} // namespace kobalt::reader
