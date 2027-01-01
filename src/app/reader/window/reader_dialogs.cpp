#include "app/reader/settings/dialogs/control_choice.h"
#include "app/reader/settings/choice_labels.h"
#include "ui/controls/labels/interface_label.h"
#include <QButtonGroup>
#include "app/about/update_settings_modal.h"
#include "reading/header_footer.h"
#include "settings/preferences.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "ui/controls/buttons/button.h"
#include "app/reader/settings/dialogs/tap_zones_dialog.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/rows/list_header.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/style/theme.h"
#include "assets/font_catalog.h"
#include "reader_p.h"
#include "save_error_view.h"
#include "ui/dialogs/choice_sheet.h"
#include "app/reader/settings/settings_panel.h"
#include "support/qt_compat.h"
#include "support/diagnostics.h"
#include "support/percentage_text.h"
#include "ui/style/look.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/fonts.h"
#include "app/reader/settings/dialogs/sleep_greeting.h"
#include "reading/appearance_settings.h"
#include "settings/page_navigation.h"
#include "render/sleep_frame.h"
#include "settings/session_timeout.h"
#include "storage/reader_storage.h"
#include <QDateTime>
#include <QGridLayout>
#include <utility>

namespace kobalt::reader {
namespace strings = kobalt::strings;
namespace metrics = kobalt::ui::metrics;
using kobalt::platform::textRefresh;
using kobalt::ui::makeButton;

namespace {
void showFocusedDialog(const QPointer<ui::ModalOverlay> &dialog)
{
    for (auto *widget : dialog->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(dialog);
    dialog->show();
    dialog->raise();
    dialog->setFocus();
}
} // namespace

void Reader::askDebugExit(DebugExit action)
{
    if (debugExitDialog || !hostLifecycle->canRequestExit())
        return;
    const bool allBooks = action == DebugExit::ClearCaches;
    const bool boox = action == DebugExit::BooxRefresh;
    const QString name = boox ? "booxRefresh" : "cacheEviction";
    const auto title = boox
            ? strings::get("settings.boox_refresh_title")
            : strings::get(allBooks ? "debug.clear_caches_title" : "debug.evict_cache_title");
    const auto description = boox
            ? strings::get("settings.boox_refresh_confirm")
            : strings::get(allBooks ? "debug.clear_caches_confirm_description"
                                    : "debug.evict_cache_confirm_description");
    const auto confirm = boox ? strings::get("common.apply")
                              : strings::get(allBooks ? "debug.clear" : "debug.evict");
    auto *choice = new ui::ChoiceModal(this, { description, title, {}, name + "Prompt" },
                                       { strings::get("common.cancel"), name + "Cancel" },
                                       { confirm, name + "Confirm" });
    debugExitDialog = choice;
    debugExitDialog->setObjectName(name);
    auto finish = [this, action](bool confirmed) {
        if (!debugExitDialog)
            return;
        debugExitDialog->hide();
        debugExitDialog->deleteLater();
        debugExitDialog.clear();
        if (!confirmed || !hostLifecycle->canRequestExit()) {
            refresh();
            return;
        }
        // Run only after the normal close has saved the reader's position.
        debugExit = action;
        if (action != DebugExit::BooxRefresh)
            diagnostic("document-cache-eviction-requested",
                       { { "all_books", action == DebugExit::ClearCaches } },
                       DiagnosticSeverity::Warning);
        close();
    };
    choice->dismissed = [finish] { finish(false); };
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [finish] { finish(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [finish] { finish(true); });
    showFocusedDialog(debugExitDialog);
}

void Reader::confirmCustomReplace(const std::function<void()> &proceed,
                                  const std::function<void()> &cancel)
{
    using kobalt::headerfooter::Preset;
    // Custom itself, or a Custom that still matches Kobalt, has nothing to lose.
    if (chromePreset == Preset::Custom || !customModified()) {
        proceed();
        return;
    }
    if (customReplaceDialog)
        return;
    auto *choice = new ui::ChoiceModal(
            this,
            { strings::get("header_footer.replace_custom_detail")
                      .arg(kobalt::headerfooter::presetLabel(chromePreset)),
              strings::get("header_footer.replace_custom_prompt"),
              {} },
            { strings::get("common.cancel"), "keepCustomLayout" },
            { strings::get("header_footer.replace_custom"), "replaceCustomLayout" });
    customReplaceDialog = choice;
    customReplaceDialog->setObjectName("replaceCustom");
    auto *text = choice->descriptionLabel();
    text->setObjectName("replaceCustomDetail");
    kobalt::ui::setTreeLook(text,
                            kobalt::ui::looks::font(metrics::chrome::descriptionText).captionInk());
    auto finish = [this, proceed, cancel](bool replace) {
        if (!customReplaceDialog)
            return;
        customReplaceDialog->hide();
        customReplaceDialog->deleteLater();
        customReplaceDialog.clear();
        if (replace)
            proceed();
        else
            cancel();
        refresh();
    };
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [finish] { finish(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [finish] { finish(true); });
    // A tap outside the card keeps the layout, as Cancel does.
    choice->dismissed = [finish] { finish(false); };
    showFocusedDialog(customReplaceDialog);
}

void Reader::showFontDefaultDialog(const QString &face, bool instructions)
{
    if (session->temporaryTypography())
        return;
    if (fontDefaultDialog || !appearanceEdit->panelOpen())
        return;
    const auto current = preferences.value("default_font_face").toString(defaultFontFace);
    const bool alreadyDefault = face == current;
    const auto label =
            face.isEmpty() ? strings::get("reader.publisher_fonts") : fontDisplayName(face);
    const ui::ModalContent content{
        instructions ? strings::get("reader.default_font_instructions")
                : alreadyDefault
                ? strings::get("reader.already_default_font").arg(label)
                : (face == defaultFontFace ? strings::get("reader.restore_default_font_description")
                                           : strings::get("reader.make_default_font_description")),
        instructions || alreadyDefault ? strings::get("reader.your_default_font")
                                       : strings::get("reader.make_default_font").arg(label),
        {},
        "fontDefaultTitle"
    };
    const ui::ModalAction primary{ instructions || alreadyDefault
                                           ? strings::get("common.ok")
                                           : strings::get("reader.make_default"),
                                   "fontDefaultConfirm" };
    ui::ModalOverlay *dialog;
    QLabel *message;
    QPushButton *confirm;
    QPushButton *cancel = nullptr;
    if (instructions || alreadyDefault) {
        auto *notice = new ui::NoticeModal(this, content, primary);
        dialog = notice;
        message = notice->descriptionLabel();
        confirm = notice->primaryButton();
    } else {
        auto *choice = new ui::ChoiceModal(
                this, content, { strings::get("common.cancel"), "fontDefaultCancel" }, primary);
        dialog = choice;
        message = choice->descriptionLabel();
        confirm = choice->primaryButton();
        cancel = choice->secondaryButton();
    }
    fontDefaultDialog = dialog;
    dialog->setObjectName("fontDefaultDialog");
    auto *card = dialog->card();
    message->setObjectName("fontDefaultMessage");
    const auto dismiss = [this, dialog] {
        dialog->hide();
        dialog->deleteLater();
        fontDefaultDialog.clear();
        choices->setFocus();
        refresh();
    };
    dialog->dismissed = dismiss;
    if (cancel)
        connect(cancel, &QPushButton::clicked, this, dismiss);
    connect(confirm, &QPushButton::clicked, this,
            [this, face, instructions, alreadyDefault, dismiss] {
                if (instructions || alreadyDefault) {
                    dismiss();
                    return;
                }
                if (appearanceEdit->preview() && appearanceEdit->preview()->busy())
                    return;
                diagnostic("font-default-confirm", {}, false);
                auto next = preferences;
                next["default_font_face"] = face;
                applyPreferences(next);
                dismiss();
                appearanceEdit->mutate([face](ReaderSession &preview) {
                    const auto patch = appearance::Patch(
                            qt::object({ { "default_font_face",
                                           face.isEmpty() ? QString(defaultFontFace) : face } }));
                    preview.requestAppearance(preview.displayedAppearance().settings.edited(patch));
                });
                showFontPicker();
                diagnostic("font-default-applied", {}, false);
            });
    for (auto *button : card->findChildren<QPushButton *>()) {
        button->setFocusPolicy(Qt::StrongFocus);
    }
    dialog->show();
    dialog->raise();
    confirm->setFocus();
    for (auto *widget : dialog->findChildren<QWidget *>())
        textRefresh(widget);
}

void Reader::presentNotice(ui::ModalOverlay *notice, QPushButton *confirm,
                           QPointer<ui::ModalOverlay> &slot, void (*afterDismiss)(Reader &))
{
    const auto dismiss = [this, notice, &slot, afterDismiss] {
        if (slot != notice)
            return;
        BookGuard guard(this);
        notice->hide();
        if (!guard || slot != notice)
            return;
        notice->deleteLater();
        slot.clear();
        if (imageViewer.shown())
            imageInputTarget()->setFocus();
        if (afterDismiss)
            afterDismiss(*this);
        updateOrientationBlock();
        refresh();
    };
    notice->dismissed = dismiss;
    connect(confirm, &QPushButton::clicked, this, dismiss);
    notice->show();
    notice->raise();
    confirm->setFocus();
    updateOrientationBlock();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
}

void Reader::showFormattingWarning()
{
    if (formattingWarningDialog || closing() || lifecycleHidden || services.lifecycle.suspended()) {
        return;
    }
    session->cancelPendingTurn();
    auto *notice =
            new kobalt::ui::NoticeModal(this,
                                        { strings::get("reader.formatting_warning_description"),
                                          strings::get("reader.formatting_warning"),
                                          {} },
                                        { strings::get("common.ok"), "formattingWarningConfirm" });
    formattingWarningDialog = notice;
    notice->setObjectName("formattingWarningDialog");
    presentNotice(notice, notice->primaryButton(), formattingWarningDialog);
}

void Reader::showMemoryLimitWarning()
{
    if (memoryLimitWarningDialog || closing() || lifecycleHidden
        || services.lifecycle.suspended()) {
        return;
    }
    session->cancelPendingTurn();
    auto *notice =
            new kobalt::ui::NoticeModal(this,
                                        { strings::get("reader.memory_limit_warning_description"),
                                          strings::get("reader.memory_limit_warning"),
                                          {} },
                                        { strings::get("common.ok"), "memoryLimitWarningConfirm" });
    memoryLimitWarningDialog = notice;
    notice->setObjectName("memoryLimitWarningDialog");
    if (auto *description =
                dynamic_cast<kobalt::ui::InterfaceLabel *>(notice->descriptionLabel())) {
        description->setAlignment(Qt::AlignLeft);
        description->setBalancedWrapping(false);
    }
    presentNotice(notice, notice->primaryButton(), memoryLimitWarningDialog, [](Reader &reader) {
        if (reader.book && !reader.book->memoryLimitWarningDismissed()) {
            reader.book->dismissMemoryLimitWarning();
            reader.book->queueCheckpoint();
        }
    });
}

bool Reader::progressBlocked() const
{
    // The sync prompt is the choice itself, so positionPromptOpen() does not
    // apply here.
    // An exit waits for this choice, and nothing can leave highlight mode anymore.
    return lifecycleHidden || closeSaveError || hostLifecycle->progressBlocked()
            || bool(debugDialog) || bool(finishDialog) || bool(progressSync->dialog())
            || hasWarningOrErrorDialog() || book->deviceTransition()
            || services.lifecycle.suspended() || !isVisible() || session->busy() || sheetOpen()
            || readingToolOpen() || appearanceEdit->applying() || imageViewer.shown()
            || (annotation->mode() && !exitPending()) || bookmarkList.shown()
            || topControls->isVisible();
}

void Reader::recoverSleepSave()
{
    if (!sleepSave->pending() || !readerEventsEnabled || !takesInput() || book->deviceTransition()
        || closeSaveError)
        return;
    if (sleepSave->startBackgroundRetry())
        return;
    auto *notice = new SaveErrorView(this);
    closeSaveError = notice;
    notice->setGeometry(rect());
    auto dismiss = [this, guard = BookGuard(this), dialog = QPointer<SaveErrorView>(notice)] {
        if (!guard || !dialog || closeSaveError.data() != dialog.data())
            return;
        sleepSave->dismiss();
        dismissSaveError();
        resumeProgressChoices();
    };
    notice->dismissed = dismiss;
    connect(notice->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(notice->primaryButton(), &QPushButton::clicked, this, [this, notice, dismiss] {
        if (closeSaveError != notice)
            return;
        notice->primaryButton()->setEnabled(false);
        const BookGuard guard(this);
        const QPointer<SaveErrorView> dialog(notice);
        sleepSave->retry([guard, dialog, dismiss](bool saved) {
            if (!guard || !dialog || guard->closeSaveError.data() != dialog.data())
                return;
            if (!saved) {
                dialog->descriptionLabel()->setText(
                        strings::get("sleep.reading_time_retry_failed"));
                dialog->fitCard();
                dialog->primaryButton()->setEnabled(true);
                dialog->primaryButton()->setFocus();
            } else {
                dismiss();
            }
        });
    });
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
}

bool Reader::dismissSaveError()
{
    if (!closeSaveError)
        return false;
    const auto notice = closeSaveError;
    closeSaveError.clear();
    notice->hide();
    notice->deleteLater();
    return true;
}

void Reader::hideMenuForExitDialog()
{
    if (exitPending() && topControls->isVisible())
        hideControls(false);
}

void Reader::showSaveError(BookLifecycleController::SaveError error)
{
    if (closeSaveError)
        return;
    hideMenuForExitDialog();
    const bool transition = closing();
    if (transition)
        setEnabled(true);
    const auto brand =
            !transition && book->hasNativeProgress() ? services.hardware.brand : ReaderBrand::Other;
    auto *notice = new SaveErrorView(this, error.detail, error.options, brand);
    closeSaveError = notice;
    notice->setGeometry(rect());
    using Answer = BookLifecycleController::SaveError::Answer;
    const auto respond = [this, guard = BookGuard(this), dialog = QPointer<SaveErrorView>(notice),
                          transition, answer = std::move(error.answer)](Answer choice) {
        if (!guard || !dialog || closeSaveError.data() != dialog.data())
            return;
        dismissSaveError();
        if (transition) {
            setEnabled(false);
            if (switchSavePrompt)
                switchSavePrompt(false);
        }
        answer(choice);
    };
    connect(notice->primaryButton(), &QPushButton::clicked, this,
            [respond] { respond(Answer::Retry); });
    if (notice->quitButton())
        connect(notice->quitButton(), &QPushButton::clicked, this,
                [respond] { respond(Answer::Quit); });
    if (transition) {
        notice->secondaryButton()->hide();
        if (switchSavePrompt)
            switchSavePrompt(true);
        presentation->showReader(this, false);
    } else {
        notice->dismissed = [respond] { respond(Answer::KeepReading); };
        connect(notice->secondaryButton(), &QPushButton::clicked, this, notice->dismissed);
    }
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
    if (!transition || switchSavePrompt)
        showReloadStep();
}

void Reader::showExitSyncWait()
{
    hideMenuForExitDialog();
    const auto brand = readerBrandName(services.hardware.brand);
    const auto title = brand.isEmpty() ? strings::get("closing.sync_title")
                                       : strings::get("closing.sync_title_brand").arg(brand);
    auto *choice =
            new ui::ChoiceModal(this, { strings::get("closing.sync_detail"), title, {} },
                                { strings::get("closing.local_only"), "exitLocalOnly" },
                                { strings::get("closing.wait_for_sync"), "exitWaitForSync" });
    syncDialog = choice;
    choice->setGeometry(rect());
    choice->dismissed = [this, dialog = QPointer<ui::ChoiceModal>(choice)] {
        if (dialog && syncDialog.data() == dialog.data())
            hostLifecycle->cancelExit();
    };
    auto *wait = choice->primaryButton();
    connect(wait, &QPushButton::clicked, choice, [choice, wait] {
        wait->setText(strings::get("closing.waiting_for_sync"));
        wait->setEnabled(false);
        choice->setFocus();
    });
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [this, choice] {
        if (syncDialog == choice)
            hostLifecycle->chooseLocalOnly();
    });
    // Some firmware versions do not signal the end of every sync.
    auto *poll = new QTimer(choice);
    connect(poll, &QTimer::timeout, this, [this, choice] {
        if (syncDialog == choice)
            hostLifecycle->finishExit();
    });
    poll->start(1000);
    for (auto *widget : choice->findChildren<QWidget *>())
        textRefresh(widget);
    choice->show();
    choice->raise();
    choice->primaryButton()->setFocus();
    showReloadStep();
}

void Reader::dismissProgressChoice()
{
    if (!syncDialog)
        return;
    const auto dialog = syncDialog;
    syncDialog.clear();
    dialog->hide();
    dialog->deleteLater();
}

void Reader::showProgressChoice()
{
    if (!book->pendingProgress()) {
        dismissProgressChoice();
        return;
    }
    // A visible menu normally defers this prompt, but the exit needs its answer.
    hideMenuForExitDialog();
    if (progressBlocked() || importingProgress)
        return;
    if (syncDialog) {
        syncDialog->show();
        syncDialog->raise();
        showReloadStep();
        return;
    }
    if (comparingProgress)
        return;
    const auto shown = book->candidate();
    const auto anchor = session->state().value("position").toString();
    comparingProgress = true;
    session->compareNativePosition(
            shown.location, [this, shown, anchor](const kobalt::PositionComparison &result) {
                using Status = kobalt::PositionComparison::Status;
                comparingProgress = false;
                if (result.status == Status::Stale)
                    return;
                if (progressBlocked()) {
                    progressCheckDeferred = true;
                    return;
                }
                if (!book->pendingProgress() || !(book->candidate() == shown)
                    || session->state().value("position").toString() != anchor)
                    return;
                buildProgressChoice(shown, result.direction, result.status == Status::Compared);
            });
}

void Reader::buildProgressChoice(const kobalt::ReadingProgress &shown, int direction, bool located)
{
    session->cancelPendingTurn();
    QString prompt;
    if (shown.status == 2)
        prompt = strings::get("sync.finished");
    else if (!located)
        prompt = strings::get("sync.unlocated");
    else if (direction < 0)
        prompt = strings::get("sync.before");
    else if (direction > 0)
        prompt = strings::get("sync.after");
    else
        prompt = strings::get("sync.same");
    auto *choice = new ui::ChoiceModal(
            this, { prompt, strings::get("sync.title"), {} },
            { strings::get("reader.keep_reading_here"), "keepPosition" },
            { strings::get("reader.go_to_synced_position"), "goToSyncedPosition" });
    syncDialog = choice;
    auto *card = choice->card();
    card->setObjectName("syncedPosition");
    auto *message = choice->descriptionLabel();
    message->setObjectName("syncedPositionMessage");
    auto *keep = choice->secondaryButton(), *go = choice->primaryButton();
    if (orientation)
        orientation->setBlocked(true);
    // A choice that cannot be made is left out rather than shown disabled.
    go->setVisible(!shown.location.isEmpty());
    if (shown.location.isEmpty()) {
        keep->setPrimaryAction(true);
    }
    connect(keep, &QPushButton::clicked, this, [this, choice, shown, located, go] {
        if (syncDialog != choice || progressBlocked())
            return;
        const bool importFailed = !shown.location.isEmpty() && (!located || go->isHidden());
        book->acknowledge(shown, false, importFailed);
        sleepSave->invalidateNativePosition();
        dismissProgressChoice();
        hostLifecycle->queueCheckpoint();
        refresh();
        progressTick();
    });
    connect(go, &QPushButton::clicked, this, [this, choice, shown, message, go, keep] {
        if (syncDialog != choice || progressBlocked())
            return;
        const auto imported = [this, owner = BookGuard(this),
                               dialog = QPointer<ui::ChoiceModal>(choice), shown, message, go,
                               keep](const QString &error) {
            if (!owner)
                return;
            importingProgress = false;
            if (!dialog || syncDialog.data() != dialog.data())
                return;
            if (!error.isEmpty()) {
                // Acknowledge the message without replacing the unresolved bookmark.
                message->setText(strings::get("sync.position_unavailable"));
                go->hide();
                keep->setText(strings::get("common.ok"));
                keep->setPrimaryAction(true);
                ui::setLook(keep, ui::looks::primary());
                dialog->card()->fitToWidth(dialog->card()->width());
                dialog->centerCard();
                keep->setEnabled(true);
                return;
            }
            book->acknowledge(shown, true);
            sleepSave->invalidateNativePosition();
            dismissProgressChoice();
            hostLifecycle->queueCheckpoint();
        };
        if (session->goToNative(shown.location, imported)) {
            importingProgress = true;
            go->setEnabled(false);
            keep->setEnabled(false);
        }
    });
    showFocusedDialog(syncDialog);
    // The comparison can end without a choice. Paint only once there is one.
    showReloadStep();
}

void Reader::resumeHostProgress(const ReadingProgress &row, std::function<bool()> current,
                                std::function<void(bool)> done)
{
    if (!row.valid || row.location.isEmpty() || row.book != book->candidate().book
        || importingProgress || syncDialog || closing() || savingExit()
        || book->deviceTransition()) {
        done(false);
        return;
    }
    const auto imported = [this, owner = BookGuard(this), current, row,
                           done](const QString &error) {
        if (!owner)
            return;
        importingProgress = false;
        if (!current())
            return;
        if (error.isEmpty()) {
            book->acceptHostProgress(row);
            sleepSave->invalidateNativePosition();
            hostLifecycle->queueCheckpoint();
        }
        done(error.isEmpty());
    };
    importingProgress = session->goToNative(row.location, imported);
    if (!importingProgress)
        done(false);
}

void Reader::showProgressDebug()
{
    if (!services.diagnostics.simulateProgress)
        return;
    if (debugDialog) {
        debugDialog->show();
        debugDialog->raise();
        return;
    }
    auto *dialog = new kobalt::ui::ModalOverlay(this);
    debugDialog = dialog;
    auto *card = dialog->card();
    card->setObjectName("progressDebug");
    auto *rows = card->rows();
    auto *message = card->message(services.diagnostics.progressDescription);
    auto dismiss = [this, dialog] {
        dialog->hide();
        dialog->deleteLater();
        debugDialog.clear();
    };
    const bool available = services.diagnostics.progressAvailable
            && services.diagnostics.progressAvailable(book->identity());
    auto action = [this, dialog, card, rows, message, available,
                   dismiss](const char *name, const QString &label, ProgressSimulation kind) {
        auto *button = new kobalt::ui::Button(label, card);
        button->setObjectName(name);
        button->setEnabled(available);
        rows->addWidget(button);
        connect(button, &QPushButton::clicked, dialog, [this, message, kind, dismiss] {
            const auto current = book->readProgress();
            if (!services.diagnostics.simulateProgress(kind, current)) {
                message->setText(strings::get(
                        "reader.the_simulation_failed_no_successful_update_was_reported"));
                if (debugDialog) {
                    debugDialog->card()->fitToWidth(debugDialog->card()->width());
                    debugDialog->centerCard();
                }
                return;
            }
            dismiss();
            applySettings();
            book->invalidateProgress();
        });
    };
    action("debugNewPosition", strings::get("reader.new_synced_position"),
           ProgressSimulation::NewPosition);
    action("debugDuplicate", strings::get("reader.duplicate_current_update"),
           ProgressSimulation::Duplicate);
    action("debugStale", strings::get("reader.older_synced_position"),
           ProgressSimulation::OlderPosition);
    action("debugFinished", strings::get("reader.book_marked_finished"),
           ProgressSimulation::Finished);
    action("debugSaveFailure", strings::get("reader.fail_next_native_save"),
           ProgressSimulation::SaveFailure);
    auto *done = new kobalt::ui::Button(strings::get("common.back"), card);
    done->setObjectName("debugBack");
    rows->addWidget(done);
    connect(done, &QPushButton::clicked, dialog, dismiss);
    card->fitToWidth(
            qMin<int>(metrics::notice::cardWidth, width() - 2 * metrics::notice::sideClearance));
    dialog->centerCard();
    showFocusedDialog(debugDialog);
}

void Reader::showFinishChoice(bool saved)
{
    if (saved)
        hideMenuForExitDialog();
    if (!saved) {
        page->notice = strings::get("reader.could_not_save_reading_position");
        page->refreshContent();
        return;
    }
    auto *choice =
            new ui::ChoiceModal(this, { {}, strings::get("finish.prompt"), {}, "finishBookPrompt" },
                                { strings::get("finish.still_reading"), "stillReading" },
                                { strings::get("finish.mark_finished"), "markFinished" });
    finishDialog = choice;
    finishChoiceForExit = exitPending();
    finishDialog->setObjectName("finishBook");
    finishDialog->setGeometry(rect());
    auto *card = finishDialog->card();
    auto *suppress = new ui::DescribedOption(strings::get("finish.dont_ask_again"), {}, card);
    suppress->setObjectName("suppressFinishPrompt");
    auto look = suppress->presentation();
    look.indicator = ui::DescribedOption::Indicator::Square;
    look.indicatorSize = QSize(metrics::chrome::checkSize, metrics::chrome::checkSize);
    look.labelPixels = metrics::chrome::labelText;
    look.minimumRowHeight = metrics::chrome::actionHeight;
    look.dividers = Qt::TopEdge;
    look.horizontalInset = metrics::chrome::inset;
    suppress->setPresentation(look);
    // Keep the checkbox above the connected confirmation footer.
    card->rows()->insertWidget(card->rows()->count() - 1, suppress);
    auto choose = [this, choice, suppress](bool finished) {
        if (finishDialog != choice
            || !hostLifecycle->resolveFinishChoice(finished, suppress->isChecked()))
            return;
        diagnostic("finish-choice",
                   { { "finished", finished }, { "suppress", suppress->isChecked() } });
        dismissFinishChoice();
        updateOrientationBlock();
        hostLifecycle->queueCheckpoint();
        refresh();
    };
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [choose] { choose(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [choose] { choose(true); });
    showFocusedDialog(finishDialog);
    updateOrientationBlock();
    showReloadStep();
}

void Reader::guardCloseTap()
{
    closeGuarded = true;
    closeGuardPressTime = lastPressTime;
    const int generation = ++closeGuardGeneration;
    kobalt::qt::later(0, bookContext.get(), [this, generation] {
        kobalt::qt::later(metrics::contents::closeGuardMilliseconds, bookContext.get(),
                          [this, generation] {
                              if (generation == closeGuardGeneration)
                                  closeGuarded = false;
                          });
    });
}

bool Reader::closeGuardElapsed() const
{
    // The timer above starts once the reader has handled the close. Source
    // timestamps tell a tap pressed later apart from one that only waited.
    // Without them, the timer alone decides. Subtraction permits clock wrap.
    if (!closeGuardPressTime || !lastPressTime)
        return false;
    const quint32 elapsed = lastPressTime - closeGuardPressTime;
    return elapsed < 0x80000000u && elapsed >= quint32(metrics::contents::closeGuardMilliseconds);
}

void Reader::askRemoveBookmark(const QString &localId)
{
    if (annotationOverlays.removeDialog || !bookmarks->available())
        return;
    const auto &list = bookmarks->bookmarks();
    int index = -1;
    for (int i = 0; i < list.size(); ++i)
        if (list[i].localId == localId) {
            index = i;
            break;
        }
    if (index < 0)
        return;
    const int number = bookmarks->bookPage(index);
    // One line of the page's first words, cut at a word. The row's excerpt
    // leaves out the chapter title, as in the list.
    BookmarkChapterTitles titles(session->chapters());
    const auto chapter = titles.title(number, list[index].chapter);
    const auto excerpt =
            elideBookmarkExcerpt(excerptAfterChapter(list[index].excerpt, chapter), 40, 80);
    const auto label = locationPageLabel(
            number, publisherPagesEnabled() ? bookmarks->printedPage(list[index]) : QString(),
            pageLabel());
    const auto detail = !label.isEmpty()
            ? strings::get(publisherPagesEnabled() && bookmarks->printedPage(list[index]).isEmpty()
                                   ? "bookmarks.remove_screen_detail"
                                   : "bookmarks.remove_detail")
                      .arg(label, excerpt)
            : excerpt;
    const bool pinned = list[index].pinned();
    auto description = strings::get(pinned ? "bookmarks.remove_pinned_description"
                                           : "bookmarks.remove_description");
    if (!list[index].name.isEmpty())
        description += "\n\n" + list[index].name;
    description += "\n\n" + detail;
    auto *choice = new ui::ChoiceModal(
            this,
            { description,
              strings::get(pinned ? "bookmarks.remove_pinned_prompt" : "bookmarks.remove_prompt"),
              {},
              "removeBookmarkPrompt" },
            { strings::get("common.cancel"), "keepBookmark" },
            { strings::get("bookmarks.remove"), "confirmRemoveBookmark" });
    annotationOverlays.removeDialog = choice;
    annotationOverlays.removeDialog->setObjectName("removeBookmark");
    auto *text = choice->descriptionLabel();
    text->setObjectName("removeBookmarkDetail");
    auto finish = [this, localId, dialog = annotationOverlays.removeDialog](bool remove) {
        if (!annotationOverlays.closeRemoval(dialog.data()))
            return;
        if (remove) {
            bookmarks->remove(localId);
            page->bookmarked = bookmarks->marked(session->page());
            if (bookmarkList.shown() && bookmarkList->bookmarksShown())
                bookmarkList->showBookmarks(bookmarkRows());
        }
        refresh();
    };
    connect(choice->secondaryButton(), &QPushButton::clicked, this, [finish] { finish(false); });
    connect(choice->primaryButton(), &QPushButton::clicked, this, [finish] { finish(true); });
    showFocusedDialog(annotationOverlays.removeDialog);
}

void Reader::openBookmarks()
{
    const bool bookmarksEnabled = features::enabled(preferences, features::Bookmarks);
    const bool annotationsEnabled = features::enabled(preferences, features::Annotations);
    const bool wordsEnabled = dictionaryWords->wordsEnabled();
    if (!bookmarksEnabled && !annotationsEnabled && !wordsEnabled)
        return;
    bookmarkList->quickAnnotations = quickAnnotations();
    bookmarkList->setFeatures(bookmarksEnabled, annotationsEnabled, wordsEnabled);
    annotationOverlays.popover.hideIfBuilt();
    if (!bookmarks->available())
        return;
    if (!bookmarks->writable()) {
        showBookmarkError();
        return;
    }
    session->cancelPendingTurn();
    if (settingsVisible() || appearanceEdit->panelOpen()) {
        appearanceEdit->request(AppearanceDestination::Bookmarks);
        if (settingsVisible())
            applySettings();
        else
            appearanceEdit->finishPreview();
        return;
    }
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    choices.hideIfBuilt();
    menu->hide();
    const int top = navigation ? navigation->statusHeight() : 0;
    bookmarkList->setGeometry(0, top, width(),
                              (navigation ? navigation->contentBottom(size()) : height()) - top);
    // Bookmarks first, unless the book has annotations and no bookmarks. With
    // only My Words shown, the list opens on its words.
    if (!bookmarksEnabled && !annotationsEnabled) {
        dictionaryWords->showWords();
        refresh();
        return;
    }
    bookmarkList->setExcerptFont(bookFace());
    if (annotationsEnabled
        && (!bookmarksEnabled
            || (bookmarks->bookmarks().isEmpty() && !highlights->highlights().isEmpty()))) {
        annotation->showList(*bookmarkList.built(), publisherPagesEnabled());
    } else {
        bookmarkList->showBookmarks(bookmarkRows());
    }
    refresh();
}

void Reader::showSettingsWriteError(WriteErrorChoice choice)
{
    if (settingsWriteErrorDialog) {
        settingsWriteErrorDialog->raise();
        return;
    }
    session->cancelPendingTurn();
    const ui::ModalContent content{ strings::get("reader.settings_write_error_description"),
                                    strings::get("reader.settings_write_error"),
                                    {} };
    const ui::ModalAction confirm{ strings::get("common.ok"), "settingsWriteErrorConfirm" };
    ui::ModalOverlay *notice;
    QPushButton *button;
    if (choice == WriteErrorChoice::ConfirmOrDiscard) {
        auto *modal = new ui::ChoiceModal(
                this, content,
                { strings::get("reader.discard_changes"), "settingsWriteErrorDiscard" }, confirm);
        connect(modal->secondaryButton(), &QPushButton::clicked, this, [this, modal] {
            if (settingsWriteErrorDialog != modal)
                return;
            BookGuard guard(this);
            modal->dismissed();
            if (guard)
                discardSettings();
        });
        notice = modal;
        button = modal->primaryButton();
    } else {
        auto *modal = new ui::NoticeModal(this, content, confirm);
        notice = modal;
        button = modal->primaryButton();
    }
    settingsWriteErrorDialog = notice;
    notice->setObjectName("settingsWriteError");
    presentNotice(notice, button, settingsWriteErrorDialog);
    showReloadStep();
}

void Reader::showBookmarkError()
{
    if (!bookmarks->error().isEmpty())
        showAnnotationError(bookmarks->error(), strings::get("bookmarks.title"), "bookmarkError");
}

void Reader::showHighlightError()
{
    showAnnotationError(strings::get("annotations.change_not_saved"),
                        strings::get("annotations.title"), "highlightError");
}

bool Reader::showNotice(const ReaderNotice &notice)
{
    if (notice.message.isEmpty() || annotationErrorDialog || closing() || lifecycleHidden
        || services.lifecycle.suspended() || !isVisible())
        return false;
    if (!notice.accepted) {
        showAnnotationError(notice.message, notice.title, notice.name);
        return true;
    }
    session->cancelPendingTurn();
    auto *choice = new ui::ChoiceModal(this, { notice.message, notice.title, {} },
                                       { strings::get("common.ok"), notice.name + "Confirm" },
                                       { notice.action, notice.name + "Action" });
    choice->setObjectName(notice.name);
    choice->descriptionLabel()->setObjectName(notice.name + "Message");
    presentChoice(choice, notice.accepted);
    return true;
}

void Reader::showUpdateOffer(const QString &version, std::function<void()> install)
{
    if (annotationErrorDialog || closing() || lifecycleHidden || services.lifecycle.suspended()
        || book->deviceTransition() || !isVisible())
        return;
    session->cancelPendingTurn();
    auto *choice = makeUpdateOffer(this, version);
    choice->setObjectName("automaticUpdateAvailable");
    presentChoice(choice, std::move(install));
}

// The primary button closes the dialog and calls `accepted`.
void Reader::presentChoice(ui::ChoiceModal *choice, std::function<void()> accepted)
{
    annotationErrorDialog = choice;
    const auto dismiss = [this, choice] {
        choice->hide();
        annotationErrorDialog.clear();
        choice->deleteLater();
        if (imageViewer.shown())
            imageInputTarget()->setFocus();
        updateOrientationBlock();
        refresh();
    };
    choice->dismissed = dismiss;
    connect(choice->secondaryButton(), &QPushButton::clicked, choice, dismiss);
    connect(choice->primaryButton(), &QPushButton::clicked, choice,
            [this, choice, dismiss, accepted] {
                if (annotationErrorDialog != choice || closing() || lifecycleHidden
                    || services.lifecycle.suspended() || book->deviceTransition()
                    || !choice->isVisible())
                    return;
                dismiss();
                accepted();
            });
    choice->show();
    choice->raise();
    choice->secondaryButton()->setFocus();
    updateOrientationBlock();
    for (auto *widget : choice->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(choice);
}

void Reader::showStartupNotice()
{
    if (showNotice(services.lifecycle.startupNotice))
        services.lifecycle.startupNotice = {};
}

// `name` names the notice; its message and button add `Message` and `Confirm`.
void Reader::showAnnotationError(const QString &message, const QString &title, const QString &name)
{
    if (annotationErrorDialog || closing() || lifecycleHidden || services.lifecycle.suspended()
        || !isVisible())
        return;
    session->cancelPendingTurn();
    auto *notice = new ui::NoticeModal(this, { message, title, {} },
                                       { strings::get("common.ok"), name + "Confirm" });
    annotationErrorDialog = notice;
    notice->setObjectName(name);
    notice->descriptionLabel()->setObjectName(name + "Message");
    presentNotice(notice, notice->primaryButton(), annotationErrorDialog);
    textRefresh(notice);
    showReloadStep();
}

QVector<kobalt::BookmarkRow> Reader::bookmarkRows() const
{
    QVector<kobalt::BookmarkRow> rows;
    const auto &list = bookmarks->bookmarks();
    const auto locations = bookmarks->locations();
    const int current = session->page();
    const bool printed = publisherPagesEnabled();
    const auto state = session->state();
    const bool pagePending =
            state.contains("book_fraction") && state.value("rough_pages").toInt() <= 0;
    rows.reserve(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const int page = locations.pages.value(i, -1);
        kobalt::BookmarkRow row{ list[i].position,
                                 list[i].chapter,
                                 list[i].excerpt,
                                 list[i].created,
                                 locations.bookPages.value(i, -1),
                                 page >= 0 && page == current };
        if (printed)
            row.printedPage = bookmarks->printedPage(list[i]);
        row.pagePending = pagePending;
        row.pinName = list[i].name;
        row.pinIcon = list[i].icon;
        row.localId = list[i].localId;
        row.noteReference = list[i].noteReference;
        rows.append(row);
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [](const kobalt::BookmarkRow &a, const kobalt::BookmarkRow &b) {
                         return (a.page < 0 ? INT_MAX : a.page) < (b.page < 0 ? INT_MAX : b.page);
                     });
    BookmarkChapterTitles titles(session->chapters());
    for (int i = rows.size() - 1; i >= 0; --i) {
        auto &row = rows[i];
        row.chapter = titles.title(row.page, row.chapter);
        row.excerpt = excerptAfterChapter(row.excerpt, row.chapter);
    }
    return rows;
}

void Reader::syncPinnedBookmarks()
{
    if (!pinnedBookmarks)
        return;
    const auto &items = bookmarks->bookmarks();
    const bool canShow = !items.isEmpty() && topControls->isVisible()
            && features::enabled(preferences, features::Bookmarks) && !session->busy()
            && !lifecycleHidden && !closing() && !services.lifecycle.suspended()
            && !annotation->mode() && !seekOpen && !appearanceEdit->panelOpen()
            && !activityController->isOpen() && !settingsVisible() && !menu->isVisible()
            && !choices.shown() && !lightPopup->isVisible() && !bookmarkList.shown()
            && !acknowledgmentsVisible() && !searchPanel.shown() && !dictionaryPanel.shown()
            && !linksActive() && !dictionaryWords->lookupPending() && !hasPositionDialog()
            && !(fieldChooser && fieldChooser->isVisible())
            && !(headerFooterView && headerFooterView->isVisible());
    QVector<int> pins;
    if (canShow) {
        for (int i = 0; i < items.size() && pins.size() < BookmarkStore::maxPins; ++i)
            if (items[i].pinned())
                pins.append(i);
    }
    if (pins.isEmpty()) {
        pinnedBookmarks->hide();
        return;
    }
    std::stable_sort(pins.begin(), pins.end(), [this](int a, int b) {
        const int aPage = bookmarks->bookPage(a), bPage = bookmarks->bookPage(b);
        return (aPage < 0 ? INT_MAX : aPage) < (bPage < 0 ? INT_MAX : bPage);
    });
    const int padding = ui::px(12), edgeGap = ui::px(20);
    const int top = topControls->geometry().bottom() + 1;
    int bottom = navigation ? navigation->navigationTop() : height();
    // A short screen, such as a phone in landscape, cannot stack every
    // shortcut at a usable size. Add columns instead of shrinking below
    // the buttons' minimum size, including with large interface text.
    int minimumSide = 0;
    for (auto *button : pinnedButtons) {
        button->ensurePolished();
        minimumSide = qMax(minimumSide, qMax(button->minimumWidth(), button->minimumHeight()));
    }
    const int cell = qMax<int>(metrics::chrome::actionHeight, minimumSide + 2 * padding);
    const int gap = ui::px(16);
    const bool stats = chapterGraph.shown();
    // Prefer the exposed paper above Stats, keeping its text at full width.
    // Short landscape screens instead leave room beside it for one column.
    const bool besideStats = stats && chapterGraph->y() - top < cell + 2 * padding;
    pinnedBookmarks->setAttribute(Qt::WA_OpaquePaintEvent, besideStats);
    if (stats && !besideStats)
        bottom = chapterGraph->y();
    const int room = qMax(1, bottom - top);
    const int capacity = qBound(1, (room - 2 * padding) / cell, BookmarkStore::maxPins);
    const int columns = besideStats ? 1 : qMax(1, (width() - 2 * edgeGap + gap) / (cell + gap));
    // Bookmarks retains any pins that do not fit at their usual button size.
    const int count = stats ? qMin(int(pins.size()), capacity * columns) : int(pins.size());
    const int used = (count + capacity - 1) / capacity;
    const int rowsPerColumn = count / used;
    const int extraRows = count % used;
    const int columnRows = rowsPerColumn + (extraRows > 0);
    const int side = qMax(1, cell - 2 * padding);
    const int trayHeight = cell * columnRows + 2 * padding;
    const int trayWidth = cell * used + gap * (used - 1);
    if (besideStats) {
        if (room < cell + 2 * padding) {
            pinnedBookmarks->hide();
            return;
        }
        const int panelWidth = qMax(1, width() - trayWidth - 2 * edgeGap);
        chapterGraph->setGeometry(0, bottom - chapterGraph->height(), panelWidth,
                                  chapterGraph->height());
    }
    if (besideStats)
        pinnedBookmarks->setGeometry(chapterGraph->geometry().right() + 1, top,
                                     width() - chapterGraph->width(), room);
    else
        pinnedBookmarks->setGeometry(width() - trayWidth - edgeGap, top + (room - trayHeight) / 2,
                                     trayWidth, trayHeight);
    const int trayLeft = besideStats ? edgeGap : 0;
    const int trayTop = (pinnedBookmarks->height() - trayHeight) / 2;
    int column = 0, row = 0;
    for (int i = 0; i < pinnedButtons.size(); ++i) {
        auto *button = pinnedButtons[i];
        if (i >= count) {
            button->hide();
            continue;
        }
        const auto &pin = items[pins[i]];
        const int rows = rowsPerColumn + (column < extraRows);
        const int columnTop = (trayHeight - (cell * rows + 2 * padding)) / 2;
        button->setGeometry(trayLeft + padding + column * (cell + gap),
                            trayTop + columnTop + padding + row * cell + (cell - side) / 2, side,
                            side);
        if (++row == rows) {
            ++column;
            row = 0;
        }
        button->setGlyph(ui::bookmarkIcon(pin.icon));
        const auto *custom = session->customPins().find(pin.icon);
        button->setGlyphMask(custom ? custom->mask : QImage());
        const auto name = pin.name.isEmpty() ? pin.chapter : pin.name;
        button->setAccessibleName(name);
        button->setToolTip(name);
        button->setProperty("bookmark_position", pin.position);
        button->setProperty("bookmark_note_reference", pin.noteReference);
        button->setEnabled(bookmarks->bookPage(pins[i]) >= 0
                           || (session->state().contains("book_fraction")
                               && session->state().value("rough_pages").toInt() <= 0));
        button->show();
    }
    pinnedBookmarks->show();
    pinnedBookmarks->update();
    pinnedBookmarks->raise();
}

// The row's caption shows the mode that Settings saves when it closes.
void Reader::showScreenRefresh()
{
    if (general && general->displayPage.hasRefresh())
        general->displayPage.setRefresh(services.display.canScheduleScreenRefresh(),
                                        refreshLabel(settingsEdit.screenRefreshMode).toUpper());
    if (general && general->nitpicksPage.hasRefreshStrength())
        general->nitpicksPage.showRefreshStrength(services.display.canUseStrongPageTurnRefresh(),
                                                  settingsEdit.refreshStrength
                                                          == PageTurnRefreshStrength::Strong);
}

void Reader::closePopup(QPointer<ui::ModalOverlay> &slot)
{
    if (!slot)
        return;
    slot->hide();
    slot->deleteLater();
    slot.clear();
}

// A titled pop-up with one row for each option, kept in `slot`. Picking a row
// calls `chosen` with its index; `chosen` saves and closes. A tap on the
// backdrop closes the pop-up. Its widgets are named `name` + "Popup",
// "Title", "Hint" and "Choices"; each option brings its own name.
void Reader::openChoicePopup(QPointer<ui::ModalOverlay> &slot, const QString &name,
                             const QString &title, const QString &hint,
                             const QVector<ChoiceOption> &options, int current,
                             std::function<void(int)> chosen, bool focus)
{
    if (slot)
        return;
    const auto sheet = ui::makeChoiceSheet(this, name, title, hint, name + "Title", name + "Hint");
    slot = sheet.overlay;
    slot->dismissed = [this, popup = &slot] { closePopup(*popup); };
    for (const auto &option : options)
        sheet.list->add(option.name, option.label, option.description)->setEnabled(option.enabled);
    if (current >= 0)
        sheet.list->setCurrent(current);
    sheet.list->chosen = std::move(chosen);
    ui::fitChoiceSheet(slot, sheet.list);
    for (auto *widget : slot->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(slot);
    slot->show();
    slot->raise();
    if (focus)
        slot->setFocus();
}

void Reader::openStatsWordScope()
{
    openChoicePopup(wordScopePopup, "statsWordScope", strings::get("stats.count_words_in_title"),
                    strings::get("stats.scope_hint"),
                    { { "statsWordMain", strings::get("stats.scope_main"),
                        strings::get("stats.scope_main_hint") },
                      { "statsWordVolume", strings::get("stats.scope_volume"),
                        strings::get("stats.scope_volume_hint") } },
                    statsUseWholeVolume() ? 1 : 0, [this](int index) {
                        auto next = preferences;
                        next["stats_word_scope"] =
                                index ? QStringLiteral("volume") : QStringLiteral("main");
                        applyPreferences(next);
                        closePopup(wordScopePopup);
                        updateGraph();
                    });
}

void Reader::openScreenRefresh()
{
    QVector<ChoiceOption> options;
    int current = -1;
    for (const auto mode : kobalt::screenRefreshModes) {
        if (mode == settingsEdit.screenRefreshMode)
            current = options.size();
        options.append({ QString("refresh_" + kobalt::screenRefreshValue(mode)), refreshLabel(mode),
                         refreshExplanation(mode) });
    }
    // The mode is saved when Settings closes. The pop-up has never taken the
    // focus.
    openChoicePopup(
            refreshPopup, "settingsScreenRefresh", strings::get("reader.refresh_the_screen"), {},
            options, current,
            [this](int index) {
                settingsEdit.screenRefreshMode = kobalt::screenRefreshModes[index];
                showScreenRefresh();
                closePopup(refreshPopup);
            },
            false);
}

void Reader::openPageTurnRefreshStrength()
{
    const QVector<ChoiceOption> options{
        { "refreshStrengthStandard", strings::get("settings.refresh_strength_standard"),
          strings::get("settings.refresh_strength_standard_description") },
        { "refreshStrengthStrong", strings::get("settings.refresh_strength_strong"),
          strings::get("settings.refresh_strength_strong_description") }
    };
    openChoicePopup(
            refreshPopup, "settingsPageTurnRefreshStrength",
            strings::get("settings.page_turn_refresh_strength"), {}, options,
            settingsEdit.refreshStrength == PageTurnRefreshStrength::Strong ? 1 : 0,
            [this](int index) {
                settingsEdit.refreshStrength = index == 1 ? PageTurnRefreshStrength::Strong
                                                          : PageTurnRefreshStrength::Standard;
                showScreenRefresh();
                closePopup(refreshPopup);
            },
            false);
}

void Reader::showSleepScreen()
{
    if (!general || !general->pageIsBuilt(SettingsPage::System))
        return;
    const auto timeout = sessionTimeoutLabel(sessionTimeout::minutes(preferences));
    const auto design = sleep::design(preferences);
    QString caption;
    if (design != sleep::Design::Stock || services.lifecycle.showStockSleepScreen)
        caption = SleepGallery::label(design).toUpper();
    general->systemPage.showSleep(timeout, caption);
}

void Reader::closeSleepScreen()
{
    closeSleepEditor();
    if (sleepGallery) {
        sleepGallery->hide();
        sleepGallery->deleteLater();
        sleepGallery.clear();
    }
    if (!sleepPopup) {
        sleepController->releaseUnusedImages();
        return;
    }
    closePopup(sleepPopup);
}

void Reader::applySleepPreferences(const QJsonObject &next)
{
    applyPreferences(next);
    showSleepScreen();
}

void Reader::openSleepScreen()
{
    if (sleepGallery || sleepPopup)
        return;
    QVector<SleepGallery::Entry> entries;
    for (const auto design : sleep::designs) {
        if (design == sleep::Design::Stock && !services.lifecycle.showStockSleepScreen)
            continue;
        entries.append(
                { design, design != sleep::Design::Overlay || sleepController->hasOverlay() });
    }
    sleepGallery = new SleepGallery(
            this, entries, sleep::design(preferences), sleepController->previewSample(sleepState()),
            page ? page->size() : size(),
            services.lifecycle.nativeSleepPreview ? services.lifecycle.nativeSleepPreview()
                                                  : sleep::NativePreview{},
            sleep::followsReading(preferences));
    sleepGallery->setGeometry(general ? general->geometry() : rect());
    sleepGallery->followOrientationChanged = [this](bool checked,
                                                    storage::RecordWriter::Done done) {
        auto next = preferences;
        next[sleep::followOrientationKey] = checked;
        applySleepPreferences(next);
        done(true);
    };
    sleepGallery->setCustom(sleep::custom(preferences));
    sleepGallery->setPlaces(sleepPlaces());
    sleepController->setGalleryWallpapers();
    sleepGallery->chosen = [this](sleep::Design design) {
        // Custom is chosen when its editor closes.
        if (design == sleep::Design::Custom) {
            openSleepEditor(design);
            return;
        }
        auto next = preferences;
        sleep::setDesign(next, design);
        next.remove("kobalt_sleep_screen");
        applySleepPreferences(next);
        sleepController->prepareCover();
        closeSleepScreen();
    };
    sleepGallery->unavailable = [this](sleep::Design design) {
        if (design == sleep::Design::Overlay)
            showSleepHelp("sleepOverlayHelp", SleepGallery::label(design),
                          strings::get("settings.sleep_overlay_description"),
                          "sleepOverlayHelpHint");
    };
    sleepGallery->closed = [this] { closeSleepScreen(); };
    sleepGallery->customize = [this](sleep::Design design) {
        if (design == sleep::Design::Night)
            editSleepGreeting();
        else
            openSleepEditor(design);
    };
    sleepController->setGalleryImages();
    for (auto *widget : sleepGallery->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(sleepGallery);
    sleepGallery->show();
    sleepGallery->raise();
    if (!sleepController->hasOverlay())
        sleepController->prepareOverlay();
    sleepController->prepareWallpapers();
}

QHash<int, sleep::Place> Reader::sleepPlaces() const
{
    QHash<int, sleep::Place> places;
    const auto own = book ? book->sleepPositions() : QJsonObject();
    for (const auto design : sleep::customStatuses)
        places.insert(int(design), sleep::place(preferences, own, design));
    return places;
}

void Reader::openSleepEditor(sleep::Design design)
{
    if (sleepEditor || !sleepGallery)
        return;
    SleepEditor::Setup setup;
    setup.arrange = design != sleep::Design::Custom;
    setup.wallpaperHelp = !services.lifecycle.sleepWallpaperDirectories.isEmpty();
    setup.custom = sleep::custom(preferences);
    setup.preset = sleepGallery->look(design);
    const auto status = sleep::statusDesign(setup.preset);
    setup.bookOnly = book && book->sleepPositions().contains(sleep::value(status));
    setup.sample = sleepController->previewSample(sleepState());
    setup.screen = sleep::followsReading(preferences) || !page
            ? (page ? page->size() : size())
            : QSize(qMin(page->width(), page->height()), qMax(page->width(), page->height()));
    setup.places = sleepPlaces();
    // Holding Custom before it was ever saved starts from the chosen design,
    // when that design is a backdrop with one status.
    if (!setup.arrange && !preferences.contains(sleep::customKey)) {
        sleep::Layer start;
        if (sleep::asLayer(sleep::design(preferences), sleep::savedTile(preferences), start))
            setup.custom.sleep = setup.custom.off = start;
    }
    auto *editor = new SleepEditor(this, setup);
    sleepEditor = editor;
    editor->setGeometry(sleepGallery->geometry());
    sleepController->setEditorImages(*editor);
    const QPointer<SleepEditor> guard(editor);
    const auto requestWallpapers = [controller = QPointer<SleepController>(sleepController.get()),
                                    guard](const QStringList &wanted, QSize bound) {
        if (controller)
            controller->requestEditorWallpapers(guard, wanted, bound);
    };
    editor->wallpaperWanted = [requestWallpapers](const QString &name, QSize bound) {
        requestWallpapers({ name }, bound);
    };
    // List the choices before the first paint. Only a visible wallpaper needs decoding.
    if (!setup.arrange)
        requestWallpapers({}, {});
    editor->help = [this] {
        showSleepHelp("sleepWallpaperHelp", strings::get("sleep.wallpaper_help_title"),
                      strings::get("sleep.wallpaper_help"));
    };
    editor->done = [this, guard] {
        if (!guard)
            return;
        auto next = preferences;
        auto global = next.value(sleep::placesKey).toObject();
        auto own = book ? book->sleepPositions() : QJsonObject();
        const auto ownBefore = own;
        const auto keep = [&](sleep::Design design, sleep::Place place, bool forBook) {
            if (forBook) {
                // A book's own place is kept even when it is the default, so
                // it still wins over a moved global one.
                own[sleep::value(design)] = sleep::value(
                        place == sleep::Place::Default ? sleep::defaultPlace(design) : place);
            } else {
                sleep::setPlace(global, design, place);
                own.remove(sleep::value(design));
            }
        };
        const auto moved = guard->moved();
        for (auto it = moved.constBegin(); it != moved.constEnd(); ++it) {
            const auto design = sleep::Design(it.key());
            const bool forBook =
                    guard->arranging() ? guard->bookOnly() : own.contains(sleep::value(design));
            keep(design, it.value(), forBook && book);
        }
        // Ticking "Only for this book" without moving keeps the current place
        // for this book; clearing it returns the book to the global place.
        if (guard->arranging() && book && !moved.contains(int(guard->arranged()))) {
            const auto design = guard->arranged();
            const auto key = sleep::value(design);
            if (!guard->bookOnly())
                own.remove(key);
            else if (!own.contains(key))
                keep(design, sleepPlaces().value(int(design)), true);
        }
        if (global.isEmpty())
            next.remove(sleep::placesKey);
        else
            next[sleep::placesKey] = global;
        const bool custom = !guard->arranging();
        if (custom) {
            sleep::setCustom(next, guard->custom());
            sleep::setDesign(next, sleep::Design::Custom);
            next.remove("kobalt_sleep_screen");
        }
        applySleepPreferences(next);
        if (book && own != ownBefore) {
            book->setSleepPositions(own);
            book->queueCheckpoint();
        }
        if (sleepEditor == guard)
            closeSleepEditor();
        if (custom) {
            // The editor already requested a missing cover. Let that request
            // finish so it updates the gallery as well as the sleep screen.
            if (sleep::uses(preferences, sleep::Mode::Overlay))
                sleepController->prepareOverlay();
            sleepController->prepareWallpapers();
            // Back to the list of lock screens, with Custom chosen.
            if (sleepGallery) {
                sleepGallery->setCustom(sleep::custom(preferences));
                sleepGallery->setCurrent(sleep::Design::Custom);
            }
        }
        if (sleepGallery)
            sleepGallery->setPlaces(sleepPlaces());
    };
    for (auto *widget : editor->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(editor);
    editor->show();
    editor->raise();
}

void Reader::closeSleepEditor()
{
    if (!sleepEditor)
        return;
    sleepEditor->hide();
    sleepEditor->deleteLater();
    sleepEditor.clear();
}

// A hidden option: long-pressing Night in the gallery sets its greeting.
void Reader::editSleepGreeting()
{
    showSleepGreeting(this, bookContext.get(), services.integrations.keyboard, greetingEditor,
                      greetingKeyboard, preferences, [this](const QJsonObject &next) {
                          applySleepPreferences(next);
                          if (sleepGallery)
                              sleepGallery->setSample(sleepController->previewSample(sleepState()));
                      });
}

void Reader::showSleepHelp(const QString &name, const QString &title, const QString &description,
                           const QString &hintName)
{
    if (sleepPopup)
        return;
    auto *notice = new ui::NoticeModal(this, { description, title, {}, name + "Title" },
                                       { strings::get("common.ok"), name + "Close" });
    sleepPopup = notice;
    notice->setObjectName(name + "Popup");
    if (!hintName.isEmpty())
        notice->descriptionLabel()->setObjectName(hintName);
    notice->setGeometry(rect());
    notice->dismissed = [this] { closePopup(sleepPopup); };
    connect(notice->primaryButton(), &QPushButton::clicked, this,
            [this] { closePopup(sleepPopup); });
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(notice);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
}

void Reader::openSessionTimeout()
{
    if (sleepPopup)
        return;
    const auto sheet = ui::makeChoiceSheet(
            this, "settingsSessionTimeout", strings::get("settings.session_timeout"),
            strings::get("settings.session_timeout_description"), "settingsSessionTimeoutTitle",
            "settingsSessionTimeoutHint");
    sleepPopup = sheet.overlay;
    sleepPopup->dismissed = [this] { closeSleepScreen(); };
    auto *choices = sheet.list;
    choices->setUniformRows(false);
    const int current = sessionTimeout::minutes(preferences);
    for (const int minutes : sessionTimeout::choices) {
        const auto hint = minutes == 0 ? strings::get("settings.session_timeout_never_description")
                                       : QString();
        auto *row = choices->add("settingsSessionTimeout_" + QString::number(minutes),
                                 sessionTimeoutLabel(minutes), hint);
        row->setChecked(minutes == current);
    }
    choices->chosen = [this](int index) {
        auto next = preferences;
        next[sessionTimeout::preferenceKey] = sessionTimeout::choices[index];
        applySleepPreferences(next);
        closeSleepScreen();
    };
    ui::fitChoiceSheet(sleepPopup, choices);
    showFocusedDialog(sleepPopup);
}

void Reader::showMenuGesture()
{
    if (!general->pageIsBuilt(SettingsPage::Nitpicks))
        return;
    const bool active = settingsEdit.limits.brightness.limits()
            || (warmthSupported && settingsEdit.limits.warmth.limits());
    general->nitpicksPage.showGesture(menuGestureLabel(settingsEdit.menuGesture), active);
}

// Settings saves the limits with its other choices when it applies them.
void Reader::openSwipeLimits()
{
    if (swipeLimitsDialog && swipeLimitsDialog->isVisible())
        return;
    // A closed dialog can still wait for its deletion.
    delete swipeLimitsDialog.data();
    auto *dialog = new SwipeLimitsDialog(this, warmthSupported);
    swipeLimitsDialog = dialog;
    // The dialog hides before it calls back. It goes after the call.
    dialog->cancelled = [dialog] { dialog->deleteLater(); };
    dialog->applied = [this, dialog](const SwipeLimitsDialog::Limits &limits) {
        dialog->deleteLater();
        settingsEdit.limits = limits;
        showMenuGesture();
    };
    dialog->prepareKeypad = [this](QWidget *keypad) { prepareNewWidgets(keypad); };
    prepareNewWidgets(dialog);
    dialog->open(settingsEdit.limits);
    overlays.raisePopups();
}

void Reader::openMenuGesture()
{
    QVector<ChoiceOption> options;
    int current = 0;
    for (const auto gesture : pageNavigation::menuGestures) {
        if (gesture == settingsEdit.menuGesture)
            current = options.size();
        const auto label = gesture == pageNavigation::MenuGesture::Tap
                ? strings::get("settings.menu_gesture_tap_default")
                : menuGestureLabel(gesture);
        options.append({ "menuGesture_" + pageNavigation::value(gesture), label, {} });
    }
    openChoicePopup(
            menuGesturePopup, "settingsMenuGesture", strings::get("settings.menu_gesture"),
            strings::get("settings.menu_gesture_hint"), options, current,
            [this](int index) {
                settingsEdit.menuGesture = pageNavigation::menuGestures[index];
                showMenuGesture();
                closePopup(menuGesturePopup);
            },
            false);
}

void Reader::openTapZones()
{
    if (tapZonesPopup)
        return;
    tapZonesPopup = new TapZonesDialog(
            this, pageNavigation::tapLayout(preferences), settingsEdit.menuGesture,
            session->state().value("page_progression_rtl").toBool(),
            [this](tapZones::Layout layout) {
                auto next = preferences;
                pageNavigation::chooseTapLayout(next, layout);
                applyPreferences(next);
                if (auto *controls = builtControls()) {
                    controls->showTapZones(preferences);
                    controls->showPageNavigation(preferences, services.hardware.pageButtons());
                }
                closePopup(tapZonesPopup);
            });
    tapZonesPopup->dismissed = [this] { closePopup(tapZonesPopup); };
    showFocusedDialog(tapZonesPopup);
}

void Reader::openControlChoice(ControlsPage::Row row, QPointer<ui::ModalOverlay> &slot)
{
    if (slot)
        return;
    slot = controlChoice(
            this, row, preferences, general->featurePreferences, services.hardware.pageButtons(),
            [this, row, popup = &slot](const QString &key, const QJsonValue &value) {
                auto next = preferences;
                next[key] = value;
                if (row == ControlsPage::Row::MenuView) {
                    next.remove("pin_stats");
                    next.remove(pageNavigation::thumbnailsKey);
                }
                applyPreferences(next);
                if (key == pageNavigation::reverseSwipesKey)
                    return;
                if (auto *controls = builtControls())
                    controls->showCaptions(preferences, services.hardware.pageButtons());
                if (row == ControlsPage::Row::LongPress)
                    page->setLongPressDuration(pageNavigation::longPressDuration(preferences));
                if (row == ControlsPage::Row::TappableLinks)
                    syncLinkDiscovery();
                if (row == ControlsPage::Row::AnnotationInteraction) {
                    if (quickAnnotations() && annotation->mode())
                        leaveAnnotations(false);
                    syncReadingControls();
                }
                closePopup(*popup);
            });
    slot->dismissed = [this, popup = &slot] { closePopup(*popup); };
    showFocusedDialog(slot);
}
} // namespace kobalt::reader
