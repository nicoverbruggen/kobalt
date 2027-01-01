#include "defaults_page.h"
#include "app/reader/settings/settings_rows.h"
#include "assets/font_catalog.h"
#include "model/appearance.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/rows/row_layout.h"
#include <QVBoxLayout>

namespace kobalt::reader {
void DefaultsPage::build(QWidget *content, const std::function<void(Restore)> &askRestore)
{
    using settingsRows::section;
    using ui::listAction;
    const auto requestFont = [this](const char *key) {
        return [this, key] {
            if (actions.fontRequested)
                actions.fontRequested(key);
        };
    };
    content->setObjectName("settingsDefaultsOptions");
    auto *rows = new QVBoxLayout(content);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    section(content, rows, "settingsDefaultsNewBooksHeading",
            strings::get("settings.section_new_books"));
    textForNewBooksButton = listAction(content, rows, "settingsTextForNewBooks",
                                       strings::get("settings.text_for_new_books"), [this] {
                                           if (actions.newBookTextRequested)
                                               actions.newBookTextRequested();
                                       });
    section(content, rows, "settingsDefaultsGlobalFontHeading",
            strings::get("settings.section_default_global_font"));
    defaultFontButton =
            listAction(content, nullptr, "settingsDefaultFont", strings::get("reader.default_font"),
                       requestFont("default_font_face"));
    rows->addWidget(defaultFontButton);
    // Fallback fonts are global font defaults too, so they sit with the
    // default font rather than with the typography settings.
    section(content, rows, "settingsDefaultsFontsFamiliesHeading",
            strings::get("settings.font_families"));
    serifFontButton =
            listAction(content, rows, "settingsSerifFont", strings::get("settings.serif_font"),
                       requestFont(appearance::fallbackFontKeys[0]));
    sansFontButton =
            listAction(content, rows, "settingsSansFont", strings::get("settings.sans_font"),
                       requestFont(appearance::fallbackFontKeys[1]));
    monoFontButton =
            listAction(content, rows, "settingsMonoFont", strings::get("settings.mono_font"),
                       requestFont(appearance::fallbackFontKeys[2]));
    section(content, rows, "settingsDefaultsRestoreHeading",
            strings::get("reader.restore_defaults"));
    const auto restoreRow = [&](Restore which, const char *name, const QString &label) {
        auto *row = ui::horizontalRow();
        rows->addLayout(row);
        row->addStretch(0);
        auto *button =
                listAction(content, row, name, label, [askRestore, which] { askRestore(which); });
        button->setCaption(strings::get("settings.asks_first"));
        row->addStretch(0);
        row->setStretch(1, 1);
        return button;
    };
    resetBook = restoreRow(Restore::Book, "settingsRestoreBookDefaults",
                           strings::get("reader.restore_book_defaults"));
    resetDefaults = restoreRow(Restore::Appearance, "settingsRestoreDefaults",
                               strings::get("reader.restore_appearance_defaults"));
    resetPresets = restoreRow(Restore::Presets, "settingsRestorePresets",
                              strings::get("text_presets.restore"));
    rows->addStretch(1);
}

void DefaultsPage::bind(const Actions &bindings)
{
    actions = bindings;
    resetBook->setEnabled(!bindings.library);
    if (bindings.library)
        resetBook->setCaption({});
}

void DefaultsPage::setNewBookText(const QString &caption)
{
    textForNewBooksButton->setCaption(caption);
}

void DefaultsPage::showFonts(
        const QString &face, const QJsonObject &families, const QStringList &defaults,
        const std::function<void(ui::CaptionButton *, const QString &)> &sample)
{
    sample(defaultFontButton, face);
    defaultFontButton->setCaption(
            (face.isEmpty() ? strings::get("reader.publisher_fonts") : fontDisplayName(face))
                    .toUpper());
    int index = 0;
    for (auto *button : { serifFontButton, sansFontButton, monoFontButton }) {
        const auto family = families.value(appearance::fallbackFontKeys[index]).toString();
        button->setCaption((family.isEmpty() ? strings::get("settings.font_default_value")
                                                       .arg(fontDisplayName(defaults[index]))
                                             : fontDisplayName(family))
                                   .toUpper());
        sample(button, family.isEmpty() ? defaults[index] : family);
        ++index;
    }
}

void DefaultsPage::resetRestoreButtons()
{
    resetDefaults->setText(strings::get("reader.restore_appearance_defaults"));
    resetDefaults->setEnabled(true);
    resetPresets->setText(strings::get("text_presets.restore"));
    resetPresets->setEnabled(true);
    resetBook->setText(strings::get("reader.restore_book_defaults"));
    resetBook->setEnabled(true);
}

void DefaultsPage::focusRestore(Restore which)
{
    switch (which) {
    case Restore::Book:
        resetBook->setFocus();
        break;
    case Restore::Appearance:
        resetDefaults->setFocus();
        break;
    case Restore::Presets:
        resetPresets->setFocus();
        break;
    }
}

bool DefaultsPage::confirmRestore(Restore which)
{
    if (!actions.restoreConfirmed)
        return false;
    actions.restoreConfirmed(which);
    switch (which) {
    case Restore::Book:
        resetBook->setText(strings::get("reader.book_defaults_selected"));
        resetBook->setEnabled(false);
        break;
    case Restore::Appearance:
        resetDefaults->setText(strings::get("reader.defaults_selected"));
        resetDefaults->setEnabled(false);
        // Appearance replaces any pending book reset, so the reader can choose it again.
        if (!actions.library) {
            resetBook->setText(strings::get("reader.restore_book_defaults"));
            resetBook->setEnabled(true);
        }
        break;
    case Restore::Presets:
        resetPresets->setText(strings::get("text_presets.restore_selected"));
        resetPresets->setEnabled(false);
        break;
    }
    return true;
}
} // namespace kobalt::reader
