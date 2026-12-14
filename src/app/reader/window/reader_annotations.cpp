#include "ui/dialogs/notice_modal.h"
#include "ui/controls/panel.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/controls/labels/private_text_label.h"
#include "platform/api/reader_refresh.h"
#include "ui/controls/highlights/highlight_palette.h"
#include "ui/controls/highlights/highlight_style_picker.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include <QLabel>
#include <QSet>
#include "reader_p.h"
#include "app/reader/annotations/note_editor.h"
#include "app/reader/annotations/annotation_hit_test.h"

#include "ui/style/look.h"
#include "ui/dialogs/action_menu.h"
#include "platform/api/display_refresh.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"
#include "support/diagnostics.h"
#include "storage/annotation_export.h"

#include <QHBoxLayout>
#include "support/qt_compat.h"
#include <QVBoxLayout>
#include <QtMath>
#include <limits>
#include <utility>

namespace kobalt::reader {
namespace metrics = kobalt::ui::metrics;
namespace strings = kobalt::strings;

namespace {
const char *exportFormatName(AnnotationExportFormat format)
{
    return format == AnnotationExportFormat::Markdown ? "Markdown" : "HTML";
}

QByteArray exportFont(const EngineFontInputs &fonts)
{
    for (const auto &path : fonts.sources.bundled) {
        if (!path.endsWith("/Libron-Regular.ttf"))
            continue;
        QFile font(path);
        if (!font.open(QIODevice::ReadOnly))
            return {};
        return font.readAll();
    }
    return {};
}
} // namespace

void Reader::openMarksActions()
{
    if (annotationOverlays.actionsOpen() || annotationOverlays.removeDialog
        || (annotationExporter && annotationExporter->active()) || session->busy() || closing()
        || lifecycleHidden || services.lifecycle.suspended() || book->deviceTransition())
        return;
    ui::ActionMenu *menu;
    if (bookmarkList->annotationsShown()) {
        const ui::ActionMenuHeader header{ {},
                                           strings::get("annotations.export"),
                                           strings::get("annotations.export_compression"),
                                           {} };
        menu = new ui::ActionMenu(
                this, header,
                { ui::actionItem(strings::get("annotations.export_markdown"),
                                 "annotationExportMarkdown", ui::ControlIcon::Export,
                                 [this] { askExportMarks(AnnotationExportFormat::Markdown); }),
                  ui::actionItem(strings::get("annotations.export_html"), "annotationExportHtml",
                                 ui::ControlIcon::Export,
                                 [this] { askExportMarks(AnnotationExportFormat::Html); }) });
        menu->setObjectName("annotationActions");
        const bool enabled = highlights->writable() && highlights->resolved()
                && !highlights->highlights().isEmpty();
        for (auto *action : menu->actions())
            action->setEnabled(enabled);
    } else {
        const int current = session->page();
        const bool marked = bookmarks->marked(current);
        menu = new ui::ActionMenu(
                this, {},
                { ui::actionItem(
                        strings::get(marked ? "bookmarks.remove_current" : "bookmarks.add_current"),
                        marked ? "bookmarkRemoveCurrent" : "bookmarkAddCurrent",
                        marked ? ui::ControlIcon::BookmarkRemove : ui::ControlIcon::BookmarkAdd,
                        [this, current, marked] {
                            if (session->page() == current && bookmarks->marked(current) == marked)
                                toggleBookmark();
                        }) });
        menu->setObjectName("bookmarkActions");
        menu->actions().first()->setEnabled(bookmarks->writable() && bookmarks->resolved()
                                            && session->pages() > 0);
    }
    annotationOverlays.showActions(*menu, rect());
}

QByteArray Reader::marksExportArchive(AnnotationExportFormat format)
{
    QVector<Highlight> rows;
    return highlights->exportDetails(&rows)
            ? annotationExportArchive(
                      session->title(), session->author(), rows, format,
                      QDateTime::currentDateTimeUtc(),
                      format == AnnotationExportFormat::Html ? exportFont(session->fontInputs())
                                                             : QByteArray(),
                      bookmarkList.built() ? bookmarkList->sortOrder()
                                           : preferences.value("marks_sort").toString("position"))
            : QByteArray();
}

void Reader::askExportMarks(AnnotationExportFormat format)
{
    if (annotationOverlays.removeDialog || (annotationExporter && annotationExporter->active())
        || session->busy() || closing() || lifecycleHidden || services.lifecycle.suspended()
        || book->deviceTransition())
        return;
    if (!highlights->writable() || !highlights->resolved() || highlights->highlights().isEmpty())
        return;
    if (!annotationExporter) {
        finishMarksExport(format, false);
        return;
    }
    annotationExporter->start(
            { annotationExportFileName(book->identity(), session->title(), format),
              session->title(), QString::fromLatin1(exportFormatName(format)),
              [this, format] { return marksExportArchive(format); },
              [this] {
                  return !session->busy() && !closing() && !lifecycleHidden
                          && !services.lifecycle.suspended() && !book->deviceTransition();
              },
              [this] { return !closing() && !book->deviceTransition(); } },
            [this, format](AnnotationExportResult result) {
                if (closing() || lifecycleHidden || book->deviceTransition()
                    || result.status == AnnotationExportStatus::Cancelled)
                    return;
                finishMarksExport(format, result.status == AnnotationExportStatus::Saved,
                                  result.location);
            });
}

void Reader::finishMarksExport(AnnotationExportFormat format, bool saved, const QString &location)
{
    auto *notice = new ui::NoticeModal(
            this,
            { !saved                       ? strings::get("annotations.export_failed")
                      : location.isEmpty() ? strings::get("annotations.export_complete")
                                           : strings::get("annotations.export_saved").arg(location),
              strings::get("annotations.export_format_title").arg(exportFormatName(format)),
              {} },
            { strings::get("common.ok"), "annotationExportDone" });
    annotationOverlays.removeDialog = notice;
    const auto done = [this, dialog = annotationOverlays.removeDialog] {
        annotationOverlays.closeRemoval(dialog.data());
    };
    notice->dismissed = done;
    connect(notice->primaryButton(), &QPushButton::clicked, this, done);
    notice->show();
    notice->raise();
}

void Reader::paintAnnotationDraft()
{
    page->annotate(annotation->draft.geometry().rectangles, savedHighlightRects, {},
                   annotation->draft.geometry().vertical);
    requestAnnotationPageEdges();
    page->setAnnotationHandles(annotation->draft.geometry(), annotationPageEndArrow());
    syncPopoverExclusions();
}

void Reader::syncPopoverExclusions()
{
    // Handles keep their full drag area outside the card. Over the card only
    // the smaller tap targets pass presses through, so the card stays usable.
    // A menu that is not built yet takes them when it is.
    if (!annotationOverlays.popover.built())
        return;
    const QPoint offset = page->mapTo(this, QPoint()) - annotationOverlays.popover->pos();
    auto *card = annotationOverlays.popover->card();
    const QRegion cardArea(
            QRect(card->mapTo(annotationOverlays.popover.built(), QPoint()), card->size()));
    annotationOverlays.popover->setInputExclusions(
            page->annotationHandleHitRegion().translated(offset).subtracted(cardArea)
            | page->annotationHandleTapRegion().translated(offset));
}

QWidget *Reader::buildAnnotationPopover()
{
    return annotationOverlays.buildPopover(
            *this, std::exchange(services.display.preparedControls->selection, nullptr), [this] {
                // Quick annotation mode keeps no draft without its menu.
                if (!annotation->mode() || quickAnnotations()) {
                    clearAnnotationDraft();
                    return;
                }
                annotation->draft.invalidate();
                annotationOverlays.popover.hideIfBuilt();
                paintAnnotationDraft();
            });
}

void Reader::enterAnnotations(bool notice)
{
    if (!features::enabled(preferences, features::Annotations))
        return;
    if (session->busy() || !highlights->writable() || appearanceEdit.panelOpen()
        || settingsVisible()) {
        return;
    }
    const bool changed = !annotation->mode();
    // A quick entry happens inside a hold; keep that gesture.
    dismissLookup(!notice);
    dismissControls();
    annotation->setMode(true);
    page->setAnnotationInputEnabled(true);
    syncMarkupRequest();
    syncAnnotations();
    if (changed && notice)
        showAnnotationModeNotice();
}

void Reader::leaveAnnotations(bool notice)
{
    const bool changed = annotation->mode();
    const bool discardSelection = annotation->hasSelection();
    annotation->setMode(false);
    setAnnotationDragRefresh(false);
    annotation->clearSelection();
    page->setAnnotationHandles({});
    page->setAnnotationInputEnabled(true);
    annotation->resetAppearance();
    annotationActionAnchor = {};
    annotationShowActionsPending = annotationPageActionFailed = false;
    syncMarkupRequest();
    // Discarding a selection clears draft geometry and restores any saved range
    // hidden by editing. Ordinary dismissal keeps the resolved saved marks.
    if (discardSelection) {
        annotationFrame.clear();
    }
    toolbarComposition.annotate->setChecked(false);
    annotationOverlays.popover.hideIfBuilt();
    page->annotate({}, savedHighlightRects);
    if (changed && notice)
        dismissControls();
    refresh();
    if (changed && notice)
        showAnnotationModeNotice();
}

bool Reader::quickAnnotations() const
{
    return features::enabled(preferences, features::Annotations)
            && preferences.value("annotation_interaction").toString() == QLatin1String("quick");
}

bool Reader::usesAnnotationToggle() const
{
    return features::enabled(preferences, features::Annotations) && !quickAnnotations();
}

void Reader::settleQuickAnnotations()
{
    // Wait for the current event: a new hold clears the old draft before it
    // starts its own.
    qt::later(0, this, [this] {
        if (!quickAnnotations() || !annotation->canSettle() || annotationOverlays.popover.shown()
            || annotationOverlays.removeDialog)
            return;
        leaveAnnotations(false);
    });
}

void Reader::showAnnotationModeNotice()
{
    if (!isVisible() || lifecycleHidden || closing() || services.lifecycle.suspended()
        || !annotationOverlays.hasNotice())
        return;
    lightGestures->hideNotice();
    annotationOverlays.showNotice(annotation->mode(), size());
}

void Reader::annotationActionsFor(const QVector<AnnotationAction> &actions, QRect anchor,
                                  AnnotationMenu menu, const QString &paletteColor,
                                  std::function<void(QString)> colorChanged,
                                  const QString &selectedStyle,
                                  std::function<void(QString)> styleChanged, const QString &note)
{
    annotation->menus.cancelReopen();
    // Built before the draft paints, which sets the menu's input exclusions.
    annotationOverlays.popover.get();
    paintAnnotationDraft();
    annotationOverlays.popover->hide();
    annotationMenu = menu;
    auto *card = annotationOverlays.popover->card();
    auto *rows = card->rows();
    while (auto *item = rows->takeAt(0)) {
        if (auto *row = item->widget()) {
            // Actions can rebuild the card from their own clicked signal.
            // Detach the old rows so widget lookups find the replacement.
            row->hide();
            row->setParent(nullptr);
            row->deleteLater();
        }
        delete item;
    }
    const bool selectionMenu = menu == AnnotationMenu::Selection;
    if (selectionMenu && std::exchange(annotationPageActionFailed, false))
        card->message(strings::get("annotations.page_action_failed"), "annotationPageActionFailed");
    if (selectionMenu && highlights->error() == "overlap"
        && !annotation->draft.range().start.isEmpty())
        card->message(strings::get("annotations.overlap"), "annotationOverlap");
    if (selectionMenu && !highlights->writable() && !highlights->error().isEmpty())
        card->message(strings::get("annotations.load_failed"), "annotationLoadError");
    int desiredWidth = metrics::links::popupWidth;
    // The choices have no section captions, so that the card covers less of
    // the page. A saved note comes first.
    ui::PrivateTextLabel *noteText = nullptr;
    if (!note.isEmpty()) {
        auto *noteRow = new ui::Panel(card);
        // The action buttons below draw the divider.
        noteRow->setObjectName("annotationNote");
        auto *layout = new QHBoxLayout(noteRow);
        layout->setContentsMargins(metrics::chrome::inset, ui::px(20), metrics::chrome::inset,
                                   ui::px(20));
        layout->setSpacing(ui::px(18));
        auto *icon = new QLabel(noteRow);
        const int side = ui::px(32);
        icon->setPixmap(
                ui::controlIcon(ui::ControlIcon::Note, palette().color(QPalette::WindowText))
                        .pixmap(side, side));
        icon->setFixedSize(side, side);
        layout->addWidget(icon, 0, Qt::AlignTop);
        auto *text = new ui::PrivateTextLabel(noteRow);
        text->setObjectName("annotationNoteText");
        text->setTextFormat(Qt::PlainText);
        text->setWordWrap(true);
        text->setMaximumLines(3);
        text->setFont(ui::interfaceFont(ui::px(23)));
        ui::setTreeLook(text, ui::looks::font(ui::px(23)));
        text->setText(note);
        text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        noteText = text;
        layout->addWidget(text, 1);
        rows->addWidget(noteRow);
        desiredWidth = qMax(desiredWidth, ui::px(700));
    }
    if (hasColorDisplay() && colorChanged) {
        auto *palette = new ui::HighlightPalette(paletteColor, colorChanged, card);
        rows->addWidget(palette);
        palette->show();
        desiredWidth = qMax(desiredWidth, ui::px(700));
    }
    if (styleChanged) {
        rows->addWidget(new ui::HighlightStylePicker(selectedStyle, styleChanged, card));
        desiredWidth = qMax(desiredWidth, ui::px(700));
    }
    auto menuActions = actions;
    if (selectionMenu && !annotation->draft.range().start.isEmpty()) {
        // While a saved highlight is adjusted, this drops the changes and
        // keeps the saved highlight, as Discard does in the Color step.
        const bool adjusting = !annotation->draft.editingId().isEmpty();
        menuActions.append(
                { "annotationCancel",
                  adjusting ? ui::ControlIcon::Undo : ui::ControlIcon::ClearSelection,
                  strings::get(adjusting ? "annotations.discard" : "annotations.cancel_selection"),
                  [this] { clearAnnotationDraft(); } });
    }
    if (selectionMenu && annotation->mode() && minimalAnnotationMode() && !quickAnnotations()) {
        menuActions.append({ "annotationCloseMode", ui::ControlIcon::Close,
                             strings::get("annotations.close"), [this] { leaveAnnotations(); } });
    }
    const int paletteHeight =
            hasColorDisplay() && colorChanged ? ui::HighlightPalette::compactHeight() : 0;
    const int rowHeight =
            qBound(ui::px(56),
                   (height() - 2 * int(metrics::notice::sideClearance) - paletteHeight)
                           / qMax(1, int(menuActions.size())),
                   int(metrics::links::actionHeight));
    // Load failures can open this menu with no actions: then there is no strip.
    const bool compact = selectionMenu && !menuActions.isEmpty() && menuActions.size() <= 6;
    QVBoxLayout *buttonRows = nullptr;
    QHBoxLayout *buttons = nullptr;
    int columns = menuActions.size();
    if (compact) {
        int labelWidth = 0;
        const auto font = ui::interfaceFont(ui::px(23));
        for (const auto &action : menuActions)
            labelWidth = qMax(labelWidth, ui::interfaceTextWidth(action.label, font));
        // Qt can elide at the rounded text advance. Leave room for fractional glyph widths.
        const auto stripWidth = [&](int count) {
            return count * (labelWidth + ui::px(4) + 2 * ui::px(16))
                    + 2 * int(metrics::control::border);
        };
        // Four actions share one row when their labels fit, and two rows
        // otherwise. Five or six use up to three buttons per row.
        if (columns > 4)
            columns = 3;
        else if (columns == 4 && stripWidth(4) > width() - 2 * int(metrics::notice::sideClearance))
            columns = 2;
        desiredWidth = qMax(desiredWidth, stripWidth(columns));
        auto *strip = new QWidget(card);
        strip->setFixedHeight(ui::px(104) * ((menuActions.size() + columns - 1) / columns));
        buttonRows = new QVBoxLayout(strip);
        buttonRows->setContentsMargins(0, 0, 0, 0);
        buttonRows->setSpacing(0);
        rows->addWidget(strip);
    }
    for (int index = 0; index < menuActions.size(); ++index) {
        const auto &action = menuActions[index];
        if (compact) {
            // Each row fills the card, including the last two of five actions.
            if (index % columns == 0) {
                buttons = new QHBoxLayout;
                buttons->setSpacing(0);
                buttonRows->addLayout(buttons);
            }
            auto *button =
                    new ui::CaptionButton(ui::CaptionButton::Presentation::ToolbarAction, card);
            button->setText(action.label);
            button->setObjectName(action.name);
            button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            button->setFixedHeight(ui::px(104));
            button->setIconVisible(true);
            button->setIconAboveLabel(true);
            button->setChevron(false);
            ui::Edges edges(Qt::TopEdge);
            if ((index + 1) % columns != 0 && index + 1 < menuActions.size())
                edges |= Qt::RightEdge;
            button->setRule(edges);
            ui::buttonIcon(button, action.icon);
            ui::setLook(button,
                        ui::looks::font(ui::px(23)).unedged().padded(0).fixedHeight(ui::px(104)));
            connect(button, &QPushButton::clicked, this, action.run);
            buttons->addWidget(button, 1);
        } else {
            auto *button = ui::makeCaptionButton(card, rows, action.name.toLatin1().constData(),
                                                 action.label, action.run);
            button->setRule(rows->count() > 1 ? ui::Edges(Qt::TopEdge) : ui::Edges{});
            button->setIconVisible(true);
            button->setChevron(false);
            ui::buttonIcon(button, action.icon);
            ui::setLook(button, ui::Look().fixedHeight(rowHeight).padded(0).unedged());
            button->ensurePolished();
            const int rowWidth = metrics::chrome::inset + metrics::chrome::cellIcon + ui::px(20)
                    + ui::interfaceTextWidth(action.label, button->font())
                    + metrics::chrome::actionRight;
            desiredWidth = qMax(desiredWidth, rowWidth + 2 * int(metrics::control::border));
        }
    }
    for (int i = 0; i < rows->count(); ++i)
        if (auto *widget = rows->itemAt(i)->widget()) {
            widget->ensurePolished();
            widget->show();
        }
    rows->activate();
    const int cardWidth = qMin(desiredWidth, width() - 2 * int(metrics::notice::sideClearance));
    card->fitToWidth(cardWidth);
    if (noteText) {
        // The wrapped height of the note is known once the card has its width.
        const int lineHeight = ui::interfaceLineHeight(noteText->font());
        const int lines = qBound(
                1,
                (ui::wrappedInterfaceTextHeight(note, noteText->font(), qMax(1, noteText->width()))
                 + lineHeight - 1)
                        / qMax(1, lineHeight),
                3);
        noteText->setFixedHeight(lines * lineHeight);
        rows->activate();
        card->fitToWidth(cardWidth);
    }
    const bool preferBelow = selectionMenu
            || (menu == AnnotationMenu::PageActions && annotation->draft.geometry().vertical);
    annotationOverlays.popover->anchorTo(anchor,
                                         preferBelow ? ui::ModalOverlay::AnchorSide::Below
                                                     : ui::ModalOverlay::AnchorSide::Above);
    syncPopoverExclusions();
    for (auto *widget : annotationOverlays.popover->findChildren<QWidget *>()) {
        widget->setPalette(palette());
        platform::textRefresh(widget);
    }
    annotationOverlays.popover->show();
    annotationOverlays.popover->raise();
    if (auto *palette = dynamic_cast<ui::HighlightPalette *>(
                annotationOverlays.popover->findChild<QWidget *>("annotationPalette"))) {
        palette->syncRepairBounds();
    }
}

void Reader::clearAnnotationDraft()
{
    setAnnotationDragRefresh(false);
    dismissLookup(true);
    annotation->clearSelection();
    page->setAnnotationHandles({});
    annotation->resetAppearance();
    annotationShowActionsPending = annotationPageActionFailed = false;
    annotationActionAnchor = {};
    page->annotate({}, savedHighlightRects);
    annotationOverlays.popover.hideIfBuilt();
    syncMarkupRequest();
    annotationFrame.clear();
    syncAnnotations();
    settleQuickAnnotations();
}

void Reader::annotationTap(QPoint point)
{
    if (annotation->saving() || session->busy() || lifecycleHidden || services.lifecycle.suspended()
        || annotation->draft.range().start.isEmpty() || !page->annotationContains(point))
        return;
    dismissLookup(true);
    showAnnotationActions();
}

void Reader::requestAnnotationPageEdges()
{
    if (!closing())
        annotation->requestPageEdges();
}

Qt::ArrowType Reader::annotationPageEndArrow() const
{
    const auto *edges = closing() ? nullptr : annotation->pageEdges();
    if (!edges || !edges->continuesAfter)
        return Qt::NoArrow;
    const auto &last = edges->last;
    const auto &chosenEnd = annotation->draft.range().chosenEnd;
    const QString end = annotation->draft.end();
    if (chosenEnd != last.end && end != last.end
        && (last.endAfterPunctuation.isEmpty() || end != last.endAfterPunctuation))
        return Qt::NoArrow;
    return session->state().value("page_progression_rtl").toBool() ? Qt::LeftArrow : Qt::RightArrow;
}

bool Reader::canEndAnnotationOnPreviousPage() const
{
    const auto *edges = closing() ? nullptr : annotation->pageEdges();
    return edges && edges->continuesBefore && !annotation->draft.geometry().start.visible;
}

bool Reader::toggleAnnotationPageActions()
{
    const auto arrow = annotationPageEndArrow();
    const bool canEndOnPreviousPage = canEndAnnotationOnPreviousPage();
    auto anchor = page->annotationHandleRect(false);
    if ((arrow == Qt::NoArrow && !canEndOnPreviousPage) || anchor.isEmpty()
        || annotation->dragging())
        return false;
    if (annotationMenu == AnnotationMenu::PageActions && annotationOverlays.popover.shown()) {
        annotationOverlays.popover.hideIfBuilt();
        return true;
    }
    // Keep the card above horizontal text. A vertical rectangle can span the whole column.
    const auto &geometry = annotation->draft.geometry();
    if (!geometry.vertical && !geometry.rectangles.isEmpty())
        anchor.setTop(qMin(anchor.top(), geometry.rectangles.last().top() + page->topHeight()));
    QVector<AnnotationAction> actions{ { "annotationAdjustSelection",
                                         ui::ControlIcon::ExtendSelection,
                                         strings::get("annotations.adjust_selection"),
                                         [this] { annotationOverlays.popover.hideIfBuilt(); } } };
    const bool rtl = session->state().value("page_progression_rtl").toBool();
    if (arrow != Qt::NoArrow)
        actions.append({ "annotationExtendNextPage",
                         rtl ? ui::ControlIcon::Previous : ui::ControlIcon::Next,
                         strings::get("annotations.extend_next_page"),
                         [this] { moveAnnotationEndToAdjacentPage(1); } });
    if (canEndOnPreviousPage)
        actions.append({ "annotationEndOnPreviousPage",
                         rtl ? ui::ControlIcon::Next : ui::ControlIcon::Previous,
                         strings::get("annotations.end_on_previous_page"),
                         [this] { moveAnnotationEndToAdjacentPage(-1); } });
    const QPoint offset = page->mapTo(this, QPoint()) - annotationOverlays.popover->pos();
    annotationActionsFor(actions, anchor.translated(offset), AnnotationMenu::PageActions);
    return true;
}

void Reader::moveAnnotationEndToAdjacentPage(int direction)
{
    const bool available = direction > 0 ? annotationPageEndArrow() != Qt::NoArrow
                                         : canEndAnnotationOnPreviousPage();
    if (!available || annotation->dragging())
        return;
    annotationOverlays.popover.hideIfBuilt();
    annotation->moveEndToAdjacentPage(direction);
}

bool Reader::beginAnnotationDrag(QPoint point, int boundary)
{
    if (annotation->saving() || session->busy() || lifecycleHidden || closing()
        || services.lifecycle.suspended()
        || (boundary >= 0 && !annotation->mode() && !annotation->canSave())
        || (topControls->isVisible() && !annotationMenuSelectionEnabled()))
        return false;
    // Quick annotation mode enters annotation mode for each held selection,
    // so that the hold can drag across words, pages and saved highlights.
    annotation->menus.cancelReopen();
    if (boundary < 0 && quickAnnotations() && !annotation->mode())
        enterAnnotations(false);
    if (topControls->isVisible())
        dismissControls();
    dismissLookup(true);
    if (boundary < 0)
        clearAnnotationDraft();
    annotationOverlays.popover.hideIfBuilt();
    annotation->beginDrag(point, AnnotationDrag::Boundary(boundary));
    return true;
}

AnnotationController::DragActions Reader::annotationDragActions()
{
    AnnotationController::DragActions actions;
    actions.pageDirection = [this](const AnnotationPageEdges &edges, QPoint point) {
        return annotationDragPageDirection(edges, point, page->width());
    };
    actions.swipe = [this](QPoint delta) {
        if (qAbs(delta.x()) >= qMax(100, page->width() / 10)
            && qAbs(delta.x()) > qAbs(delta.y()) * 1.5 && page->swiped)
            page->swiped(delta.x() < 0 ? 1 : -1);
    };
    actions.lookup = [this] { lookupSelection(); };
    actions.selected = [this](bool allowImmediateSave) {
        if (!annotation->mode() && selectionLinkPoint().x() < 0) {
            lookupSelection();
        } else if (annotation->mode() && allowImmediateSave
                   && annotation->draft.editingId().isEmpty()
                   && preferenceCheckValue(preferences,
                                           PreferenceCheck::ImmediatelySaveHighlight)) {
            prepareAnnotation();
        } else {
            showAnnotationActions();
        }
    };
    actions.savedHit = [this](const QString &id, QRect anchor) {
        showSavedAnnotation(id, anchor.translated(page->mapTo(this, QPoint(0, page->topHeight()))));
    };
    actions.showActions = [this] {
        annotationShowActionsPending = false;
        showAnnotationActions();
    };
    actions.pageActionFailed = [this] {
        annotationPageActionFailed = true;
        annotationShowActionsPending = true;
    };
    return actions;
}

void Reader::moveAnnotationDrag(QPoint point)
{
    // The initial lookup hold keeps its word. Lookup handles can adjust the
    // range after release without enabling annotation mode.
    if (!annotation->canMoveDrag())
        return;
    setAnnotationDragRefresh(true);
    annotation->moveDrag(point);
}

void Reader::reopenAnnotationActions()
{
    if (!annotation->mode() || annotation->saving() || annotation->dragging()
        || annotation->draft.range().start.isEmpty() || annotationOverlays.popover.shown()
        || annotation->noteOpen() || annotationOverlays.removeDialog || lifecycleHidden || closing()
        || services.lifecycle.suspended() || session->busy() || topControls->isVisible())
        return;
    // One full cleanup refresh replaces the fast drawing of the drag with the
    // reading waveform, then the menu returns over a clean selection.
    requestFlash("annotation-adjusted");
    showAnnotationActions();
    update();
}

void Reader::setAnnotationDragRefresh(bool dragging)
{
    if (platform::annotationDragging(this) == dragging)
        return;
    platform::setAnnotationDragging(this, dragging);
    // The next flush redraws the dragged area with the text waveform.
    if (!dragging)
        page->update();
}

void Reader::finishAnnotationDrag(bool cancelled)
{
    setAnnotationDragRefresh(false);
    const bool repaint = cancelled && annotation->dragging();
    annotation->finishDrag(cancelled);
    if (repaint)
        paintAnnotationDraft();
}

void Reader::selectionResolved()
{
    const auto &rectangles = annotation->draft.geometry().rectangles;
    if (!rectangles.isEmpty())
        annotationActionAnchor =
                rectangles.last().translated(page->mapTo(this, QPoint(0, page->topHeight())));
    paintAnnotationDraft();
}

void Reader::prepareAnnotation(bool leave, std::function<void()> after)
{
    annotationOverlays.popover.hideIfBuilt();
    annotation->prepareSave([this] { return hostLifecycle->usbReleasing(); },
                            [this, leave, after](bool ready) {
                                if (!ready) {
                                    annotationShowActionsPending = true;
                                    annotationFrame.clear();
                                    syncAnnotations();
                                    return;
                                }
                                syncMarkupRequest();
                                saveAnnotation(leave, after);
                            });
}

QPoint Reader::selectionLinkPoint() const
{
    for (const auto &link : session->pageLinks()) {
        for (const auto &rect : link.rectangles)
            for (const auto &selection : annotation->draft.geometry().rectangles)
                if (rect.intersects(selection))
                    return link.rectangles.first().center();
    }
    return { -1, -1 };
}

void Reader::showAnnotationActions()
{
    QRect bounds;
    for (const auto &rect : annotation->draft.geometry().rectangles)
        bounds = bounds.united(rect);
    if (!bounds.isEmpty())
        bounds.adjust(-ui::px(24), -ui::px(24), ui::px(24), ui::px(24));
    bounds.translate(page->mapTo(this, QPoint(0, page->topHeight())));
    if (bounds.isEmpty())
        bounds = topControls->geometry();
    if (!annotation->mode()) {
        QVector<AnnotationAction> actions{ { "selectionLookup", ui::ControlIcon::Dictionary,
                                             strings::get("annotations.look_up"), [this] {
                                                 annotationOverlays.popover.hideIfBuilt();
                                                 lookupSelection();
                                             } } };
        const auto target = selectionLinkPoint();
        if (target.x() >= 0) {
            actions.insert(1,
                           { "selectionLink", ui::ControlIcon::Link,
                             strings::get("reader.follow_link"), [this, target] {
                                 clearAnnotationDraft();
                                 openLink(target);
                             } });
        }
        annotationActionsFor(actions, bounds);
        return;
    }
    QVector<AnnotationAction> actions{ { "annotationSave", ui::ControlIcon::SaveHighlight,
                                         strings::get(annotation->draft.editingId().isEmpty()
                                                              ? "annotations.mark_text"
                                                              : "annotations.apply_changes"),
                                         [this] { prepareAnnotation(); } } };
    const bool quickDraft = quickAnnotations() && annotation->draft.editingId().isEmpty();
    if (annotation->draft.editingId().isEmpty()) {
        // Add note saves the highlight first, then writes the note on it.
        actions.append({ "annotationAddNote", ui::ControlIcon::Note,
                         strings::get("annotations.add_note"), [this] {
                             QSet<QString> before;
                             for (const auto &item : highlights->highlights())
                                 before.insert(item.id);
                             prepareAnnotation(false, [this, before] {
                                 syncAnnotations();
                                 for (const auto &item : highlights->highlights())
                                     if (!before.contains(item.id)) {
                                         openNoteEditor(item.id);
                                         return;
                                     }
                             });
                         } });
    }
    if (!annotation->draft.editingId().isEmpty()) {
        // Adjusting a saved highlight: the note action applies the new range,
        // then opens the note, so the order matches a new selection.
        const auto id = annotation->draft.editingId();
        bool noted = false;
        for (const auto &item : highlights->highlights())
            if (item.id == id)
                noted = hasHighlightNote(item);
        actions.append({ noted ? "annotationEditNote" : "annotationAddNote", ui::ControlIcon::Note,
                         strings::get(noted ? "annotations.edit_note" : "annotations.add_note"),
                         [this, id] {
                             prepareAnnotation(false, [this, id] {
                                 syncAnnotations();
                                 openNoteEditor(id);
                             });
                         } });
    }
    if (quickDraft) {
        // Quick annotation mode also offers the actions of an ordinary
        // selection. Both leave annotation mode first, as the hold had not
        // entered it in toggleable mode.
        actions.append({ "selectionLookup", ui::ControlIcon::Dictionary,
                         strings::get("annotations.look_up"), [this] {
                             annotationOverlays.popover.hideIfBuilt();
                             annotation->setMode(false);
                             annotation->resetAppearance();
                             syncMarkupRequest();
                             lookupSelection();
                         } });
        const auto target = selectionLinkPoint();
        if (target.x() >= 0)
            actions.append({ "selectionLink", ui::ControlIcon::Link,
                             strings::get("reader.follow_link"), [this, target] {
                                 clearAnnotationDraft();
                                 leaveAnnotations(false);
                                 openLink(target);
                             } });
    }
    annotationActionsFor(
            actions, bounds, AnnotationMenu::Selection, annotation->appearance().color,
            [this](QString color) {
                annotation->chooseColor(color);
                syncAnnotationAppearance();
            },
            annotation->appearance().style,
            [this](QString style) {
                annotation->chooseStyle(style);
                syncAnnotationAppearance();
            });
    syncAnnotationAppearance();
}

void Reader::syncAnnotationAppearance()
{
    if (!annotationOverlays.popover.built())
        return;
    if (auto *picker = dynamic_cast<ui::HighlightStylePicker *>(
                annotationOverlays.popover->findChild<QWidget *>("annotationStyles"))) {
        picker->setSelectedStyle(annotation->appearance().style);
        picker->setColor(hasColorDisplay() ? annotation->appearance().color : QString("gray"));
    }
}

} // namespace kobalt::reader

namespace kobalt::reader {
void Reader::saveAnnotation(bool leave, std::function<void()> after)
{
    if (!annotation->canSave())
        return;
    annotationOverlays.popover.hideIfBuilt();
    annotation->save([this, leave, after](AnnotationController::SaveResult result) {
        annotationShowActionsPending = result == AnnotationController::SaveResult::Failed;
        if (result != AnnotationController::SaveResult::Saved) {
            annotationFrame.clear();
            syncAnnotations();
            return;
        }
        page->setAnnotationHandles({});
        annotationActionAnchor = {};
        syncMarkupRequest();
        annotationFrame.clear();
        if (after && isVisible() && !lifecycleHidden && !services.lifecycle.suspended()) {
            after();
        } else if (leave) {
            leaveAnnotations();
        } else {
            syncAnnotations();
        }
        settleQuickAnnotations();
    });
}

void Reader::updateAnnotationRects(bool showActions)
{
    if (annotation->draft.range().start.isEmpty()) {
        annotation->draft.hideRectangles();
        page->annotate({}, savedHighlightRects);
        return;
    }
    QPointer<Reader> guard(this);
    annotation->draft.refreshGeometry([guard, showActions] {
        if (!guard)
            return;
        guard->paintAnnotationDraft();
        if (showActions)
            guard->showAnnotationActions();
    });
}

bool Reader::annotationMenuSelectionEnabled() const
{
    return annotation->mode() && topControls->isVisible()
            && (navigation || bottomControls->isVisible()) && !settingsVisible()
            && !appearanceEdit.panelOpen() && !choices.shown() && !chapterGraph.shown()
            && !bookmarkList.shown() && !searchPanel.shown() && !dictionaryPanel.shown()
            && !lightPopup->isVisible();
}

void Reader::syncAnnotationControls()
{
    // Not before the overlay is built.
    if (!topControls)
        return;
    toolbarComposition.annotate->setChecked(annotation->mode());
    const bool menuOpen = topControls->isVisible();
    const bool readingOnly = !menuOpen && !settingsVisible() && !appearanceEdit.panelOpen()
            && !choices.shown() && !chapterGraph.shown() && !bookmarkList.shown()
            && !searchPanel.shown() && !dictionaryPanel.shown() && !lightPopup->isVisible();
    const bool selectionEnabled = annotationMenuSelectionEnabled();
    page->setAnnotationInputEnabled(readingOnly || dictionaryPanel.shown() || selectionEnabled);
    page->setAnnotationHandles(annotation->draft.geometry(), annotationPageEndArrow());
    syncPopoverExclusions();
}

void Reader::syncMarkupRequest()
{
    const quint64 generation = highlights->generation();
    const auto &editingId = annotation->draft.editingId();
    const auto &items = highlights->highlights();
    const bool inColor = !items.isEmpty() && hasColorDisplay();
    const bool savedChanged = !savedMarkupReady || savedMarkupGeneration != generation
            || savedMarkupEditingId != editingId || savedMarkupInColor != inColor;
    const auto &start = annotation->draft.range().start;
    const QString end = start.isEmpty() ? QString() : annotation->draft.end();
    // A new appearance preview inherits the current request in ReaderSession::openPreview.
    if (!savedChanged && annotationRequest.draftStart == start && annotationRequest.draftEnd == end)
        return;

    if (savedChanged) {
        QVector<ReaderMarkupRange> saved;
        saved.reserve(items.size());
        for (const auto &item : items) {
            if (item.id != editingId) {
                saved.append({ item.start, item.end,
                               inColor ? highlightDisplayColor(item.color) : QStringLiteral("gray"),
                               highlightDisplayStyle(item.style) });
            }
        }
        // A note edit changes the highlight generation but keeps the displayed ranges.
        if (annotationRequest.saved != saved)
            annotationRequest.saved = std::move(saved);
        savedMarkupReady = true;
        savedMarkupGeneration = generation;
        savedMarkupEditingId = editingId;
        savedMarkupInColor = inColor;
    }
    annotationRequest.draftStart = start;
    annotationRequest.draftEnd = end;
    session->setMarkup(annotationRequest);
    if (auto *preview = appearanceEdit.preview()) {
        preview->setMarkup(annotationRequest);
    }
}

void Reader::preparePresentation(std::function<void(bool)> finished)
{
    DiagnosticOperation setup("reader-presentation-setup");
    auto waiting = std::make_shared<DiagnosticOperation>("reader-presentation-wait");
    finished = [waiting, finished = std::move(finished)](bool ready) { finished(ready); };
    progressSync.preparePresentation([this, finished = std::move(finished)](bool ready) mutable {
        if (!ready) {
            finished(false);
            return;
        }
        prepareAnnotationPresentation([this, finished = std::move(finished)](bool ready) {
            if (!ready) {
                finished(false);
                return;
            }
            const auto present = [this, finished] {
                book->markNativeReading();
                saveWifiPower([this, finished] { finished(!closing() && !lifecycleHidden); });
            };
            present();
        });
    });
}

void Reader::prepareAnnotationPresentation(std::function<void(bool)> finished)
{
    DiagnosticOperation setup("reader-annotation-presentation");
    syncMarkupRequest();
    if (annotationRequest.saved.isEmpty()) {
        finished(true);
        return;
    }
    annotationPresentationReady = std::move(finished);
    refresh();
}

void Reader::finishAnnotationPresentation()
{
    if (!annotationPresentationReady || annotationPresentationCapture) {
        return;
    }
    if (closing() || lifecycleHidden || !session->error().isEmpty()) {
        auto finished = std::exchange(annotationPresentationReady, {});
        finished(false);
        return;
    }
    if (session->busy() || session->image().isNull()) {
        return;
    }
    syncMarkupRequest();
    const auto &markup = session->markup();
    if (markup.imageKey == session->image().cacheKey()
        && markup.request.saved == annotationRequest.saved) {
        syncAnnotations();
        auto finished = std::exchange(annotationPresentationReady, {});
        finished(true);
        return;
    }
    annotationPresentationCapture = true;
    QPointer<Reader> guard(this);
    session->captureMarkup([guard](bool ready) {
        if (!guard) {
            return;
        }
        guard->annotationPresentationCapture = false;
        if (!ready) {
            if (guard->session->busy()) {
                return;
            }
            auto finished = std::exchange(guard->annotationPresentationReady, {});
            if (finished) {
                finished(false);
            }
            return;
        }
        guard->refresh();
        if (guard) {
            guard->finishAnnotationPresentation();
        }
    });
}

QString Reader::annotationViewportKey() const
{
    // Preview frames have separate geometry and cannot start a lookup.
    if (appearanceEdit.panelOpen())
        return "preview:" + QString::number(page->image.cacheKey());
    // Book page estimates can change without replacing the visible text layout.
    const auto &state = session->state();
    const auto slice = state.value("slice_start").toString();
    return QString::number(session->layoutRevision()) + ':' + slice + ':'
            + QString::number(session->page()) + ':' + state.value("position").toString();
}

void Reader::syncAnnotations()
{
    syncAnnotationControls();
    if (!topControls || session->busy()) {
        return;
    }
    // A hidden loading panel cancels its request. Wake can reveal it again
    // without opening a tab or changing the displayed page.
    if (bookmarkList.shown() && bookmarkList->annotationsShown() && !highlights->sync())
        bookmarkList->showAnnotations({}, true);

    if (annotation->mode()) {
        if (annotationOverlays.popover.shown()) {
            annotationOverlays.popover->raise();
        }
    }
    const QString frame = annotationViewportKey();
    if (annotation->draft.setViewport(frame)) {
        annotationActionAnchor = {};
        annotationOverlays.popover.hideIfBuilt();
    }
    annotation->frameReady();
    syncMarkupRequest();
    const QString tintFrame = frame + (hasColorDisplay() ? ":color" : ":mono");
    const auto imageKey = page->image.cacheKey();
    // Decoding an image changes pixels, not text geometry. Keep a pending
    // selection and its actions; the viewport key above invalidates stale text.
    const ReaderSession *displayed = session;
    if (const auto *preview = appearanceEdit.preview()) {
        if (preview->image().cacheKey() == imageKey) {
            displayed = preview;
        }
    }
    const auto &markup = displayed->markup();
    const bool canShowActions = annotation->mode() && isVisible() && !lifecycleHidden
            && !services.lifecycle.suspended();
    const bool showActions = canShowActions && annotationShowActionsPending;
    const bool unchangedMarkup =
            annotationFrame != tintFrame && markup.request == annotationRequest;
    if ((annotationImageKey != imageKey || annotationPresentationReady || unchangedMarkup)
        && markup.imageKey == imageKey && markup.request.saved == annotationRequest.saved) {
        const bool unchangedViewport = annotationFrame == tintFrame;
        ++savedHighlightEpoch;
        annotationImageKey = imageKey;
        annotationFrame = tintFrame;
        savedHighlightRects.clear();
        for (const auto &group : markup.saved) {
            savedHighlightRects += group.rectangles;
        }
        annotation->draft.acceptFrame(markup.request.draftStart, markup.request.draftEnd,
                                      markup.draft, unchangedViewport);
        page->installAnnotationFrame(annotation->draft.geometry().rectangles, markup.saved,
                                     annotation->draft.geometry().vertical,
                                     &annotation->draft.geometry(), annotationPageEndArrow());
        requestAnnotationPageEdges();
        if (showActions) {
            annotationShowActionsPending = false;
            showAnnotationActions();
        }
        return;
    }
    annotationImageKey = imageKey;
    if (annotationPresentationReady) {
        return;
    }
    if (annotationFrame == tintFrame) {
        if (showActions) {
            annotationShowActionsPending = false;
            updateAnnotationRects(true);
        }
        return;
    }
    if (!highlights->sync()) {
        return;
    }
    annotationFrame = tintFrame;
    if (showActions) {
        annotationShowActionsPending = false;
    }
    updateAnnotationRects(showActions);
    savedHighlightRects.clear();
    annotation->draft.hideRectangles();
    page->annotate({}, {});
    const auto epoch = ++savedHighlightEpoch;
    QVector<QPair<QString, QString>> ranges;
    QVector<QString> colors, styles;
    const auto &items = highlights->highlights();
    const auto locations = highlights->locations();
    for (int i = 0; i < items.size(); ++i) {
        const int start = locations.pages.value(i * 2, -1),
                  end = locations.pages.value(i * 2 + 1, -1);
        if (items[i].id != annotation->draft.editingId() && start >= 0 && start <= session->page()
            && end >= session->page()) {
            ranges.append(qMakePair(items[i].start, items[i].end));
            colors.append(hasColorDisplay() ? highlightDisplayColor(items[i].color)
                                            : QString("gray"));
            styles.append(highlightDisplayStyle(items[i].style));
        }
    }
    if (ranges.isEmpty()) {
        return;
    }
    QPointer<Reader> guard(this);
    session->rangeRectGroups(ranges,
                             [guard, epoch, colors, styles](QVector<QVector<QRect>> groups) {
                                 if (!guard || guard->savedHighlightEpoch != epoch) {
                                     return;
                                 }
                                 QVector<QRect> rects;
                                 QVector<HighlightGeometry> tinted;
                                 for (int i = 0; i < groups.size(); ++i) {
                                     rects += groups[i];
                                     tinted.append({ groups[i], colors.value(i, "gray"),
                                                     styles.value(i, "shaded") });
                                 }
                                 guard->savedHighlightRects = rects;
                                 guard->paintAnnotationDraft();
                                 guard->page->setSavedHighlights(tinted);
                             });
}

QVector<BookmarkRow> Reader::annotationRows() const
{
    QVector<BookmarkRow> rows;
    const auto &items = highlights->highlights();
    const auto locations = highlights->locations();
    rows.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const auto &item = items[i];
        BookmarkRow row{
            item.id, {}, {}, item.created, locations.bookPages.value(i * 2, -1), false
        };
        if (publisherPagesEnabled()) {
            row.printedPage = locations.printedPages.value(i * 2);
            row.printedEnd = locations.printedPages.value(i * 2 + 1);
        }
        row.endPage = locations.bookPages.value(i * 2 + 1, -1);
        row.pagePending = session->state().contains("book_fraction")
                && session->state().value("rough_pages").toInt() <= 0;
        row.style = item.style;
        row.color = item.color;
        row.sourceOrder = locations.order.value(i * 2, -1);
        row.hasNote = hasHighlightNote(item);
        rows.append(row);
    }
    return rows;
}

void Reader::editAnnotation(const QString &id, bool navigate)
{
    if (annotation->draft.dirty() && !annotation->draft.range().start.isEmpty()
        && annotation->draft.editingId() != id) {
        QRect anchor =
                annotationActionAnchor.isEmpty() ? topControls->geometry() : annotationActionAnchor;
        annotationActionsFor({ { "annotationSwitchSave", ui::ControlIcon::SaveHighlight,
                                 strings::get("annotations.save_then_edit"),
                                 [this, id, navigate] {
                                     prepareAnnotation(false, [this, id, navigate] {
                                         editAnnotation(id, navigate);
                                     });
                                 } },
                               { "annotationSwitchDiscard", ui::ControlIcon::ClearSelection,
                                 strings::get("annotations.discard_then_edit"),
                                 [this, id, navigate] {
                                     clearAnnotationDraft();
                                     editAnnotation(id, navigate);
                                 } } },
                             anchor);
        annotationOverlays.popover->findChild<QPushButton *>("annotationSwitchSave")
                ->setEnabled(!annotation->draft.range().end.isEmpty());
        return;
    }
    for (const auto &item : highlights->highlights()) {
        if (item.id != id) {
            continue;
        }
        Highlight detail;
        if (!highlights->detail(id, &detail)) {
            annotationActionsFor({}, topControls->geometry());
            return;
        }
        bookmarkList.hideIfBuilt();
        enterAnnotations();
        annotation->edit(item);
        annotationShowActionsPending = false;
        annotationOverlays.popover.hideIfBuilt();
        if (navigate) {
            session->goTo(item.start);
        }
        syncMarkupRequest();
        annotationFrame.clear();
        syncAnnotations();
        return;
    }
}

void Reader::showSavedAnnotation(const QString &id, QRect anchor, bool navigate)
{
    if (!features::enabled(preferences, features::Annotations))
        return;
    annotation->locateSaved(id, [this, id, anchor, navigate](SavedLocation location) {
        if (location.bounds.isEmpty())
            location.bounds = anchor;
        else
            location.bounds.translate(page->mapTo(this, QPoint(0, page->topHeight())));
        showSavedAnnotationAt(id, location, navigate);
    });
}

Reader::AnnotationAction Reader::savedLookupAction(SavedLocation location)
{
    return { "selectionLookup", ui::ControlIcon::Dictionary, strings::get("annotations.look_up"),
             [this, location] {
                 clearAnnotationDraft();
                 lookupRange(location.range, [this, location] {
                     lookupBounds = location.bounds;
                     lookupVertical = location.vertical;
                 });
             } };
}

void Reader::showSavedAnnotationAt(const QString &id, SavedLocation location, bool navigate)
{
    if (!features::enabled(preferences, features::Annotations))
        return;
    const Highlight *item = nullptr;
    for (const auto &row : highlights->highlights())
        if (row.id == id)
            item = &row;
    if (!item)
        return;
    if (!hasHighlightNote(*item)) {
        showSavedAppearance(id, location, navigate, false);
        return;
    }
    // A highlight with a note shows the note and its actions. Its color and
    // style wait behind Color.
    const auto anchor = location.bounds;
    Highlight detail;
    if (!highlights->detail(id, &detail)) {
        annotationActionsFor({}, anchor);
        return;
    }
    annotation->showAppearance(*item);
    annotationActionsFor(
            { { "annotationEditNote", ui::ControlIcon::Note, strings::get("annotations.edit_note"),
                [this, id] { openNoteEditor(id); } },
              { "annotationAppearance", ui::ControlIcon::Styling,
                strings::get(hasColorDisplay() ? "annotations.color" : "annotations.style"),
                [this, id, location, navigate] {
                    showSavedAppearance(id, location, navigate, true);
                } },
              { "annotationEdit", ui::ControlIcon::EditHighlight, strings::get("annotations.edit"),
                [this, id, navigate, anchor] {
                    annotationOverlays.popover.hideIfBuilt();
                    annotationActionAnchor = anchor;
                    editAnnotation(id, navigate);
                } },
              savedLookupAction(location),
              { "annotationRemove", ui::ControlIcon::RemoveHighlight,
                strings::get("annotations.remove"),
                [this, id] {
                    annotationOverlays.popover.hideIfBuilt();
                    removeAnnotation(id);
                } } },
            anchor, AnnotationMenu::Selection, {}, {}, {}, {}, detail.note);
}

void Reader::showSavedAppearance(const QString &id, SavedLocation location, bool navigate,
                                 bool colorStep)
{
    const auto anchor = location.bounds;
    for (const auto &item : highlights->highlights()) {
        if (item.id == id) {
            annotation->showAppearance(item);
            break;
        }
    }
    QVector<AnnotationAction> actions{
        { "annotationApply", ui::ControlIcon::SaveHighlight,
          strings::get("annotations.apply_changes"),
          [this, id, anchor] {
              if (annotation->applyAppearance(id)) {
                  annotationOverlays.popover.hideIfBuilt();
                  annotationFrame.clear();
                  syncAnnotations();
                  settleQuickAnnotations();
              } else {
                  auto *picker = dynamic_cast<ui::HighlightStylePicker *>(
                          annotationOverlays.popover->findChild<QWidget *>("annotationStyles"));
                  if (picker) {
                      picker->setError(strings::get("annotations.save_failed"),
                                       annotation->appearance().style);
                      auto *card = annotationOverlays.popover->card();
                      card->rows()->activate();
                      card->fitToWidth(card->width());
                      annotationOverlays.popover->anchorTo(anchor);
                  }
              }
          } }
    };
    if (colorStep) {
        // Discard leaves the choices unsaved and returns to the note.
        actions.append({ "annotationDiscard", ui::ControlIcon::Undo,
                         strings::get("annotations.discard"), [this, id, location, navigate] {
                             showSavedAnnotationAt(id, location, navigate);
                         } });
    } else {
        actions.append({ "annotationAddNote", ui::ControlIcon::Note,
                         strings::get("annotations.add_note"),
                         [this, id] { openNoteEditor(id); } });
        actions.append({ "annotationEdit", ui::ControlIcon::EditHighlight,
                         strings::get("annotations.edit"), [this, id, navigate, anchor] {
                             annotationOverlays.popover.hideIfBuilt();
                             annotationActionAnchor = anchor;
                             const auto appearance = annotation->appearance();
                             editAnnotation(id, navigate);
                             annotation->useForEdit(appearance);
                         } });
        actions.append(savedLookupAction(location));
        actions.append({ "annotationRemove", ui::ControlIcon::RemoveHighlight,
                         strings::get("annotations.remove"), [this, id] {
                             annotationOverlays.popover.hideIfBuilt();
                             removeAnnotation(id);
                         } });
    }
    annotationActionsFor(
            actions, anchor, AnnotationMenu::Selection, annotation->appearance().color,
            [this](QString color) {
                annotation->previewColor(color);
                syncAnnotationAppearance();
            },
            annotation->appearance().style,
            [this](QString style) {
                annotation->previewStyle(style);
                syncAnnotationAppearance();
            });
    syncAnnotationAppearance();
}

void Reader::openNoteEditor(const QString &id)
{
    Highlight detail;
    if (!annotation->loadNote(id, detail)) {
        annotationActionsFor({}, topControls->geometry());
        return;
    }
    annotationOverlays.popover.hideIfBuilt();
    const NotePassage passage{ detail.text, detail.chapter, highlightDisplayStyle(detail.style),
                               hasColorDisplay() ? highlightDisplayColor(detail.color)
                                                 : QStringLiteral("gray"),
                               kobalt::BookmarkList::excerptFontFor(bookFace()) };
    annotation->openNote(this, services.integrations.keyboard, detail, passage, [this] {
        annotationFrame.clear();
        syncAnnotations();
        settleQuickAnnotations();
    });
}

void Reader::showAnnotationMatches(QVector<QString> ids, QRect anchor, int listPage)
{
    const int reservedRows =
            annotation->mode() ? (annotation->draft.range().start.isEmpty() ? 4 : 5) : 3;
    const int pageSize = qBound(1,
                                (height() - 2 * int(metrics::notice::sideClearance))
                                                / int(metrics::links::actionHeight)
                                        - reservedRows,
                                3);
    const int pages = qMax(1, (ids.size() + pageSize - 1) / pageSize);
    listPage = qBound(0, listPage, pages - 1);
    QVector<AnnotationAction> actions;
    QStringList requested;
    for (int i = listPage * pageSize; i < qMin(ids.size(), (listPage + 1) * pageSize); ++i)
        requested.append(ids[i]);
    QVector<HighlightExcerpt> excerpts;
    if (!highlights->excerpts(requested, &excerpts)) {
        annotationActionsFor({}, anchor);
        return;
    }
    for (int i = listPage * pageSize; i < qMin(ids.size(), (listPage + 1) * pageSize); ++i) {
        for (const auto &item : excerpts) {
            if (item.id != ids[i]) {
                continue;
            }
            const auto excerpt = strings::get("common.numbered_title")
                                         .arg(i + 1)
                                         .arg(elideBookmarkExcerpt(item.text.simplified(), 36, 36));
            const QString name = QString("annotationMatch%1").arg(i);
            const QString id = item.id;
            actions.append({ name, ui::ControlIcon::Annotate, excerpt,
                             [this, id, anchor] { showSavedAnnotation(id, anchor); } });
        }
    }
    if (pages > 1) {
        actions.append({ "annotationMatchPrevious", ui::ControlIcon::Previous,
                         strings::get("annotations.previous_matches"),
                         [this, ids, anchor, listPage, pages] {
                             showAnnotationMatches(ids, anchor, (listPage + pages - 1) % pages);
                         } });
        actions.append({ "annotationMatchNext", ui::ControlIcon::Next,
                         strings::get("annotations.next_matches"),
                         [this, ids, anchor, listPage, pages] {
                             showAnnotationMatches(ids, anchor, (listPage + 1) % pages);
                         } });
    }
    annotationActionsFor(actions, anchor);
}

void Reader::removeAnnotation(const QString &id)
{
    if (annotationOverlays.removeDialog) {
        return;
    }
    QVector<HighlightExcerpt> details;
    if (!highlights->excerpts({ id }, &details) || details.size() != 1) {
        annotationActionsFor({}, topControls->geometry());
        return;
    }
    QString excerpt = details.first().text;
    QString label;
    bool screen = false;
    for (const auto &row : annotationRows()) {
        if (row.position == id) {
            label = locationPageLabel(row.page, row.printedPage);
            screen = publisherPagesEnabled() && row.printedPage.isEmpty();
            break;
        }
    }
    if (excerpt.isEmpty())
        return;
    excerpt = elideBookmarkExcerpt(excerpt, 40, 80);
    const auto detail = !label.isEmpty()
            ? strings::get(screen ? "bookmarks.remove_screen_detail" : "bookmarks.remove_detail")
                      .arg(label, excerpt)
            : excerpt;
    auto *choice =
            new ui::ChoiceModal(this, { detail, strings::get("annotations.remove_prompt"), {} },
                                { strings::get("common.cancel"), "keepAnnotation" },
                                { strings::get("annotations.remove"), "confirmRemoveAnnotation" });
    annotationOverlays.removeDialog = choice;
    choice->setObjectName("removeAnnotation");
    auto *text = choice->descriptionLabel();
    text->setObjectName("removeAnnotationDetail");
    ui::setTreeLook(text, ui::looks::font(metrics::chrome::descriptionText).captionInk());
    const auto finish = [this, id, dialog = annotationOverlays.removeDialog](bool remove) {
        if (!annotationOverlays.closeRemoval(dialog.data()))
            return;
        if (remove) {
            highlights->remove(id);
            // The session's changed callback updates the list and markup once.
        }
        settleQuickAnnotations();
    };
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [finish] { finish(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [finish] { finish(true); });
    choice->show();
    choice->raise();
}
} // namespace kobalt::reader
