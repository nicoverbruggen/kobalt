#include "navigation_controller.h"
#include "link_panel.h"
#include "website_dialog.h"
#include "app/reader/panels/search_panel.h"
#include "app/reader/views/reading_page.h"
#include "engine/links.h"
#include "reading/reader_session.h"
#include "support/strings.h"
#include "ui/controls/page_scrubber.h"
#include "ui/panel_timing.h"
#include "ui/style/metrics.h"
#include <QPointer>
#include <utility>

namespace kobalt::reader {
NavigationController::NavigationController(ReaderSession &session, std::function<bool()> inactive,
                                           OverlayPiece<LinkPanel> &linkPanel,
                                           OverlayPiece<SearchPanel> &searchPanel)
    : session(session),
      linkPanel(linkPanel),
      searchPanel(searchPanel),
      inactive(std::move(inactive))
{
}

NavigationController::~NavigationController()
{
    cancelLink();
}

void NavigationController::addLinkOverlay(OverlayManager::Inventory &inventory) const
{
    inventory.add({ { confirmation.data(), OverlayManager::Role::Popup,
                      OverlayManager::Removal::Dialogs } });
}

void NavigationController::addControls(OverlayManager::Inventory &inventory) const
{
    inventory.add({
            { attachedScrubber.data(), OverlayManager::Role::Control,
              OverlayManager::Removal::Controls },
    });
}

void NavigationController::addPanels(OverlayManager::Inventory &inventory) const
{
    inventory.add({
            { linkPanel.built(), OverlayManager::Role::Panel, OverlayManager::Removal::Controls },
            { searchPanel.built(), OverlayManager::Role::Panel, OverlayManager::Removal::Controls },
    });
}

void NavigationController::detachPanels()
{
    cancelLink();
    stopSearch();
    if (auto *panel = searchPanel.built()) {
        panel->detach();
        panel->stop();
    }
    clearSearchReturn();
    if (auto *panel = linkPanel.built()) {
        panel->dismissed = {};
        panel->cardSizeChanged = {};
        panel->navigate = {};
    }
    if (confirmation)
        confirmation->dismissed = {};
    if (auto *website = dynamic_cast<WebsiteDialog *>(confirmation.data())) {
        website->openBrowser = {};
        website->browserAvailable = {};
    }
}

void NavigationController::resetPanels()
{
    linkPanel.reset();
    searchPanel.reset();
    confirmation.clear();
}

bool NavigationController::linksActive() const
{
    return resolving || confirmation || linkPanel.shown();
}

QWidget *NavigationController::linkDialog() const
{
    return confirmation.data();
}

QWidget *NavigationController::openWebsite(QWidget &window, const QString &target,
                                           std::function<bool()> available,
                                           std::function<bool(const QUrl &)> open)
{
    auto *dialog = new WebsiteDialog(&window);
    trackConfirmation(dialog);
    dialog->browserAvailable = std::move(available);
    dialog->openBrowser = std::move(open);
    dialog->open(target);
    return dialog;
}

void NavigationController::trackConfirmation(ui::ChoiceModal *dialog)
{
    confirmation = dialog;
    dialog->dismissed = [this, dialog] {
        if (confirmation != dialog)
            return;
        links.dismissLookup();
        links.updateReturn();
    };
}

QWidget *NavigationController::offerSection(QWidget &window, std::function<void()> go)
{
    auto *dialog = new ui::ChoiceModal(&window,
                                       { strings::get("link_panel.missing_anchor"),
                                         strings::get("link_panel.unavailable"),
                                         {} },
                                       { strings::get("common.cancel"), "sectionCancel" },
                                       { strings::get("link_panel.go_to_section"), "sectionGo" });
    dialog->setObjectName("sectionConfirmation");
    trackConfirmation(dialog);
    connect(dialog->secondaryButton(), &QPushButton::clicked, dialog, [dialog] {
        if (dialog->dismissed)
            dialog->dismissed();
    });
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dialog, go] {
        if (confirmation == dialog)
            go();
    });
    dialog->show();
    dialog->raise();
    dialog->setFocus();
    return dialog;
}

bool NavigationController::dismissLinks()
{
    cancelLink();
    const bool visible = linkPanel.shown();
    if (auto *panel = linkPanel.built())
        panel->dismiss();
    if (confirmation) {
        confirmation->hide();
        confirmation->deleteLater();
        confirmation.clear();
    }
    return visible;
}

void NavigationController::cancelLink()
{
    ++*linkEpoch;
    resolving = false;
}

bool NavigationController::openLink(ReadingPage &page, QPoint point, const QString &mode,
                                    bool direct, quint32 sourceTime, bool moreFootnotes)
{
    if (point.x() < 0 || point.x() >= page.width() || point.y() < 0
        || point.y() >= page.height() - page.topHeight() - page.bottomHeight())
        return false;
    const auto visible = session.pageLinks();
    const auto hit = linkAtPoint(visible, point, mode, int(ui::metrics::links::revealPadding),
                                 direct ? 0 : ui::px(6));
    if (hit.index < 0)
        return false;

    const auto &link = visible[hit.index];
    const auto bounds = hit.bounds;
    const bool verifyNote = direct && link.kind == LinkKind::Unresolved
            && (mode == "footnotes" || !bounds.contains(point));
    const QPoint pagePoint = point + QPoint(0, page.topHeight());
    links.dismissLookup();
    resolving = true;
    links.hideReveal();
    const auto epoch = ++*linkEpoch;
    links.blockRotation();
    QPointer<NavigationController> guard(this);
    ui::PanelTiming timing("footnote");
    // A lookup that cannot start, or whose page is gone before it ends,
    // must not leave the reader waiting for a link.
    const auto abandon = [guard, token = linkEpoch, epoch] {
        if (!guard || token->load() != epoch)
            return;
        guard->resolving = false;
        guard->links.dismissLookup();
        guard->links.settled();
    };
    const bool started = session.linkDetails(
            link.source,
            [guard, epoch, bounds, timing, verifyNote, pagePoint, rectangles = link.rectangles,
             sourceTime, view = QPointer<ReadingPage>(&page)](const LinkDetails &details) mutable {
                if (!guard || !view || guard->linkEpoch->load() != epoch || guard->links.hidden())
                    return;
                timing.stage("details");
                guard->resolving = false;
                if (verifyNote && details.kind != LinkKind::Footnote) {
                    guard->links.dismissLookup();
                    guard->links.replayTap(pagePoint, sourceTime);
                    return;
                }
                if (details.kind == LinkKind::None) {
                    guard->links.dismissLookup();
                    guard->links.updateReturn();
                    return;
                }
                if (verifyNote)
                    view->mark(rectangles);
                guard->links.present(details, bounds, timing);
                if (guard)
                    guard->links.settled();
            },
            [token = linkEpoch, epoch] { return token->load() == epoch; },
            { verifyNote, moreFootnotes }, abandon);
    if (!started) {
        abandon();
        return false;
    }
    // Unmarked references that need to be notes get feedback only after confirmation.
    if (!verifyNote)
        page.mark(link.rectangles);
    return true;
}

bool NavigationController::atPassage(const QString &position, const QString &noteReference) const
{
    const auto state = session.state();
    return state.value("position").toString() == position
            && state.value("note_reference").toString() == noteReference;
}

NavigationController::LinkVisit NavigationController::currentVisit(bool pinnedShortcut) const
{
    return { session.state().value("position").toString(),
             session.bookPage(),
             (session.chapterTitle().isEmpty() ? strings::get("reader.reading")
                                               : session.chapterTitle())
                     .toUpper(),
             pinnedShortcut,
             session.currentPrintedPosition(),
             session.layoutRevision(),
             session.paginationPending(),
             session.pageStart(),
             session.state().value("note_reference").toString() };
}

bool NavigationController::goToPassage(const QString &target, bool pinnedShortcut,
                                       const QString &noteReference)
{
    if (target.isEmpty() || session.busy() || inactive())
        return false;
    const auto origin = currentVisit(pinnedShortcut);
    if (!session.goTo(target, false, noteReference))
        return false;
    pendingPassage = origin;
    return true;
}

bool NavigationController::goToContents(const QString &value, bool auxiliary)
{
    if (session.busy() || inactive())
        return false;
    const auto origin = currentVisit();
    if (!(auxiliary ? session.goTo(value) : session.goToChapter(value.toInt())))
        return false;
    pendingPassage = origin;
    return true;
}

bool NavigationController::passageFrame() const
{
    return !session.busy() && (!pendingPassage.position.isEmpty() || returningTo >= 0);
}

void NavigationController::finishPassage()
{
    if (!session.busy() && !pendingPassage.position.isEmpty()) {
        // Accept the visit only after the engine confirms a different passage.
        const auto origin = std::exchange(pendingPassage, {});
        if (session.error().isEmpty() && !atPassage(origin.position, origin.noteReference)) {
            returnToSearchResults = false;
            // One return point covers a chain of pinned reference shortcuts.
            // Ordinary links can still nest above it and return normally.
            if (!origin.pinnedShortcut || linkHistory.isEmpty()
                || !linkHistory.last().pinnedShortcut)
                linkHistory.append(origin);
        }
    }
    if (returningTo >= 0 && !session.busy()) {
        const int index = std::exchange(returningTo, -1);
        if (index < linkHistory.size()
            && atPassage(linkHistory[index].position, linkHistory[index].noteReference))
            linkHistory.resize(index);
    }
}

bool NavigationController::currentSearch(quint64 epoch) const
{
    return epoch == searchEpoch && !readerHidden();
}

void NavigationController::attachSearch(SearchPanel &panel,
                                        std::function<void(bool jumped)> dismiss,
                                        std::function<bool()> hidden)
{
    readerHidden = std::move(hidden);
    panel.requested = [this, &panel](const QString &query, bool changed) {
        if (changed) {
            captureSearchOrigin();
            searchOrigin.applyTo(panel);
        }
        const auto epoch = ++searchEpoch;
        QPointer<NavigationController> guard(this);
        const auto origin = searchScopePosition(searchOrigin.position, searchOrigin.noteReference);
        session.search(
                query,
                [guard, epoch, view = QPointer<SearchPanel>(&panel)](SearchBatch batch) {
                    if (guard && view && guard->currentSearch(epoch))
                        view->append(batch);
                },
                panel.scope(), origin, false, panel.options());
    };
    panel.detailsRequested = [this, &panel](QVector<SearchHit> hits,
                                            std::function<void(QVector<SearchHit>)> finished) {
        QPointer<NavigationController> guard(this);
        const auto origin = searchScopePosition(searchOrigin.position, searchOrigin.noteReference);
        session.searchDetails(std::move(hits), panel.scope(), origin,
                              [guard, epoch = searchEpoch, view = QPointer<SearchPanel>(&panel),
                               finished = std::move(finished)](QVector<SearchHit> resolved) {
                                  if (!guard || !view || !guard->currentSearch(epoch))
                                      return;
                                  if (!view->useScreens)
                                      for (auto &hit : resolved)
                                          hit.printedPage.clear();
                                  finished(std::move(resolved));
                              });
    };
    panel.dismissed = [dismiss] { dismiss(false); };
    panel.returnToStart = [this, dismiss] {
        if (session.busy() || inactive())
            return;
        // The previous results keep their origin until a new query replaces them.
        const auto origin = searchOrigin;
        stopSearch();
        clearSearchReturn();
        if (!atPassage(origin.position, origin.noteReference))
            session.goTo(origin.position, false, origin.noteReference);
        dismiss(true);
    };
    panel.selected = [this, dismiss](SearchHit hit) {
        if (session.busy() || inactive())
            return;
        stopSearch();
        clearSearchReturn();
        pendingSearchHit = { hit.start, hit.end };
        if (!session.goTo(hit.start, true))
            pendingSearchHit = {};
        dismiss(true);
    };
}

void NavigationController::SearchOrigin::applyTo(SearchPanel &panel) const
{
    panel.setOrigin(!position.isEmpty(), page, panel.useScreens ? printedPage : QString());
}

void NavigationController::captureSearchOrigin()
{
    searchOrigin = { session.state().value("position").toString(), session.currentPrintedPosition(),
                     session.state().value("note_reference").toString(), session.bookPage() };
}

void NavigationController::refreshSearchPagination(SearchPanel &panel)
{
    if (searchOrigin.position.isEmpty())
        return;
    // The reader may already be visiting a hit when the whole book is ready.
    const auto origin = searchOrigin.position;
    const auto reference = searchOrigin.noteReference;
    if (atPassage(origin, reference)) {
        searchOrigin.page = session.bookPage();
        searchOrigin.applyTo(panel);
    } else {
        QPointer<NavigationController> guard(this);
        const auto update = [guard, origin, reference,
                             view = QPointer<SearchPanel>(&panel)](int page) {
            if (!guard || !view || guard->searchOrigin.position != origin
                || guard->searchOrigin.noteReference != reference || page < 0)
                return;
            guard->searchOrigin.page = page;
            guard->searchOrigin.applyTo(*view);
        };
        if (reference.isEmpty())
            session.bookmarkPages({ origin },
                                  [update](QVector<int> pages) { update(pages.value(0, -1)); });
        else
            session.returnPage(origin, reference,
                               [update](const PassagePage &found) { update(found.bookPage); });
    }
    panel.refreshPagination(session.chapters());
}

const NavigationController::SearchOrigin &NavigationController::prepareSearch(const QString &query)
{
    if (!query.isEmpty() || searchOrigin.position.isEmpty())
        captureSearchOrigin();
    session.prepareSearch();
    return searchOrigin;
}

void NavigationController::finishSearchHit(ReadingPage &page)
{
    if (session.busy() || pendingSearchHit.start.isEmpty())
        return;
    const auto hit = std::exchange(pendingSearchHit, {});
    returnToSearchResults = session.error().isEmpty();
    const auto imageKey = session.image().cacheKey();
    QPointer<NavigationController> guard(this);
    session.rangeRects(hit.start, hit.end,
                       [guard, epoch = searchEpoch, imageKey,
                        view = QPointer<ReadingPage>(&page)](QVector<QRect> rects) {
                           if (guard && view && guard->currentSearch(epoch)
                               && view->image.cacheKey() == imageKey)
                               view->mark(rects);
                       });
}

void NavigationController::invalidateSearch()
{
    ++searchEpoch;
    pendingSearchHit = {};
}

void NavigationController::stopSearch()
{
    invalidateSearch();
    session.cancelSearch();
}

void NavigationController::releaseSearch(SearchPanel &panel)
{
    invalidateSearch();
    searchOrigin = {};
    returnToSearchResults = false;
    panel.releaseBook();
}

void NavigationController::stay()
{
    if (returnToSearchResults)
        returnToSearchResults = false;
    else
        linkHistory.clear();
}

void NavigationController::refreshReturnPage(int index)
{
    auto &visit = linkHistory[index];
    const auto layout = session.layoutRevision();
    const bool counting = session.paginationPending();
    const auto shown = session.pageStart();
    // Hybrid can finish counting before a turn adopts the whole book.
    const bool counted = visit.layout == layout && visit.counting == counting;
    // The start of the page is known only while its chapter is loaded.
    if (session.busy() || (counted && (!visit.pageStart.isEmpty() || visit.asked == shown)))
        return;
    if (visit.layout != layout)
        visit.pageStart.clear();
    if (!counted)
        visit.page = -1;
    visit.layout = layout;
    visit.counting = counting;
    visit.asked = shown;
    const auto position = visit.position;
    const auto reference = visit.noteReference;
    QPointer<NavigationController> guard(this);
    session.returnPage(
            position, reference,
            [guard, position, reference, index, layout, counting](const PassagePage &found) {
                if (!guard || index >= guard->linkHistory.size()
                    || (found.bookPage < 0 && found.start.isEmpty()))
                    return;
                auto &target = guard->linkHistory[index];
                if (target.position != position || target.noteReference != reference
                    || target.layout != layout || target.counting != counting)
                    return;
                if (found.bookPage >= 0)
                    target.page = found.bookPage;
                if (!found.start.isEmpty())
                    target.pageStart = found.start;
                if (!guard->inactive())
                    guard->links.updateReturn();
            });
}

int NavigationController::returnIndex() const
{
    const auto reference = session.state().value("note_reference").toString();
    const auto start = session.pageStart();
    // A new layout can move the passage to another page, so a page start
    // counts only in the layout it was read from.
    for (int i = int(linkHistory.size()) - 1; i >= 0; --i) {
        const auto &visit = linkHistory[i];
        if (atPassage(visit.position, visit.noteReference))
            continue;
        // Reflow can put a continuation beside body text. An ordinary turn
        // then clears the reference without changing the displayed page.
        // Two citations can also show the same note text on separate pages.
        const bool sameStart = visit.layout == session.layoutRevision() && !start.isEmpty()
                && visit.pageStart == start;
        if (sameStart
            && (reference == visit.noteReference
                || ((reference.isEmpty() || visit.noteReference.isEmpty())
                    && visit.page == session.bookPage())))
            continue;
        return i;
    }
    return -1;
}

NavigationController::ReturnAction NavigationController::returnAction(bool publisherPages,
                                                                      bool compactLabel,
                                                                      const QString &secondaryStyle)
{
    ReturnAction result;
    if (returnToSearchResults) {
        result.text = strings::get("search_panel.back_to_results");
        if (compactLabel)
            result.compact = strings::get("search_panel.search");
    } else if (!linkHistory.isEmpty()) {
        const auto index = returnIndex();
        if (index < 0)
            return result;
        refreshReturnPage(index);
        const auto &visit = linkHistory[index];
        const auto printed = publisherPages ? visit.printedPage : QString();
        const auto number =
                printed.isEmpty() ? session.displayPageLabel(visit.page, secondaryStyle) : printed;
        if (number.isEmpty()) {
            result.text = strings::get("reader.return_to_passage");
        } else {
            const bool screen = printed.isEmpty() && publisherPages;
            result.text = strings::get(screen ? "reader.return_screen" : "reader.return_page")
                                  .arg(number);
            if (compactLabel)
                result.compact =
                        strings::get(screen ? "reader.screen_number" : "search_panel.page_number")
                                .arg(number);
        }
        result.chapter = visit.chapter;
        if (!visit.chapter.isEmpty())
            result.note = strings::get("reader.jumped_from_chapter").arg(visit.chapter);
    }
    return result;
}

QStringList NavigationController::historyPositions() const
{
    QStringList positions;
    for (const auto &visit : linkHistory)
        positions.append(visit.position);
    if (!searchOrigin.position.isEmpty())
        positions.append(searchOrigin.position);
    return positions;
}

void NavigationController::updatePrintedPages(const QHash<QString, QString> &labels)
{
    for (auto &visit : linkHistory)
        if (labels.contains(visit.position))
            visit.printedPage = labels.value(visit.position);
    if (labels.contains(searchOrigin.position))
        searchOrigin.printedPage = labels.value(searchOrigin.position);
}

void NavigationController::returnToOrigin(const std::function<void()> &openSearch,
                                          const std::function<void()> &finishJump)
{
    if (!attachedScrubber || session.busy() || inactive())
        return;
    if (returnToSearchResults) {
        openSearch();
        return;
    }
    const auto index = returnIndex();
    if (index < 0)
        return;
    if (session.goTo(linkHistory[index].position, false, linkHistory[index].noteReference))
        returningTo = index;
    finishJump();
}

void NavigationController::attachScrubber(ui::PageScrubber &control, ReadingPage &page,
                                          std::function<QStringList()> bookmarkPositions,
                                          std::function<void(bool)> accepted)
{
    attachedScrubber = &control;
    control.previewRequested = [this, &control, &page, bookmarkPositions](QVector<int> targets,
                                                                          QSize bounds) {
        if (inactive())
            return;
        if (session.state().contains("book_fraction")) {
            const int target = targets.first();
            const int current =
                    int(session.page() > 0 || session.state().value("continues_before").toBool());
            control.setCurrentPageBookmarked(page.bookmarked);
            QPointer<kobalt::ui::PageScrubber> scrubber(&control);
            const auto finished = [scrubber, target](QImage image) {
                if (scrubber)
                    scrubber->setPreview(target, std::move(image));
            };
            if (target == current)
                session.previewPage(session.page(), bounds, finished);
            else {
                const auto marked = bookmarkPositions();
                session.previewAdjacentPage(target - current, bounds, marked,
                                            [scrubber, target](QImage image, bool bookmarked) {
                                                if (scrubber)
                                                    scrubber->setPreview(target, std::move(image),
                                                                         bookmarked);
                                            });
            }
            return;
        }
        QPointer<kobalt::ui::PageScrubber> scrubber(&control);
        session.previewPages(targets, bounds, [scrubber](int target, QImage image) {
            if (scrubber)
                scrubber->setPreview(target, std::move(image));
        });
    };
    control.chapterRequested = [this, &control](int chapter) {
        if (session.busy() || inactive())
            return;
        const auto chapters = session.chapters();
        if (chapter < 0 || chapter >= chapters.size())
            return;
        const auto origin = currentVisit();
        session.cancelPagePreview();
        control.beginNavigation();
        if (session.goToChapter(chapter))
            pendingPassage = origin;
        else
            control.showCurrentPage();
    };
    control.pageRequested = [this, &control](int direction) {
        if (session.busy() || inactive())
            return;
        session.cancelPagePreview();
        control.beginNavigation();
        if (!session.turn(direction))
            control.showCurrentPage();
    };
    control.accepted = [this, accepted](int target) {
        if (session.busy() || inactive())
            return;
        if (session.state().contains("book_fraction") || target == session.page()) {
            accepted(false);
            return;
        }
        const auto origin = currentVisit();
        if (!session.go(target))
            return;
        pendingPassage = origin;
        accepted(true);
    };
}

void NavigationController::detachControls()
{
    session.cancelPagePreview();
    if (!attachedScrubber)
        return;
    auto &control = *attachedScrubber;
    control.printedLabel = {};
    control.cancel();
    control.cancelled = {};
    control.previewRequested = {};
    control.chapterRequested = {};
    control.pageRequested = {};
    control.accepted = {};
    control.linksRequested = {};
    control.returnRequested = {};
    control.stayRequested = {};
    control.imageRequested = {};
    control.imageDismissed = {};
    attachedScrubber.clear();
}
} // namespace kobalt::reader
