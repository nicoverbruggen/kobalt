#pragma once

#include "support/strings.h"
#include "ui/style/widget_theme.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"

namespace kobalt::pocketbook {
class Integration final : public ui::ModalOverlay
{
public:
    Integration(QWidget *parent, const QWidget *library, bool automatic, bool standalone)
        : ModalOverlay(parent)
    {
        setObjectName("pocketbookIntegrationPopup");
        ui::WidgetTheme::setDark(this, ui::darkTheme(library));
        setProperty("kobalt_palette", ui::interfacePalette(library));
        setProperty(ui::softerDividersProperty, ui::softerDividers(library));
        setPalette(library->palette());
        setDimmed(true);
        auto *panel = card();
        ui::styleRoot(panel, ui::looks::popup());
        auto heading = panel->heading(strings::get("pocketbook.integration"),
                                      strings::get("pocketbook.integration_intro"));
        hint = heading.description;
        choices = new ui::RadioList(panel);
        choices->setUniformRows(false);
        choices->setMinimumRowHeight(ui::metrics::chrome::listActionHeight);
        choices->add("pocketbookDefaultReader", strings::get("pocketbook.default_reader"),
                     strings::get("pocketbook.integration_default"));
        standaloneChoice =
                choices->add("pocketbookStandalone", strings::get("pocketbook.standalone"),
                             strings::get("pocketbook.integration_standalone"));
        for (auto *option : choices->options()) {
            auto look = option->presentation();
            look.wrapLabel = true;
            option->setPresentation(look);
            option->setFocusPolicy(Qt::StrongFocus);
        }
        const int initialChoice = standalone ? 1 : automatic ? 0 : -1;
        choices->setCurrent(initialChoice);
        panel->rows()->addWidget(choices);
        auto *changeMode = panel->message({}, "pocketbookChangeModeHint");
        changeMode->setContentsMargins(ui::metrics::chrome::inset, ui::metrics::notice::cardGap,
                                       ui::metrics::chrome::inset, ui::metrics::notice::cardGap);
        ui::setTreeLook(changeMode, ui::looks::font(ui::metrics::chrome::descriptionText));
        auto *cancel = ui::makeModalButton(
                panel, { strings::get("common.cancel"), "pocketbookCancel" }, false);
        apply = ui::makeModalButton(
                panel, { strings::get("pocketbook.continue"), "pocketbookApply" }, true);
        panel->adaptiveActions({ cancel, apply });
        choices->chosen = [this, changeMode](int index) {
            changeMode->setVisible(index >= 0);
            if (index >= 0)
                changeMode->setText(strings::get(index == 0 ? "pocketbook.change_default"
                                                            : "pocketbook.change_standalone"));
            apply->setText(strings::get(index == 0 ? "pocketbook.finish" : "pocketbook.continue"));
            apply->setEnabled(index >= 0);
            ui::fitChoiceSheet(this, choices);
        };
        connect(cancel, &QPushButton::clicked, this, [this] {
            if (dismissed)
                dismissed();
        });
        choices->chosen(initialChoice);
    }

    void showWriteError(const char *key)
    {
        hint->setText(strings::get(key));
        ui::fitChoiceSheet(this, choices);
    }

    ui::DescribedOption *standaloneChoice;
    ui::ActionButton *apply;

private:
    ui::RadioList *choices;
    QLabel *hint;
};
} // namespace kobalt::pocketbook
