#pragma once
#include "annotation_drag.h"
#include "app/reader/controllers/overlay_manager.h"
#include "platform/api/keyboard_controller.h"
#include "reading/annotation_draft.h"
#include <QPointer>
#include <QTimer>
#include <functional>
#include <utility>

namespace kobalt {
class AnnotationExporter;
class BookmarkList;
class HighlightSession;
class NoteEditor;
struct NotePassage;

namespace ui {
class AnnotationModeNotice;
class ModalOverlay;
} // namespace ui

namespace reader {
// One controller per book. The window supplies page events and paints the
// resolved geometry. The session and its highlight store outlive this owner.
class AnnotationController final : public QObject
{
public:
    struct DragActions
    {
        std::function<int(const AnnotationPageEdges &, QPoint)> pageDirection;
        std::function<void(QPoint delta)> swipe;
        std::function<void()> lookup;
        std::function<void(bool allowImmediateSave)> selected;
        std::function<void(const QString &, QRect)> savedHit;
        std::function<void()> showActions;
        std::function<void()> pageActionFailed;
    };

    struct Callbacks
    {
        std::function<bool()> interactive;
        std::function<bool()> colorDisplay;
        // Publish the new endpoints before resolving geometry for the next frame.
        std::function<void()> publishMarkup;
        std::function<void()> paintSelection;
        std::function<QString()> viewport;
        std::function<void()> pageEdgesReady;
        std::function<void()> reopenMenu;
        DragActions drag;
    };

    AnnotationController(ReaderSession &session, HighlightSession &highlights, Callbacks callbacks);

    bool mode() const { return enabled; }

    void setMode(bool active) { enabled = active; }

    bool saving() const { return pending; }

    struct SavedLocation
    {
        QRect bounds;
        bool vertical = false;
        TextRange range = {};
    };

    // The draft can survive replacement of the overlay that requested its menu.
    class MenuRequests final : public QObject
    {
    public:
        MenuRequests(const AnnotationDraft &draft, std::function<void()> reopen);

        void scheduleReopen()
        {
            reopenGeneration = draft.generation();
            reopenPending = true;
            timer.start();
        }

        void cancelReopen()
        {
            reopenPending = false;
            timer.stop();
        }

        void detach();
        std::function<void(AnnotationGeometry)>
        whenLocated(std::function<void(SavedLocation)> present);

    private:
        const AnnotationDraft &draft;
        QTimer timer{ this };
        quint64 overlay = 0;
        quint64 reopenGeneration = 0;
        bool reopenPending = false;
    };

    // The feature owns the overlay references. Their positions in the reader
    // are interleaved with other features, so it contributes each group separately.
    class Overlays
    {
    public:
        explicit Overlays(std::function<void()> build) : popover(std::move(build)) { }

        OverlayPiece<ui::ModalOverlay> popover;
        QPointer<ui::ModalOverlay> removeDialog;
        QTimer noticeTimer;

        void addSelection(OverlayManager::Inventory &inventory) const;
        void addNotice(OverlayManager::Inventory &inventory) const;
        void addPins(OverlayManager::Inventory &inventory, const BookmarkList *list) const;
        void addActions(OverlayManager::Inventory &inventory,
                        const AnnotationExporter *exporter) const;
        void detach(MenuRequests &menus);
        QWidget *buildPopover(QWidget &parent, ui::ModalOverlay *prepared,
                              std::function<void()> dismissed);
        void buildNotice(QWidget &parent);
        bool isNotice(const QObject *object) const;

        bool hasNotice() const { return !notice.isNull(); }

        void showNotice(bool enabled, const QSize &size);
        void hideNotice();
        void resize(const QRect &bounds);

        bool actionsOpen() const { return !actions.isNull(); }

        void showActions(ui::ModalOverlay &menu, const QRect &bounds);
        void closeActions();
        bool closeRemoval(ui::ModalOverlay *dialog);

    private:
        QPointer<ui::AnnotationModeNotice> notice;
        QPointer<ui::ModalOverlay> actions;
    };

    AnnotationDraft draft;
    MenuRequests menus;
    bool hasSelection() const;
    bool canSave() const;
    bool canSettle() const;
    bool blocksRebuild() const;
    void clearSelection();
    void edit(const Highlight &item);

    bool dragging() const { return drag.active(); }

    bool gesturePending() const { return drag.phase != AnnotationDrag::Phase::Idle; }

    bool canMoveDrag() const { return drag.active() && (enabled || drag.handle); }

    void beginDrag(QPoint point, AnnotationDrag::Boundary boundary);
    void moveDrag(QPoint point);
    void finishDrag(bool cancelled);
    void moveEndToAdjacentPage(int direction);
    void frameReady();
    void locateSaved(const QString &id, std::function<void(SavedLocation)> present);
    void requestPageEdges();
    const AnnotationPageEdges *pageEdges() const;

    enum class SaveResult { Saved, Failed, Stale };
    // A USB release abandons preparation before the normal save-wait notification.
    void prepareSave(std::function<bool()> usbReleasing, std::function<void(bool)> prepared);
    void save(std::function<void(SaveResult)> finished);

    struct Appearance
    {
        QString color = QStringLiteral("yellow");
        QString style = QStringLiteral("shaded");
    };

    const Appearance &appearance() const { return current; }

    void resetAppearance();
    void showAppearance(const Highlight &item);
    void chooseColor(const QString &color);
    void chooseStyle(const QString &style);

    void previewColor(const QString &color) { current.color = color; }

    void previewStyle(const QString &style) { current.style = style; }

    void useForEdit(const Appearance &appearance);
    bool applyAppearance(const QString &id);

    bool noteOpen() const;
    // Close the previous editor before looking up the replacement passage.
    bool loadNote(const QString &id, Highlight &detail);
    void openNote(QWidget *parent, const KeyboardFactory &keyboard, const Highlight &detail,
                  const NotePassage &passage, std::function<void()> closed);
    // True when the editor handled this write and owns a possible retry.
    bool finishNote(bool saved);

private:
    AnnotationDrag drag;
    bool turnDrag(int direction);
    void loadDragEdges();
    void finishEdge(bool turned);
    void requestDrag();
    void requestHit();
    void finishHit(QPoint point, bool allowImmediateSave);
    void resolveEdge(const AnnotationToken &token, std::function<void()> ready,
                     std::function<void()> rejected, bool keepStart = false);
    void resolve(AnnotationDraft::Endpoints endpoints, std::function<void()> ready,
                 std::function<void()> rejected, bool keepStart = false);
    bool currentHit(quint64 generation) const;
    ReaderSession &session;
    HighlightSession &highlights;
    Callbacks callbacks;
    QString edgesViewport;
    AnnotationPageEdges edges;
    bool enabled = false;
    bool pending = false;
    Appearance selected, current;
    bool colorChosen = false, styleChosen = false;
    QPointer<NoteEditor> editor;
};
} // namespace reader
} // namespace kobalt
