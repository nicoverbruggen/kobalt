#include "ui/controls/options/described_option.h"
#include "display_page.h"
#include "app/reader/settings/settings_rows.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/panel_timing.h"
#include <QVBoxLayout>

namespace kobalt::reader {
using settingsRows::section;
using settingsRows::settingsOption;
using ui::listAction;

void DisplayPage::setAnimationSupport(PageAnimationSupport support)
{
    const bool available = pageAnimationsAvailable(support);
    animationOption->setDescription(
            strings::get(!available ? "settings.unsupported_description"
                                 : support == PageAnimationSupport::Supported
                                 ? "settings.animations_description"
                                 : "settings.animations_uncertain_description"));
    animationOption->setEnabled(available);
}

void DisplayPage::build(QWidget *displayPage, PageAnimationSupport animationSupport,
                        bool screenRefreshSupported, bool readingTimeoutSupported)
{
    displayPage->setObjectName("settingsDisplayOptions");
    auto *generalOptions = new QVBoxLayout(displayPage);
    generalOptions->setContentsMargins(0, 0, 0, 0);
    generalOptions->setSpacing(0);
    animationOption = settingsOption(displayPage, "settingsPageAnimations",
                                     strings::get("reader.enable_page_animations"), {});
    animationOption->setLeadingIcon(ui::ControlIcon::Note);
    setAnimationSupport(animationSupport);
    section(displayPage, generalOptions, "settingsDisplayModesHeading",
            strings::get("settings.section_modes"));
    auto *cells = new ModeRow(displayPage);
    cells->setObjectName("settingsModes");
    generalOptions->addWidget(cells);
    modes = std::make_unique<ModeOptions>(cells);
    // Each mode is a cell and a Settings row with the same name, subtitle and
    // icon. fitContent() shows one of them for the page's width.
    const auto addMode = [this, cells, displayPage,
                          generalOptions](const char *name, const QString &label,
                                          const QString &subtitle, ui::ControlIcon icon) {
        auto *row = settingsOption(displayPage, QString(), label, subtitle);
        row->setLeadingIcon(icon);
        generalOptions->addWidget(row);
        modes->add(name, new ModeCell(label, subtitle, icon, cells), row);
        return modes->shown(row);
    };
    zenModeOption = addMode("settingsZenMode", strings::get("settings.zen_mode"),
                            strings::get("settings.zen_mode_subtitle"), ui::ControlIcon::Lotus);
    darkOption = addMode("settingsDarkMode", strings::get("settings.dark_mode"),
                         strings::get("settings.dark_mode_subtitle"), ui::ControlIcon::Moon);
    bionicOption =
            addMode("settingsBionicReading", strings::get("reader.bold_reading"),
                    strings::get("settings.bold_mode_subtitle"), ui::ControlIcon::BoldSquare);
    section(displayPage, generalOptions, "settingsDisplayInterfaceHeading",
            strings::get("settings.section_user_interface"));
    textSizeButton = listAction(displayPage, generalOptions, "settingsTextSize",
                                strings::get("settings.text_size_title"), [] { });
    textSizeButton->setIconVisible(true);
    ui::buttonIcon(textSizeButton, ui::ControlIcon::Typography);
    if (readingTimeoutSupported) {
        readingTimeoutButton = listAction(displayPage, generalOptions, "settingsReadingTimeout",
                                          strings::get("settings.reading_timeout"), [] { });
        readingTimeoutButton->setIconVisible(true);
        ui::buttonIcon(readingTimeoutButton, ui::ControlIcon::ClockCountdown);
    }
    section(displayPage, generalOptions, "settingsDisplayLayoutHeading",
            strings::get("reader.page_layout"));
    columnsButton = listAction(displayPage, generalOptions, "settingsColumnsSettings",
                               strings::get("settings.landscape_column_layout"), [] { });
    columnsButton->setIconVisible(true);
    ui::buttonIcon(columnsButton, ui::ControlIcon::TwoColumns);
    section(displayPage, generalOptions, "settingsDisplayScreenHeading",
            strings::get("settings.section_screen"));
    if (screenRefreshSupported) {
        refreshButton = listAction(displayPage, generalOptions, "settingsScreenRefresh",
                                   strings::get("reader.refresh_the_screen"), [] { });
        refreshButton->setIconVisible(true);
        ui::buttonIcon(refreshButton, ui::ControlIcon::Refresh);
    }
    generalOptions->addWidget(animationOption);
    generalOptions->addStretch(1);
}

void DisplayPage::bind(QObject *context, Checks checks, Actions actions)
{
    detach();
    checks.dark.bind(modes->shown(darkOption));
    checks.animations.bind(animationOption);
    checks.zen.bind(modes->shown(zenModeOption));
    checks.bold.bind(modes->shown(bionicOption));
    boundChecks = { &checks.dark, &checks.animations, &checks.zen, &checks.bold };
    modes->switched = [this, checks] {
        for (auto *check : { &checks.zen, &checks.dark, &checks.bold }) {
            auto *shown = modes->shown(check->widget);
            check->unbind();
            check->bind(shown);
        }
    };
    const auto request = [this, context](QPushButton *button, const std::function<void()> &call) {
        if (button && call)
            connections.append(QObject::connect(button, &QPushButton::clicked, context, call));
    };
    request(textSizeButton, actions.textSizeRequested);
    request(readingTimeoutButton, actions.readingTimeoutRequested);
    request(refreshButton, actions.refreshRequested);
    request(columnsButton, actions.columnsRequested);

    // Paint the changed check before inverting the screen or laying out the
    // book. The queued action belongs to the reader even if the page rebuilds.
    const auto mode = [this, context](QCheckBox *option, const std::function<void(bool)> &apply) {
        if (!apply)
            return;
        for (auto *shape : modes->shapes(option))
            connections.append(QObject::connect(
                    shape, &QCheckBox::clicked, context, [context, shape, apply](bool enabled) {
                        ui::repaintThen(context, { shape }, [apply, enabled] { apply(enabled); });
                    }));
    };
    mode(darkOption, actions.darkChanged);
    mode(bionicOption, actions.boldChanged);
}

void DisplayPage::detach()
{
    for (const auto &connection : connections)
        QObject::disconnect(connection);
    connections.clear();
    if (modes)
        modes->switched = {};
    for (auto *check : boundChecks)
        check->unbind();
    boundChecks.clear();
}

void DisplayPage::fitWidth(int width)
{
    if (modes)
        modes->fitWidth(width);
}

void DisplayPage::leaveZen()
{
    if (zenModeOption)
        modes->shown(zenModeOption)->setChecked(false);
}

void DisplayPage::setDarkEnabled(bool enabled)
{
    if (!boundChecks.isEmpty())
        modes->shown(darkOption)->setEnabled(enabled);
}

void DisplayPage::setColumns(bool landscape)
{
    columnsButton->setCaption(
            strings::get(landscape ? "settings.two_in_landscape" : "settings.single_column")
                    .toUpper());
}

void DisplayPage::setRefresh(bool visible, const QString &caption)
{
    if (!refreshButton)
        return;
    refreshButton->setVisible(visible);
    refreshButton->setCaption(caption);
}

QString DisplayPage::readingTimeoutLabel(int minutes)
{
    return minutes ? strings::get("settings.reading_timeout_minutes").arg(minutes)
                   : strings::get("settings.reading_timeout_system");
}

void DisplayPage::setReadingTimeout(int minutes)
{
    if (readingTimeoutButton)
        readingTimeoutButton->setCaption(readingTimeoutLabel(minutes).toUpper());
}

void DisplayPage::setTextSizeCaption(const QString &caption)
{
    if (textSizeButton)
        textSizeButton->setCaption(caption);
}

QWidget *DisplayPage::textSizeAnchor() const
{
    return textSizeButton;
}
} // namespace kobalt::reader
