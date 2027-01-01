#pragma once

#include "associations.h"
#include "app/reader/settings/settings_rows.h"
#include "support/strings.h"
#include "ui/style/widget_theme.h"
#include "ui/controls/options/described_option.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"

namespace kobalt::pocketbook {
class Integration final : public ui::ModalOverlay
{
public:
    Integration(QWidget *parent, const QWidget *library, IntegrationChoices initial)
        : ModalOverlay(parent)
    {
        setObjectName("pocketbookIntegrationPopup");
        ui::WidgetTheme::setDark(this, ui::darkTheme(library));
        setProperty("kobalt_palette", ui::interfacePalette(library));
        setProperty(ui::softerDividersProperty, ui::softerDividers(library));
        setPalette(library->palette());
        setDimmed(true);
        setStandardModal(true);
        auto *panel = card();
        ui::styleRoot(panel, ui::looks::popup());
        auto heading = panel->heading(strings::get("pocketbook.integration"),
                                      strings::get("pocketbook.integration_intro"));
        hint = heading.description;
        automatic = reader::settingsRows::settingsOption(
                panel, "pocketbookDefaultReader", strings::get("pocketbook.default_reader"),
                strings::get("pocketbook.default_reader_description"));
        showLibrary = reader::settingsRows::settingsOption(
                panel, "pocketbookShowLibrary", strings::get("settings.show_kobalt_library"),
                strings::get("pocketbook.show_kobalt_library_description"));
        automatic->setChecked(initial.automatic);
        showLibrary->setChecked(initial.showLibrary);
        for (auto *option : { automatic, showLibrary }) {
            auto look = option->presentation();
            look.wrapLabel = true;
            look.balanceDescription = true;
            option->setPresentation(look);
            option->setFocusPolicy(Qt::StrongFocus);
            panel->rows()->addWidget(option);
        }
        auto *change = panel->message({}, "pocketbookChangeIntegrationHint");
        change->setContentsMargins(ui::metrics::chrome::inset, ui::metrics::notice::cardGap,
                                   ui::metrics::chrome::inset, ui::metrics::notice::cardGap);
        ui::setTreeLook(change, ui::looks::font(ui::metrics::chrome::descriptionText));
        auto *cancel = ui::makeModalButton(
                panel, { strings::get("common.cancel"), "pocketbookCancel" }, false);
        apply = ui::makeModalButton(
                panel, { strings::get("pocketbook.continue"), "pocketbookApply" }, true);
        panel->adaptiveActions({ cancel, apply });
        const auto updateActions = [this, change] {
            const bool browse = showLibrary->isChecked();
            change->setText(strings::get(browse ? "pocketbook.change_library"
                                                : "pocketbook.change_default"));
            apply->setText(strings::get(browse ? "pocketbook.continue" : "pocketbook.finish"));
            fitCard();
        };
        connect(showLibrary, &QCheckBox::toggled, this, updateActions);
        connect(cancel, &QPushButton::clicked, this, [this] {
            if (dismissed)
                dismissed();
        });
        updateActions();
    }

    void showWriteError(const char *key)
    {
        hint->setText(strings::get(key));
        fitCard();
    }

    IntegrationChoices choices() const
    {
        return { automatic->isChecked(), showLibrary->isChecked() };
    }

    ui::ActionButton *apply;

private:
    ui::DescribedOption *automatic, *showLibrary;
    QLabel *hint;
};
} // namespace kobalt::pocketbook
