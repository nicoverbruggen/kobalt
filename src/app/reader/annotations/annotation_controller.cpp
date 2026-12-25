#include "annotation_controller.h"
#include "bookmark_list.h"
#include "note_editor.h"
#include "platform/api/annotation_export.h"
#include "reading/highlight_session.h"
#include "reading/reader_session.h"
#include "storage/profile_database.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/save_wait.h"
#include "support/strings.h"
#include "annotation_mode_notice.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/metrics.h"
#include <QVBoxLayout>
#include <QStringList>
#include <utility>

namespace kobalt::reader {

AnnotationController::MenuRequests::MenuRequests(const AnnotationDraft &draft,
                                                 std::function<void()> reopen)
    : draft(draft)
{
    timer.setSingleShot(true);
    timer.setInterval(ui::metrics::selection::reopenMilliseconds);
    connect(&timer, &QTimer::timeout, this, [this, reopen = std::move(reopen)] {
        if (std::exchange(reopenPending, false) && reopenGeneration == this->draft.generation())
            reopen();
    });
}

void AnnotationController::MenuRequests::detach()
{
    cancelReopen();
    ++overlay;
}

std::function<void(AnnotationGeometry)>
AnnotationController::MenuRequests::whenLocated(std::function<void(SavedLocation)> present)
{
    QPointer<MenuRequests> guard(this);
    return [guard, generation = draft.generation(), owner = overlay,
            present = std::move(present)](AnnotationGeometry geometry) {
        if (!guard || guard->overlay != owner || guard->draft.generation() != generation)
            return;
        QRect bounds;
        for (const auto &rect : geometry.rectangles)
            bounds = bounds.united(rect);
        present({ bounds, geometry.vertical });
    };
}

void AnnotationController::Overlays::addSelection(OverlayManager::Inventory &inventory) const
{
    inventory.add({ { popover.built(), OverlayManager::Role::Popup,
                      OverlayManager::Removal::Selection } });
}

void AnnotationController::Overlays::addNotice(OverlayManager::Inventory &inventory) const
{
    inventory.add({ { notice.data(), OverlayManager::Role::PassiveNotice,
                      OverlayManager::Removal::Reading } });
}

void AnnotationController::Overlays::addPins(OverlayManager::Inventory &inventory,
                                             const BookmarkList *list) const
{
    if (!list)
        return;
    inventory.add({
            { list->pinDialog(), OverlayManager::Role::Popup, OverlayManager::Removal::Editors },
            { list->pinHelpDialog(), OverlayManager::Role::Popup,
              OverlayManager::Removal::Editors },
    });
}

void AnnotationController::Overlays::addActions(OverlayManager::Inventory &inventory,
                                                const AnnotationExporter *exporter) const
{
    using Role = OverlayManager::Role;
    using Removal = OverlayManager::Removal;
    inventory.add({
            { actions.data(), Role::Popup, Removal::Actions },
            { removeDialog.data(), Role::Popup, Removal::Actions },
            { exporter ? exporter->dialog() : nullptr, Role::Popup, Removal::Retained },
    });
}

void AnnotationController::Overlays::detach(MenuRequests &menus)
{
    menus.detach();
    noticeTimer.stop();
    if (auto *selection = popover.built())
        selection->dismissed = {};
    if (actions)
        actions->dismissed = {};
    if (removeDialog)
        removeDialog->dismissed = {};
    popover.reset();
    actions.clear();
    removeDialog.clear();
    notice.clear();
}

QWidget *AnnotationController::Overlays::buildPopover(QWidget &parent, ui::ModalOverlay *prepared,
                                                      std::function<void()> dismissed)
{
    if (prepared) {
        prepared->parentWidget()->removeEventFilter(prepared);
        prepared->setParent(&parent);
        parent.installEventFilter(prepared);
        prepared->setGeometry(parent.rect());
    } else {
        prepared = new ui::ModalOverlay(&parent);
    }
    popover.adopt(prepared);
    prepared->setObjectName("annotationPopover");
    prepared->dismissed = [this, selection = QPointer<ui::ModalOverlay>(prepared),
                           dismissed = std::move(dismissed)] {
        if (selection && selection.data() == popover.built())
            dismissed();
    };
    auto *rows = prepared->card()->rows();
    const int border = ui::metrics::control::border;
    rows->setContentsMargins(border, border, border, border);
    rows->setSpacing(0);
    return prepared;
}

void AnnotationController::Overlays::buildNotice(QWidget &parent)
{
    noticeTimer.setSingleShot(true);
    noticeTimer.setInterval(ui::metrics::lightSwipe::hideMilliseconds);
    notice = new ui::AnnotationModeNotice(&parent);
    notice->setObjectName("annotationModeNotice");
    notice->hide();
    QObject::connect(&noticeTimer, &QTimer::timeout, notice.data(), &QWidget::hide);
}

bool AnnotationController::Overlays::isNotice(const QObject *object) const
{
    return notice && notice.data() == object;
}

void AnnotationController::Overlays::showNotice(bool enabled, const QSize &size)
{
    notice->setModeEnabled(enabled);
    notice->centerIn(size);
    notice->show();
    notice->raise();
    noticeTimer.start();
}

void AnnotationController::Overlays::hideNotice()
{
    noticeTimer.stop();
    if (notice)
        notice->hide();
}

void AnnotationController::Overlays::resize(const QRect &bounds)
{
    if (actions) {
        actions->setGeometry(bounds);
        actions->fitCard();
    }
    if (notice)
        notice->centerIn(bounds.size());
}

void AnnotationController::Overlays::showActions(ui::ModalOverlay &menu, const QRect &bounds)
{
    actions = &menu;
    menu.dismissed = [this, current = actions] {
        if (current && current == actions)
            closeActions();
    };
    menu.setDimmed(true);
    menu.setGeometry(bounds);
    menu.fitCard();
    menu.show();
    menu.raise();
    menu.setFocus();
}

void AnnotationController::Overlays::closeActions()
{
    if (!actions)
        return;
    actions->hide();
    actions->deleteLater();
    actions.clear();
}

bool AnnotationController::Overlays::closeRemoval(ui::ModalOverlay *dialog)
{
    if (!dialog || removeDialog.data() != dialog)
        return false;
    dialog->hide();
    dialog->deleteLater();
    removeDialog.clear();
    return true;
}

AnnotationController::AnnotationController(ReaderSession &session, HighlightSession &highlights,
                                           Callbacks callbacks)
    : draft(session, callbacks.interactive),
      menus(draft, std::move(callbacks.reopenMenu)),
      session(session),
      highlights(highlights),
      callbacks(std::move(callbacks))
{
    pageEndHold.setSingleShot(true);
    pageEndHold.setInterval(ui::metrics::lookup::holdMilliseconds);
    connect(&pageEndHold, &QTimer::timeout, this, [this] {
        if (pastPageEnd())
            moveEndToAdjacentPage(1);
    });
}

namespace {
ReaderMarkupRange displayRange(const Highlight &item, bool inColor)
{
    return { item.start, item.end,
             inColor ? highlightDisplayColor(item.color) : QStringLiteral("gray"),
             highlightDisplayStyle(item.style) };
}
} // namespace

const ReaderMarkupRequest &AnnotationController::syncMarkup()
{
    const quint64 generation = highlights.generation();
    const auto &editingId = draft.editingId();
    const auto &items = highlights.highlights();
    const bool inColor = !items.isEmpty() && callbacks.colorDisplay();
    const bool savedChanged = !savedMarkupReady || savedMarkupGeneration != generation
            || savedMarkupEditingId != editingId || savedMarkupInColor != inColor;
    const auto &start = draft.range().start;
    const QString end = start.isEmpty() ? QString() : draft.end();
    // A new appearance preview inherits the current request in ReaderSession::openPreview.
    if (!savedChanged && markupRequest.draftStart == start && markupRequest.draftEnd == end)
        return markupRequest;

    if (savedChanged) {
        QVector<ReaderMarkupRange> saved;
        saved.reserve(items.size());
        for (const auto &item : items) {
            if (item.id != editingId) {
                saved.append(displayRange(item, inColor));
            }
        }
        // A note edit changes the highlight generation but keeps the displayed ranges.
        if (markupRequest.saved != saved)
            markupRequest.saved = std::move(saved);
        savedMarkupReady = true;
        savedMarkupGeneration = generation;
        savedMarkupEditingId = editingId;
        savedMarkupInColor = inColor;
    }
    markupRequest.draftStart = start;
    markupRequest.draftEnd = end;
    session.setMarkup(markupRequest);
    if (auto *preview = callbacks.preview())
        preview->setMarkup(markupRequest);
    return markupRequest;
}

bool AnnotationController::editingNote() const
{
    const auto &id = draft.editingId();
    const auto *item = id.isEmpty() ? nullptr : highlights.find(id);
    return item && hasHighlightNote(*item);
}

// A frame without embedded markup needs a lookup for this page only.
// A page turn or a complete frame supersedes the pending reply.
void AnnotationController::resolveSavedGeometry(
        std::function<void(const QVector<HighlightGeometry> &)> ready)
{
    const auto request = ++geometryRequest;
    QVector<QPair<QString, QString>> ranges;
    QVector<HighlightGeometry> groups;
    const auto &items = highlights.highlights();
    const auto locations = highlights.locations();
    const bool inColor = !items.isEmpty() && callbacks.colorDisplay();
    const int page = session.page();
    for (int i = 0; i < items.size(); ++i) {
        const int start = locations.pages.value(i * 2, -1);
        const int end = locations.pages.value(i * 2 + 1, -1);
        if (items[i].id == draft.editingId() || start < 0 || start > page || end < page)
            continue;
        const auto range = displayRange(items[i], inColor);
        ranges.append(qMakePair(range.start, range.end));
        groups.append({ {}, range.color, range.style });
    }
    if (ranges.isEmpty())
        return;
    session.rangeRectGroups(ranges,
                            [guard = QPointer<AnnotationController>(this), request, groups,
                             ready](QVector<QVector<QRect>> rectangles) mutable {
                                if (!guard || guard->geometryRequest != request)
                                    return;
                                groups.resize(rectangles.size());
                                for (int i = 0; i < rectangles.size(); ++i)
                                    groups[i].rectangles = std::move(rectangles[i]);
                                ready(groups);
                            });
}

bool AnnotationController::hasSelection() const
{
    return !draft.range().start.isEmpty() || !draft.editingId().isEmpty();
}

bool AnnotationController::canSave() const
{
    return !draft.range().start.isEmpty() && !draft.range().end.isEmpty();
}

bool AnnotationController::canSettle() const
{
    return enabled && !pending && !drag.active() && !editor && !hasSelection();
}

bool AnnotationController::blocksRebuild() const
{
    return gesturePending() || drag.requestPending || pending || editor;
}

void AnnotationController::clearSelection()
{
    pageEndHold.stop();
    menus.cancelReopen();
    drag.end();
    draft.clear();
}

void AnnotationController::edit(const Highlight &item)
{
    draft.edit(item);
    colorChosen = styleChosen = false;
    showAppearance(item);
}

void AnnotationController::locateSaved(const QString &id,
                                       std::function<void(SavedLocation)> present)
{
    if (const auto *item = highlights.find(id))
        session.annotationGeometry(
                item->start, item->end,
                menus.whenLocated([this, start = item->start, end = item->end,
                                   present = std::move(present)](SavedLocation location) {
                    location.range.start = start;
                    location.range.end = end;
                    if (callbacks.interactive())
                        present(location);
                }));
}

void AnnotationController::requestPageEdges()
{
    const auto &viewport = draft.viewport();
    if (!enabled || session.busy() || !callbacks.interactive() || !draft.geometry().end.visible
        || viewport.isEmpty() || edgesViewport == viewport)
        return;
    edgesViewport = viewport;
    edges = {};
    QPointer<AnnotationController> guard(this);
    session.annotationPageEdges([guard, viewport](AnnotationPageEdges result) {
        if (!guard || guard->edgesViewport != viewport || guard->callbacks.viewport() != viewport)
            return;
        if (guard->session.busy()) {
            guard->edgesViewport.clear();
            return;
        }
        guard->edges = std::move(result);
        guard->armPageEndHold(guard->drag.point);
        guard->callbacks.pageEdgesReady();
    });
}

const AnnotationPageEdges *AnnotationController::pageEdges() const
{
    return enabled && !pending && !session.busy() && callbacks.interactive()
                    && draft.geometry().end.visible && edgesViewport == draft.viewport()
            ? &edges
            : nullptr;
}

bool AnnotationController::pastPageEnd() const
{
    if (!drag.saveOnRelease || drag.boundary != AnnotationDrag::Boundary::End
        || drag.point == drag.origin)
        return false;
    const auto *bounds = pageEdges();
    return bounds && bounds->continuesAfter
            && callbacks.drag.pageDirection(*bounds, drag.point) > 0;
}

bool AnnotationController::armPageEndHold(QPoint resolved)
{
    // The pointer can move within the margin while the worker resolves a hit.
    // A hit inside the text still needs a fresh query at the new point.
    if (drag.released || !drag.canRequest() || !pastPageEnd()
        || (resolved != drag.point && callbacks.drag.pageDirection(edges, resolved) <= 0))
        return false;
    pageEndHold.start();
    return true;
}

void AnnotationController::beginDrag(QPoint point, AnnotationDrag::Boundary boundary,
                                     bool saveOnRelease)
{
    pageEndHold.stop();
    draft.invalidate();
    drag.begin(boundary, point, saveOnRelease);
    if (drag.handle)
        loadDragEdges();
    else
        requestDrag();
}

void AnnotationController::moveDrag(QPoint point)
{
    drag.point = point;
    if (pageEndHold.isActive()) {
        // Small movements in the margin belong to the same hold.
        if (pastPageEnd())
            return;
        pageEndHold.stop();
    }
    requestDrag();
}

void AnnotationController::finishDrag(bool cancelled)
{
    pageEndHold.stop();
    if (!drag.active()) {
        if (drag.takeAwaitedRelease() && !cancelled) {
            if (!enabled)
                callbacks.drag.lookup();
            else if (drag.pageAction)
                menus.scheduleReopen();
        }
        return;
    }
    if (cancelled) {
        drag.end();
        draft.invalidate();
        return;
    }
    drag.released = true;
    requestDrag();
}

void AnnotationController::repeatHit()
{
    // Handles and turns to an adjacent page ask for their own words.
    if (!drag.active() || !drag.requestPending || drag.handle || drag.pageAction || drag.turn)
        return;
    drag.requestPending = false;
    if (draft.range().start.isEmpty())
        drag.boundary = AnnotationDrag::Boundary::None;
    requestDrag();
}

void AnnotationController::moveEndToAdjacentPage(int direction)
{
    draft.invalidate();
    drag.beginPageAction();
    if (!turnDrag(direction)) {
        drag.end();
        callbacks.drag.showActions();
    }
}

bool AnnotationController::turnDrag(int direction)
{
    drag.startTurn(direction);
    if (session.turn(direction))
        return true;
    drag.finishLoadingEdges();
    return false;
}

void AnnotationController::frameReady()
{
    const auto epoch = draft.generation();
    if (!drag.queueTurnEdges(epoch))
        return;
    // Finish presenting the destination before asking the worker for its words.
    // A cancelled drag can be replaced by another turn in the same event loop.
    qt::later(0, this, [this, epoch] {
        if (!currentHit(epoch) || !drag.turn)
            return;
        if (session.busy()) {
            drag.loadingEdges = false;
            return;
        }
        loadDragEdges();
    });
}

void AnnotationController::loadDragEdges()
{
    drag.requestPending = true;
    const auto epoch = draft.generation();
    QPointer<AnnotationController> guard(this);
    session.annotationPageEdges([guard, epoch](AnnotationPageEdges result) {
        if (!guard || !guard->currentHit(epoch))
            return;
        const int direction = guard->drag.finishLoadingEdges();
        if (result.first.text.isEmpty() || result.last.text.isEmpty()) {
            guard->drag.end();
            return;
        }
        if (!direction) {
            guard->drag.edges = std::move(result);
            guard->requestDrag();
            return;
        }
        const auto token = direction > 0 ? result.first : result.last;
        guard->edgesViewport = guard->draft.viewport();
        guard->edges = std::move(result);
        // Complete the gesture at the adjacent page boundary. Ignore further
        // movement until the user releases and grabs a handle again.
        guard->resolveEdge(
                token, [guard] { guard->finishEdge(true); },
                [guard, direction] {
                    // A saved highlight on the adjacent page blocks the extension.
                    const bool pageAction = guard->drag.pageAction;
                    guard->drag.end();
                    if (pageAction)
                        guard->callbacks.drag.pageActionFailed();
                    if (!guard->session.turn(-direction) && pageAction)
                        guard->callbacks.drag.showActions();
                },
                guard->drag.pageAction && direction < 0);
    });
}

bool AnnotationController::currentHit(quint64 generation) const
{
    return drag.active() && draft.generation() == generation;
}

void AnnotationController::finishEdge(bool turned)
{
    drag.endBeforeRelease();
    if (!drag.released)
        return;
    if (enabled)
        menus.scheduleReopen();
    else if (turned)
        callbacks.drag.showActions();
    else
        callbacks.drag.lookup();
}

void AnnotationController::requestDrag()
{
    if (!drag.canRequest() || session.busy() || !callbacks.interactive())
        return;
    if (drag.handle) {
        const int direction = callbacks.drag.pageDirection(drag.edges, drag.point);
        if (direction) {
            if (!enabled
                || !(direction > 0 ? drag.edges.continuesAfter : drag.edges.continuesBefore)) {
                const auto &token = direction > 0 ? drag.edges.last : drag.edges.first;
                const auto stopped = [this] { finishEdge(false); };
                resolveEdge(token, stopped, stopped);
                return;
            }
            if (turnDrag(direction))
                return;
        }
    }
    if (drag.boundary == AnnotationDrag::Boundary::Anchored) {
        if (drag.released) {
            drag.end();
            callbacks.drag.swipe(drag.point - drag.origin);
        }
        return;
    }
    requestHit();
}

void AnnotationController::finishHit(QPoint point, bool allowImmediateSave)
{
    const auto next = drag.finishHit(point);
    if (allowImmediateSave && armPageEndHold(point))
        return;
    if (next == AnnotationDrag::Next::Request) {
        requestDrag();
        return;
    }
    if (next != AnnotationDrag::Next::Complete || draft.range().start.isEmpty())
        return;
    if (!drag.handle)
        callbacks.drag.selected(allowImmediateSave && drag.saveOnRelease);
    else if (enabled)
        menus.scheduleReopen();
    else
        callbacks.drag.lookup();
}

void AnnotationController::requestHit()
{
    drag.requestPending = true;
    const auto epoch = draft.generation();
    const QPoint point = drag.point;
    QPointer<AnnotationController> guard(this);
    session.annotationTokenAt(
            point,
            [guard, epoch, point](AnnotationToken token) {
                if (!guard || !guard->currentHit(epoch) || !guard->callbacks.interactive())
                    return;
                const auto finish = [guard, epoch, point](bool allowImmediateSave) {
                    if (guard && guard->currentHit(epoch))
                        guard->finishHit(point, allowImmediateSave);
                };
                if (token.text.isEmpty()) {
                    // Movement within the page-turn margin skips intermediate hits.
                    // A release below the line still selects through the final word.
                    if (guard->drag.released && point == guard->drag.point
                        && guard->pastPageEnd()) {
                        guard->resolveEdge(
                                guard->edges.last, [finish] { finish(true); },
                                [finish] { finish(false); });
                        return;
                    }
                    // A drag starting on blank paper remains a page gesture.
                    if (guard->drag.boundary == AnnotationDrag::Boundary::None)
                        guard->drag.boundary = AnnotationDrag::Boundary::Anchored;
                    // The pointer can stop before the next word's far edge.
                    // In that case the existing range is the completed selection.
                    finish(true);
                    return;
                }
                const auto accept = [finish] { finish(true); };
                const auto reject = [guard, boundary = guard->drag.boundary, finish] {
                    if (!guard)
                        return;
                    guard->drag.boundary = boundary;
                    finish(false);
                };
                if (guard->drag.movesEnd()) {
                    guard->resolve(guard->draft.moved(token, int(guard->drag.boundary)), accept,
                                   reject);
                    return;
                }

                AnnotationDraft::Ranges ranges;
                QStringList ids;
                if (guard->enabled)
                    for (const auto &item : guard->highlights.highlights()) {
                        ranges.append({ item.start, item.end });
                        ids.append(item.id);
                    }
                guard->session.intersectingRanges(
                        token.start, token.end, std::move(ranges),
                        [guard, epoch, token, ids, accept, reject](QVector<int> hits) {
                            if (!guard || !guard->currentHit(epoch))
                                return;
                            if (!hits.isEmpty()) {
                                guard->drag.end();
                                guard->callbacks.drag.savedHit(ids[hits.first()],
                                                               token.rectangles.value(0));
                                return;
                            }
                            guard->drag.boundary = AnnotationDrag::Boundary::End;
                            guard->resolve({ token, token, !token.punctuation, !token.punctuation },
                                           accept, reject);
                        });
            },
            drag.boundary == AnnotationDrag::Boundary::Start         ? draft.endpoints().start.start
                    : drag.boundary == AnnotationDrag::Boundary::End ? draft.endpoints().end.end
                                                                     : QString(),
            drag.boundary == AnnotationDrag::Boundary::Start);
}

void AnnotationController::resolveEdge(const AnnotationToken &token, std::function<void()> ready,
                                       std::function<void()> rejected, bool keepStart)
{
    drag.requestPending = true;
    const bool start = drag.boundary == AnnotationDrag::Boundary::Start;
    const auto &ends = draft.endpoints();
    resolve({ start ? token : ends.start, start ? ends.end : token,
              start ? !token.punctuation : ends.startPolicy,
              start ? ends.endPolicy : !token.punctuation },
            std::move(ready), std::move(rejected), keepStart);
}

void AnnotationController::resolve(AnnotationDraft::Endpoints endpoints,
                                   std::function<void()> ready, std::function<void()> rejected,
                                   bool keepStart)
{
    AnnotationDraft::Ranges others;
    if (enabled)
        for (const auto &item : highlights.highlights())
            if (item.id != draft.editingId())
                others.append({ item.start, item.end });
    QPointer<AnnotationController> guard(this);
    draft.resolve(
            std::move(endpoints), std::move(others),
            [this](bool reversed) {
                if (reversed && drag.active())
                    drag.swapEnd();
                syncMarkup();
            },
            [guard, epoch = draft.generation(), ready] {
                if (!guard)
                    return;
                guard->callbacks.paintSelection();
                if (guard && guard->currentHit(epoch) && ready)
                    ready();
            },
            std::move(rejected), keepStart);
}

void AnnotationController::save(std::function<bool()> usbReleasing, Saved finished)
{
    pending = true;
    draft.prepareSave(
            [this, usbReleasing, finished, revision = session.layoutRevision(),
             generation = highlights.generation()](AnnotationDraft::Prepared result, quint64) {
                // USB release abandons preparation before the normal save-wait notification.
                if (usbReleasing())
                    return;
                pending = false;
                saves::settled();
                if (!enabled || result == AnnotationDraft::Prepared::Stale)
                    return;
                if (result != AnnotationDraft::Prepared::Ready) {
                    finished(SaveResult::Failed, {});
                    return;
                }
                syncMarkup();
                if (canSave())
                    savePrepared(revision, generation, finished);
            });
}

void AnnotationController::savePrepared(quint64 revision, quint64 generation, Saved finished)
{
    pending = true;
    draft.invalidate();
    const auto transaction = draft.saveRevision();
    QPointer<AnnotationController> guard(this);
    highlights.savePrepared(
            draft.range(), revision, generation, draft.editingId(),
            [guard, transaction, finished](const QString &id) {
                const bool saved = !id.isEmpty();
                if (!guard)
                    return;
                guard->pending = false;
                saves::settled();
                if (!guard->enabled || !guard->draft.finishSave(transaction, saved)) {
                    finished(SaveResult::Stale, {});
                    return;
                }
                if (!saved) {
                    finished(SaveResult::Failed, {});
                    return;
                }
                guard->selected = guard->current;
                guard->resetAppearance();
                finished(SaveResult::Saved, id);
            },
            callbacks.colorDisplay() && (draft.editingId().isEmpty() || colorChosen) ? current.color
                                                                                     : QString(),
            draft.editingId().isEmpty() || styleChosen ? current.style : QString());
}

void AnnotationController::resetAppearance()
{
    current = selected;
    colorChosen = styleChosen = false;
}

void AnnotationController::showAppearance(const Highlight &item)
{
    current.color = item.color;
    current.style = highlightDisplayStyle(item.style);
}

void AnnotationController::chooseColor(const QString &color)
{
    current.color = color;
    colorChosen = true;
    draft.markDirty();
}

void AnnotationController::chooseStyle(const QString &style)
{
    current.style = style;
    styleChosen = true;
    draft.markDirty();
}

void AnnotationController::useForEdit(const Appearance &appearance)
{
    current = appearance;
    colorChosen = styleChosen = true;
}

bool AnnotationController::applyAppearance(const QString &id)
{
    if (!highlights.updateAppearance(id, callbacks.colorDisplay() ? current.color : QString(),
                                     current.style))
        return false;
    selected = current;
    return true;
}

bool AnnotationController::noteOpen() const
{
    return !editor.isNull();
}

bool AnnotationController::loadNote(const QString &id, Highlight &detail)
{
    delete editor.data();
    return highlights.detail(id, &detail);
}

void AnnotationController::openNote(QWidget *parent, const KeyboardFactory &keyboard,
                                    const Highlight &detail, const NotePassage &passage,
                                    std::function<void()> closed)
{
    auto *note = new NoteEditor(parent, keyboard,
                                strings::get(detail.note.isEmpty() ? "annotations.add_note_title"
                                                                   : "annotations.edit_note_title"),
                                passage, detail.note, highlights.syncPolicy);
    editor = note;
    highlights.setNoteEditor(note, detail.id);
    QPointer<AnnotationController> guard(this);
    const auto generation = highlights.generation();
    saveOnExit = [this, detail, generation](const QString &text) {
        return highlights.setEditorNote(detail, generation, text, false);
    };
    note->saveRequested = [guard, note, detail, generation](const QString &text) {
        if (!guard || guard->editor != note)
            return;
        if (text.size() > HighlightStore::maxNoteUnits) {
            note->setError(strings::get("annotations.note_too_long"));
            return;
        }
        const bool accepted = guard->highlights.setEditorNote(detail, generation, text);
        if (!guard || guard->editor != note)
            return;
        if (!accepted)
            note->setError(strings::get("annotations.note_save_failed"));
        else if (!guard->highlights.saving())
            note->finishSave();
    };
    note->closed = [guard, note, closed] {
        if (!guard || guard->editor != note)
            return;
        note->deleteLater();
        guard->editor.clear();
        guard->highlights.setNoteEditor(nullptr, {});
        closed();
    };
}

void AnnotationController::saveOpenNote()
{
    if (!editor)
        return;
    if (editor->saving()) {
        highlights.takeNoteRetry();
        editor->finishSave();
        return;
    }
    // Nobody can shorten the note any more, so keep what fits.
    const auto text = storage::boundedText(editor->committedText(), HighlightStore::maxNoteUnits);
    if (!saveOnExit(text))
        diagnostic("note-exit-save-failed", {}, DiagnosticSeverity::Error);
    editor->close();
}

bool AnnotationController::finishNote(bool saved)
{
    if (!editor || !editor->saving())
        return false;
    if (saved)
        editor->finishSave();
    else
        editor->setError(strings::get("annotations.note_save_failed"));
    return true;
}
} // namespace kobalt::reader
