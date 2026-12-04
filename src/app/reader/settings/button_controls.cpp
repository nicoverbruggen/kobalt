#include "settings_panel.h"
#include "support/strings.h"
#include "ui/controls/options.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
#include "ui/style/metrics.h"
#include "ui/style/styles.h"
#include "ui/style/theme.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QScreen>
#include <QPainter>
#include <memory>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
QString actionLabel(int direction)
{
    return strings::get(direction < 0           ? "buttons.previous"
                                : direction > 0 ? "buttons.next"
                                                : "buttons.none");
}

class DiagramButton final : public ui::Button
{
public:
    using ui::Button::Button;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto &colors = ui::themeColors(this);
        painter.setPen(QPen(colors.ink, ui::px(2)));
        painter.setBrush(isDown() ? colors.pressedPaper : colors.paper);
        const auto radius = qMin(width(), height()) / 3.;
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), radius, radius);
        if (!text().isEmpty()) {
            auto marker = font();
            marker.setPixelSize(qRound(qMin(width(), height()) * .85));
            painter.setFont(marker);
            painter.drawText(rect(), Qt::AlignCenter, text());
        }
    }
};

// Draw shapes only. Labels and hit targets use the shared controls.
class ButtonDiagram final : public QWidget
{
public:
    ButtonDiagram(QWidget *parent, const pageButtons::Buttons &buttons, int width, int turns,
                  std::function<void(int)> choose)
        : QWidget(parent),
          volume(buttons.first().id.startsWith("volume_")),
          bottom(buttons.first().id == "page_left")
    {
        const QRectF outline(0, 0, 260, 350);
        QTransform rotation;
        rotation.rotate(turns * 90);
        const auto bounds = rotation.mapRect(outline);
        const qreal scale = width / 260.;
        transform.scale(scale, scale);
        transform.translate(-bounds.x(), -bounds.y());
        transform.rotate(turns * 90);
        setFixedSize((bounds.size() * scale).toSize());
        for (int i = 0; i < buttons.size(); ++i) {
            auto *button = new DiagramButton(this);
            button->setObjectName("buttonDiagram_" + buttons[i].id);
            button->setAccessibleName(strings::get(buttons[i].labelKey.toUtf8().constData()));
            const int position = volume ? int(buttons[i].key == Qt::Key_VolumeDown)
                                        : int(buttons[i].key == Qt::Key_F24);
            if (!volume)
                button->setText(QString::number(i + 1));
            const QRectF key = bottom ? QRectF(62 + position * 78, 291, 54, 30)
                                      : QRectF(volume ? 211 : 201, 100 + position * 82,
                                               volume ? 10 : 24, volume ? 52 : 64);
            button->setGeometry(transform.mapRect(key).toRect());
            keys.append(button);
            ui::readerStyle(button,
                            "min-width:0;min-height:0;padding:0;border:0;background:transparent;");
            connect(button, &QPushButton::clicked, this, [choose, i] { choose(i); });
        }
    }

    void swapKeyPositions()
    {
        const auto first = keys[0]->geometry();
        keys[0]->setGeometry(keys[1]->geometry());
        keys[1]->setGeometry(first);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setTransform(transform);
        const auto &colors = ui::themeColors(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(colors.ink, 2));
        p.setBrush(colors.paper);
        if (volume) {
            p.drawRoundedRect(QRect(42, 8, 172, 330), 24, 24);
            p.setPen(QPen(colors.ink, 1));
            p.drawRoundedRect(QRect(54, 26, 148, 285), 10, 10);
            p.setBrush(colors.ink);
            p.drawEllipse(QPointF(128, 17), 3, 3);
            p.drawLine(110, 325, 146, 325);
        } else {
            p.drawRoundedRect(QRect(12, 8, 224, 330), 16, 16);
            p.setPen(QPen(colors.ink, 1));
            p.drawRect(bottom ? QRect(29, 25, 190, 248) : QRect(29, 25, 158, 296));
        }
        if (!volume) {
            // The page text stays upright when the reader rotates.
            const auto screen =
                    transform.mapRect(bottom ? QRectF(29, 25, 190, 248) : QRectF(29, 25, 158, 296));
            p.resetTransform();
            p.translate(screen.center());
            p.scale(screen.width() / 158., screen.height() / 296.);
            p.translate(-108, -173);
        }
        p.setPen(QPen(colors.secondaryInk, 1));
        for (int line = 0; line < 5; ++line)
            p.drawLine(volume ? 74 : 57, 134 + 17 * line,
                       line == 4 ? (volume ? 124 : 112) : (volume ? 176 : 158), 134 + 17 * line);
    }

private:
    QTransform transform;
    QVector<DiagramButton *> keys;
    bool volume;
    bool bottom;
};
} // namespace

void SettingsPanel::updateButtonControls(const pageButtons::Buttons &buttons,
                                         const QJsonObject &preferences)
{
    buttonControlsButton->setVisible(!buttons.isEmpty());
    buttonControlsButton->setEnabled(!buttons.isEmpty());
    QStringList actions;
    for (const auto &button : buttons)
        actions.append(actionLabel(
                pageButtons::direction(preferences, button.id, button.defaultDirection)));
    buttonControlsButton->setCaption(actions.join(" / ").toUpper());
}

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
        callout->setProperty("reader_button_callout", true);
        ui::readerStyle(
                callout,
                "QWidget[reader_button_callout=\"true\"]{border-left:1px solid palette(light);}");
        auto *calloutRows = new QVBoxLayout(callout);
        calloutRows->setContentsMargins(ui::px(24), 0, 0, 0);
        calloutRows->setSpacing(ui::px(6));
        auto *name =
                new ui::InterfaceLabel(strings::get(button.labelKey.toUtf8().constData()), callout);
        name->setWordWrap(true);
        ui::readerStyle(name, ui::styles::font(chrome::descriptionText));
        auto *value = new ui::InterfaceLabel(callout);
        value->setObjectName("buttonPreview_" + button.id);
        value->setWordWrap(true);
        ui::readerStyle(value, ui::styles::font(chrome::labelText));
        QJsonObject prefs;
        prefs[pageButtons::preferenceKey] = *draft;
        value->setText(
                actionLabel(pageButtons::direction(prefs, button.id, button.defaultDirection)));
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
        ui::readerStyle(note, ui::styles::font(chrome::descriptionText));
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
        ui::readerStyle(
                row,
                QString("QPushButton{font-size:%1px;min-height:%2px;max-height:%2px;border:0;border-radius:0;text-align:left;padding:0 %3px;background:palette(window);color:palette(window-text);} QPushButton:pressed{background:palette(midlight);}")
                        .arg(int(chrome::labelText))
                        .arg(int(chrome::listActionHeight))
                        .arg(int(chrome::inset)));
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
            choices->add("buttonChoose_" + pageButtons::action(direction), actionLabel(direction),
                         direction == 0 ? strings::get("buttons.none_description") : QString{});
            if (pageButtons::direction(prefs, buttons[index].id, buttons[index].defaultDirection)
                == direction)
                choices->setCurrent(choices->options().size() - 1);
        }
        choices->chosen = [overlay, draft, buttons, controls, previewValues, directions,
                           index](int selected) {
            const int direction = directions[selected];
            (*draft)[buttons[index].id] = pageButtons::action(direction);
            previewValues[index]->setText(actionLabel(direction));
            controls[index]->setCaption(actionLabel(direction).toUpper());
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
        ui::readerStyle(note, ui::styles::font(chrome::descriptionText));
    } else {
        ui::readerStyle(note, ui::styles::font(chrome::descriptionText) + "font-style:italic;");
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
