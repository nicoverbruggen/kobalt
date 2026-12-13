#include "app/reader/settings/controls/button_diagram.h"
#include "ui/controls/buttons/button.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/buttons/caption_button.h"
#include "settings_panel.h"
#include "support/strings.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QScreen>
#include <QPainter>
#include <memory>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

void SettingsPanel::showButtonControls(const pageButtons::Buttons &buttons,
                                       const QJsonObject &current,
                                       std::function<void(QJsonObject)> chosen)
{
    if (sheet || buttons.isEmpty())
        return;
    const bool volume = buttons.first().id.startsWith("volume_");
    const int cardWidth = qMin<int>(
            ui::px(1064), parentWidget()->width() - 2 * ui::metrics::notice::sideClearance);
    sheet = new ui::ModalOverlay(parentWidget());
    sheet->setObjectName("settingsButtonControlsPopup");
    sheet->setDimmed(true);
    sheet->setGeometry(parentWidget()->rect());
    sheet->dismissed = [this] { dismissSheet(); };
    auto *card = sheet->card();
    auto *rows = card->rows();
    rows->setContentsMargins(ui::metrics::control::border, ui::metrics::notice::cardMargins.top(),
                             ui::metrics::control::border, ui::metrics::control::border);
    rows->setSpacing(0);
    card->heading(strings::get(volume ? "buttons.volume_title" : "buttons.title"),
                  strings::get(volume ? "buttons.volume_description" : "buttons.description"));
    auto draft =
            std::make_shared<QJsonObject>(current.value(pageButtons::preferenceKey).toObject());
    QVector<ui::CaptionButton *> controls;
    QVector<ui::InterfaceLabel *> previewValues;

    auto *overview = new QWidget(card);
    auto *overviewRows = new QVBoxLayout(overview);
    overviewRows->setContentsMargins(0, 0, 0, 0);
    overviewRows->setSpacing(0);
    auto *preview = new QWidget(overview);
    auto *previewRows = new QHBoxLayout(preview);
    previewRows->setContentsMargins(chrome::inset, ui::px(12), chrome::inset, ui::px(20));
    previewRows->setSpacing(0);
    auto *drawing = new QWidget(preview);
    const int drawingWidth = qMin<int>(ui::px(760), cardWidth - 2 * chrome::inset);
    drawing->setFixedWidth(drawingWidth);
    auto *drawingRows = new QHBoxLayout(drawing);
    drawingRows->setContentsMargins(0, 0, 0, 0);
    drawingRows->setSpacing(chrome::inset);
    auto *labels = new QWidget(drawing);
    auto *labelRows = new QVBoxLayout(labels);
    labelRows->setContentsMargins(0, 0, 0, 0);
    labelRows->setSpacing(ui::px(20));
    labelRows->addStretch();
    for (const auto &button : buttons) {
        auto *callout = new QWidget(labels);
        ui::setLook(callout, ui::Look().edged(QMargins(1, 0, 0, 0), ui::Tone::Divider));
        auto *calloutRows = new QVBoxLayout(callout);
        calloutRows->setContentsMargins(ui::px(24), 0, 0, 0);
        calloutRows->setSpacing(ui::px(6));
        auto *name =
                new ui::InterfaceLabel(strings::get(button.labelKey.toUtf8().constData()), callout);
        name->setWordWrap(true);
        ui::setTreeLook(name, ui::looks::font(chrome::descriptionText));
        auto *value = new ui::InterfaceLabel(callout);
        value->setObjectName("buttonPreview_" + button.id);
        value->setWordWrap(true);
        ui::setTreeLook(value, ui::looks::font(chrome::labelText));
        QJsonObject prefs;
        prefs[pageButtons::preferenceKey] = *draft;
        value->setText(controlLabels::actionLabel(
                pageButtons::direction(prefs, button.id, button.defaultDirection)));
        calloutRows->addWidget(name);
        calloutRows->addWidget(value);
        labelRows->addWidget(callout);
        previewValues.append(value);
    }
    labelRows->addStretch();
    overviewRows->addWidget(preview);
    if (volume) {
        auto *note = card->message(strings::get("buttons.volume_note"));
        note->setContentsMargins(chrome::inset, 0, chrome::inset, chrome::inset);
        ui::setTreeLook(note, ui::looks::font(chrome::descriptionText));
        rows->removeWidget(note);
        overviewRows->addWidget(note);
    }
    rows->addWidget(overview);
    // Each button is its own card row, so a screen too short for all of them
    // can page between them. Where they fit, they stay on one page.
    for (int i = 0; i < buttons.size(); ++i) {
        const auto &button = buttons[i];
        auto *row = ui::makeCaptionButton(
                card, nullptr, ("buttonAction_" + button.id).toUtf8().constData(),
                strings::get(button.labelKey.toUtf8().constData()), [] { });
        auto rowLook = ui::looks::font(chrome::labelText)
                               .fixedHeight(chrome::listActionHeight)
                               .unedged()
                               .leftAligned()
                               .padded(0, chrome::inset)
                               .filled(ui::Tone::Paper)
                               .inked(ui::Tone::Ink);
        rowLook.pressed.fill = ui::Tone::Pressed;
        ui::setLook(row, rowLook);
        // The card adds the top rule where a row follows other content.
        row->setRule(Qt::BottomEdge);
        row->setFixedHeight(chrome::listActionHeight);
        row->setCaption(previewValues[i]->text().toUpper());
        row->setProperty("keepWithNext", i + 1 < buttons.size());
        rows->addWidget(row);
        controls.append(row);
    }
    auto choose = [this, buttons, draft, controls, previewValues](int index) {
        const int pickerWidth =
                qMin<int>(ui::metrics::notice::cardWidth,
                          parentWidget()->width() - 2 * ui::metrics::notice::sideClearance);
        auto *overlay = new ui::ModalOverlay(sheet);
        overlay->setObjectName("buttonActionPopup");
        overlay->setDimmed(true);
        overlay->setGeometry(sheet->rect());
        overlay->dismissed = [this, overlay] {
            overlay->hide();
            overlay->deleteLater();
            if (sheet)
                sheet->card()->show();
        };
        auto *picker = overlay->card();
        picker->rows()->setContentsMargins(
                ui::metrics::control::border, ui::metrics::notice::cardMargins.top(),
                ui::metrics::control::border, ui::metrics::control::border);
        picker->rows()->setSpacing(0);
        picker->heading(strings::get(buttons[index].labelKey.toUtf8().constData()),
                        strings::get("buttons.while_reading"));
        auto *choices = new ui::RadioList(picker);
        choices->setObjectName("buttonActionChoices");
        choices->setMinimumRowHeight(ui::metrics::list::oneLine);
        choices->setUniformRows(false);
        const QVector<int> directions{ -1, 1, 0 };
        QJsonObject prefs;
        prefs[pageButtons::preferenceKey] = *draft;
        for (int direction : directions) {
            choices->add("buttonChoose_" + pageButtons::action(direction),
                         controlLabels::actionLabel(direction),
                         direction == 0 ? strings::get("buttons.none_description") : QString{});
            if (pageButtons::direction(prefs, buttons[index].id, buttons[index].defaultDirection)
                == direction)
                choices->setCurrent(choices->options().size() - 1);
        }
        choices->chosen = [overlay, draft, buttons, controls, previewValues, directions,
                           index](int selected) {
            const int direction = directions[selected];
            (*draft)[buttons[index].id] = pageButtons::action(direction);
            previewValues[index]->setText(controlLabels::actionLabel(direction));
            controls[index]->setCaption(controlLabels::actionLabel(direction).toUpper());
            overlay->dismissed();
        };
        picker->rows()->addWidget(choices);
        choices->setFixedHeight(
                choices->heightForWidth(pickerWidth - 2 * ui::metrics::control::border));
        picker->fitToWidth(pickerWidth);
        overlay->centerCard();
        // The chooser owns paging while open, including when it has no pager.
        sheet->card()->hide();
        overlay->show();
        overlay->raise();
        overlay->setFocus();
        // The chooser is a child of the sheet; report the sheet again so the
        // chooser gets the same refresh.
        if (sheetShown)
            sheetShown(sheet);
    };
    for (int i = 0; i < controls.size(); ++i)
        connect(controls[i], &QPushButton::clicked, card, [choose, i] { choose(i); });
    const int diagramWidth =
            qMin<int>(ui::px(260), qMin(drawingWidth * 2 / 5, parentWidget()->height() / 5));
    const bool landscape = !volume && parentWidget()->width() > parentWidget()->height();
    const auto *screen = QGuiApplication::primaryScreen();
    const auto orientation = screen ? screen->orientation() : Qt::PrimaryOrientation;
    const int turns = landscape ? (orientation == Qt::InvertedLandscapeOrientation ? -1 : 1)
            : !volume && orientation == Qt::InvertedPortraitOrientation ? 2
                                                                        : 0;
    auto *diagram = new ButtonDiagram(drawing, buttons, diagramWidth, turns, choose);
    drawingRows->addWidget(diagram);
    drawingRows->addWidget(labels, 1);
    previewRows->addStretch();
    previewRows->addWidget(drawing);
    previewRows->addStretch();
    auto *note = card->message(strings::get("buttons.navigation_hint"));
    const int notePadding =
            parentWidget()->height() >= ui::px(900) ? int(chrome::inset) : ui::px(12);
    note->setContentsMargins(chrome::inset, notePadding, chrome::inset, notePadding);
    if (volume) {
        ui::setTreeLook(note, ui::looks::font(chrome::descriptionText));
    } else {
        ui::setTreeLook(note, ui::looks::font(chrome::descriptionText).slanted());
        auto *invert = checklistOption(card, "invertLandscapeButtons",
                                       strings::get("buttons.invert_landscape"),
                                       strings::get("buttons.invert_landscape_hint"), false);
        invert->setChecked(draft->value(pageButtons::invertLandscapeKey).toBool());
        if (landscape && buttons.size() == 2) {
            if (invert->isChecked())
                diagram->swapKeyPositions();
            connect(invert, &QCheckBox::toggled, diagram, &ButtonDiagram::swapKeyPositions);
        }
        connect(invert, &QCheckBox::toggled, card, [draft](bool checked) {
            if (checked)
                draft->insert(pageButtons::invertLandscapeKey, true);
            else
                draft->remove(pageButtons::invertLandscapeKey);
        });
        rows->addWidget(invert);
    }
    auto *cancel = ui::makeModalButton(
            card, { strings::get("common.cancel"), "settingsButtonControlsCancel" }, false);
    auto *done = ui::makeModalButton(
            card, { strings::get("common.done"), "settingsButtonControlsDone" }, true);
    card->adaptiveActions({ cancel, done });
    connect(cancel, &QPushButton::clicked, this, [this] { dismissSheet(); });
    connect(done, &QPushButton::clicked, this, [this, draft, chosen] {
        const auto value = *draft;
        dismissSheet();
        chosen(value);
    });
    card->fitToWidth(cardWidth);
    sheet->centerCard();
    presentSheet();
}
} // namespace kobalt::reader
