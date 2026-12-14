#include "annotation_controller.h"
#include "bookmark_list.h"
#include "note_editor.h"
#include "platform/api/annotation_export.h"
#include "reading/highlight_session.h"
#include "reading/reader_session.h"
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
    for (const auto &item : highlights.highlights()) {
        if (item.id != id)
            continue;
        session.annotationGeometry(
                item.start, item.end,
                menus.whenLocated([this, start = item.start, end = item.end,
                                   present = std::move(present)](SavedLocation location) {
                    location.range.start = start;
                    location.range.end = end;
                    if (callbacks.interactive())
                        present(location);
                }));
        return;
    }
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

void AnnotationController::beginDrag(QPoint point, AnnotationDrag::Boundary boundary)
{
    draft.invalidate();
    drag.begin(boundary, point);
    if (drag.handle)
        loadDragEdges();
    else
        requestDrag();
}

void AnnotationController::moveDrag(QPoint point)
{
    drag.point = point;
    requestDrag();
}

void AnnotationController::finishDrag(bool cancelled)
{
    if (!drag.active()) {
        if (drag.takeAwaitedRelease() && !cancelled && !enabled)
            callbacks.drag.lookup();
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
    if (next == AnnotationDrag::Next::Request) {
        requestDrag();
        return;
    }
    if (next != AnnotationDrag::Next::Complete || draft.range().start.isEmpty())
        return;
    if (!drag.handle)
        callbacks.drag.selected(allowImmediateSave);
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
                callbacks.publishMarkup();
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

void AnnotationController::prepareSave(std::function<bool()> usbReleasing,
                                       std::function<void(bool)> prepared)
{
    pending = true;
    draft.prepareSave([this, usbReleasing, prepared](AnnotationDraft::Prepared result, quint64) {
        if (usbReleasing())
            return;
        pending = false;
        saves::settled();
        if (enabled && result != AnnotationDraft::Prepared::Stale)
            prepared(result == AnnotationDraft::Prepared::Ready);
    });
}

void AnnotationController::save(std::function<void(SaveResult)> finished)
{
    pending = true;
    draft.invalidate();
    const auto transaction = draft.saveRevision();
    QPointer<AnnotationController> guard(this);
    highlights.save(
            draft.range().start, draft.range().end, draft.editingId(),
            [guard, transaction, finished](bool saved) {
                if (!guard)
                    return;
                guard->pending = false;
                saves::settled();
                if (!guard->enabled || !guard->draft.finishSave(transaction, saved)) {
                    finished(SaveResult::Stale);
                    return;
                }
                if (!saved) {
                    finished(SaveResult::Failed);
                    return;
                }
                guard->selected = guard->current;
                guard->resetAppearance();
                finished(SaveResult::Saved);
            },
            draft.range().chosenEnd, draft.endpoints().endPolicy, draft.range().chosenStart,
            draft.endpoints().startPolicy,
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
                                passage, detail.note);
    editor = note;
    QPointer<AnnotationController> guard(this);
    note->saveRequested = [guard, note, id = detail.id](const QString &text) {
        if (!guard || guard->editor != note)
            return;
        if (text.size() > HighlightStore::maxNoteUnits) {
            note->setError(strings::get("annotations.note_too_long"));
            return;
        }
        const bool accepted = guard->highlights.setNote(id, text, true);
        if (!guard || guard->editor != note)
            return;
        if (!accepted)
            note->setError(strings::get("annotations.note_save_failed"));
        else if (!guard->highlights.saving())
            note->saved();
    };
    note->closed = [guard, note, closed] {
        if (!guard || guard->editor != note)
            return;
        note->deleteLater();
        guard->editor.clear();
        closed();
    };
}

bool AnnotationController::finishNote(bool saved)
{
    if (!editor || !editor->saving())
        return false;
    if (saved)
        editor->saved();
    else
        editor->setError(strings::get("annotations.note_save_failed"));
    return true;
}
} // namespace kobalt::reader
