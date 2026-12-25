#include "styling_sheet.h"
#include "ui/controls/paging.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/panel.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_content.h"
#include "ui/style/theme.h"
#include "ui/panel_timing.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/settings_rows.h"
#include "support/qt_compat.h"
#include "support/reading_density.h"
#include "settings/typography.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "assets/font_catalog.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QApplication>
#include <algorithm>
#include <memory>
#include <QtMath>
#include <QButtonGroup>
#include <QGridLayout>
#include <QPointer>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <QHideEvent>
#include <QRegularExpression>
#include <QPainter>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;
using settingsRows::segmentButton;
using settingsRows::settingsOption;

namespace {
constexpr int stylingPreviewPadding = 20;

class StylingPreview final : public QWidget
{
public:
    explicit StylingPreview(QWidget *parent) : QWidget(parent)
    {
        setObjectName("settingsStylingPreview");
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void show(const StyleSample &sample, int choice)
    {
        pages = sample.spreads.value(choice);
        lines = sample.crops.value(choice);
        linesRatio = sample.cropRatio;
        gaps = sample.cropGaps.value(choice);
        cropReadingArea = sample.cropReadingArea;
        setProperty("paragraph_gap_count", gaps.size());
        readingArea = sample.readingArea;
        edge = sample.details.value(choice);
        edgeArea = sample.detailArea;
        spare = sample.spare.value(choice);
        plain = sample.crops.value(0);
        update();
    }

    // Shows fewer lines at their own size where the sheet is short. Scaling
    // would drop thin rules.
    void keepLineScale() { fixedScale = true; }

    // Logical height of the magnified edge, below the spread.
    void setEdgeHeight(int pixels) { edgeHeight = pixels; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), ui::sectionColor(this));
        const auto ink = palette().color(QPalette::WindowText);
        const auto frame = [&painter, ink](const QRect &bounds) {
            painter.setPen(QPen(ink, int(metrics::control::border)));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(bounds).adjusted(.5, .5, -.5, -.5));
        };
        const auto dashed = [&painter, ink](const QRectF &bounds) {
            QPen pen(ink, 1, Qt::DashLine);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(bounds.adjusted(.5, .5, -.5, -.5));
        };
        const auto hatch = [&painter, ink](const QRectF &area) {
            painter.save();
            painter.setClipRect(area, Qt::IntersectClip);
            QPen pen(ink, 1);
            pen.setCosmetic(true);
            painter.setPen(pen);
            for (qreal x = area.left() - area.height(); x < area.right(); x += ui::px(10))
                painter.drawLine(QPointF(x, area.bottom()), QPointF(x + area.height(), area.top()));
            painter.restore();
        };
        const qreal ratio = qMax<qreal>(1, devicePixelRatio());
        const int padding = ui::px(20);
        if (!lines.isNull()) {
            // Show the sample at its own scale, unless the reading line is wider than
            // the sheet. Book samples then match the reading page. Paper in the
            // page's colour keeps the lines clear of the frame.
            int paperHeight = ui::px(24);
            const int room = height() - 2 * padding;
            auto lines = this->lines;
            if (fixedScale && lines.height() / linesRatio > room - 2 * paperHeight) {
                paperHeight = ui::px(8);
                // The first option has no rules, so its rows show where a line ends.
                const int limit = qRound(qMax(1, room - 2 * paperHeight) * linesRatio);
                const int visible = wholeLineHeight(plain.copy(0, 0, plain.width(), limit));
                lines = lines.copy(0, 0, lines.width(), visible);
            }
            QSize size(qRound(lines.width() / linesRatio), qRound(lines.height() / linesRatio));
            const QSize space(qMax(1, width() - 2 * int(ui::px(24))),
                              qMax(1, room - 2 * paperHeight));
            if (size.width() > space.width() || size.height() > space.height()) {
                size.scale(space, Qt::KeepAspectRatio);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
            }
            const QRect target((width() - size.width()) / 2, (height() - size.height()) / 2,
                               size.width(), size.height());
            const auto sheet = target.adjusted(0, -paperHeight, 0, paperHeight);
            painter.fillRect(sheet, QColor::fromRgb(lines.pixel(0, 0)));
            painter.drawImage(target, lines);
            const qreal scale = qreal(target.width()) / lines.width();
            painter.save();
            painter.setClipRect(target);
            for (const auto &gap : gaps)
                hatch(QRectF(QPointF(target.topLeft()) + QPointF(gap.topLeft()) * scale,
                             QSizeF(gap.size()) * scale));
            if (!cropReadingArea.isEmpty()) {
                QPen guide(ink, 1, Qt::DashLine);
                guide.setCosmetic(true);
                painter.setPen(guide);
                for (int x : { cropReadingArea.left(), cropReadingArea.right() + 1 }) {
                    const qreal edge = target.left() + x * scale;
                    painter.drawLine(QPointF(edge, target.top()), QPointF(edge, target.bottom()));
                }
            }
            painter.restore();
            frame(sheet);
            return;
        }
        if (pages.isEmpty())
            return;
        const int gap = ui::px(16);
        // A card on a short screen gives the preview less than its preferred
        // height. The spread and the magnified edge then shrink together.
        const int preferred = property("preferred_height").toInt();
        const int edgeShown = preferred > height() ? edgeHeight * height() / preferred : edgeHeight;
        const int spreadHeight = height() - (edgeShown ? edgeShown + gap : 0);
        QSize size = pages.first().size() / ratio;
        const int pageSpace = qMax(1, spreadHeight - 2 * padding);
        if (size.height() > pageSpace)
            size = size.scaled(size.width(), pageSpace, Qt::KeepAspectRatio);
        int total = pages.size() * size.width() + (pages.size() - 1) * gap;
        int left = (width() - total) / 2;
        for (int index = 0; index < pages.size(); ++index) {
            const QRect target(left, (spreadHeight - size.height()) / 2, size.width(),
                               size.height());
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(target, pages[index]);
            if (!readingArea.isEmpty()) {
                const qreal scale = qreal(size.width()) / pages[index].width();
                dashed(QRectF(target.topLeft() + readingArea.topLeft() * scale,
                              readingArea.size() * scale));
            }
            frame(target);
            left += size.width() + gap;
        }
        if (!edgeShown || edge.isNull())
            return;
        // The bottom of the changed page, larger than in the spread. Hatching
        // marks height the text does not use with this option.
        QSizeF shown = QSizeF(edge.size()) / ratio;
        const QSizeF space(qMax(1, width() - 2 * int(ui::px(24))), qMax(1, edgeShown - padding));
        if (shown.width() > space.width() || shown.height() > space.height())
            shown.scale(space, Qt::KeepAspectRatio);
        const QRectF target((width() - shown.width()) / 2,
                            spreadHeight + (space.height() - shown.height()) / 2, shown.width(),
                            shown.height());
        painter.drawImage(target, edge);
        const qreal scale = shown.width() / edge.width();
        const auto mapped = [&target, scale](const QRect &rect) {
            return QRectF(target.topLeft() + QPointF(rect.topLeft()) * scale,
                          QSizeF(rect.size()) * scale);
        };
        painter.save();
        painter.setClipRect(target);
        for (const auto &rect : spare)
            hatch(mapped(rect));
        dashed(mapped(edgeArea));
        painter.restore();
        frame(target.toAlignedRect());
    }

private:
    QVector<QImage> pages;
    QImage lines, plain, edge;
    bool fixedScale = false;
    qreal linesRatio = 1;
    QRect cropReadingArea;
    QRectF readingArea;
    QRect edgeArea;
    QVector<QRect> spare;
    QVector<QRect> gaps;
    int edgeHeight = 0;
};
} // namespace

// The styling sheet is wider than other choices so its sample pages are large
// enough to read. It leaves the usual clearance at the screen edges.
int StylingSheet::sheetWidth(const QWidget *parent)
{
    return qMax(1,
                qMin(int(ui::px(1264)), parent->width() - 2 * int(metrics::notice::sideClearance)));
}

StylingSheet::StylingSheet(QWidget *parent) : ui::ModalOverlay(parent) { }

void StylingSheet::configure(SettingsPanel &panel, AdvancedText feature, int current,
                             std::function<void(int)> chosen, const QString &alignment,
                             int secondary, std::function<void(int, int)> pairChosen,
                             bool skipOpening, std::function<void(int, int, bool)> paragraphChosen,
                             const QVector<Detail> &details)
{
    // The host keeps the controls alive until deferred deletion. Reject edits
    // after dismissal, even if a replacement sheet has already opened.
    const auto whileOpen = [owner = QPointer<SettingsPanel>(&panel),
                            sheet = QPointer<StylingSheet>(this)](auto callback) {
        return [owner, sheet, callback = std::move(callback)](auto... values) {
            if (owner && sheet && owner->sheet.data() == sheet.data())
                callback(values...);
        };
    };
    if (chosen)
        chosen = whileOpen(std::move(chosen));
    if (pairChosen)
        pairChosen = whileOpen(std::move(pairChosen));
    if (paragraphChosen)
        paragraphChosen = whileOpen(std::move(paragraphChosen));
    ui::PanelTiming timing("styling");
    timing.field("feature", int(feature));
    const bool tracking = feature == AdvancedText::Tracking;
    const bool paragraph = feature == AdvancedText::ParagraphSpacing;
    const bool wordSpacing = feature == AdvancedText::WordSpacing;
    const bool spacing = wordSpacing || tracking || feature == AdvancedText::HangingPunctuation
            || feature == AdvancedText::RuledLines;
    const bool vertical = feature == AdvancedText::VerticalSpacing;
    QString key, prefix;
    QStringList values;
    switch (feature) {
    case AdvancedText::ParagraphSpacing:
        key = "settings.paragraph_spacing";
        prefix = "settingsParagraphSpacing";
        break;
    case AdvancedText::WordSpacing:
        key = "settings.word_spacing";
        prefix = "settingsWordSpacing";
        break;
    case AdvancedText::Tracking:
        key = "settings.justification_tracking";
        prefix = "settingsTracking";
        values = { "off", "subtle", "more" };
        break;
    case AdvancedText::HangingPunctuation:
        key = "settings.hanging_punctuation";
        prefix = "settingsHangingPunctuation";
        values = { "off", "on" };
        break;
    case AdvancedText::RuledLines:
        key = "settings.ruled_lines";
        prefix = "settingsRuledLines";
        values = { "off", "solid", "dotted" };
        break;
    case AdvancedText::Pagination:
        key = "settings.widows_orphans";
        prefix = "settingsWidowsOrphans";
        values = { "publisher", "avoid", "allow" };
        break;
    case AdvancedText::VerticalSpacing:
        // Centering is the recommended adjustment, so it comes before Expand.
        key = "settings.vertical_spacing";
        prefix = "settingsVerticalSpacing";
        values = { "off", "center", "expand" };
        break;
    }
    const auto text = [key](const QString &suffix) {
        return strings::get((key + suffix).toUtf8().constData());
    };
    this->setObjectName(prefix + "Popup");
    this->setDimmed(true);
    this->setGeometry(parentWidget()->rect());
    auto *card = this->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::control::border,
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);

    // The sheet stays open while choosing. Close is the only way out besides
    // tapping outside, so it sits where Settings keeps its own close button.
    auto *header = new ui::Panel(card, Qt::BottomEdge);
    header->setFixedHeight(chrome::actionHeight);
    auto *headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(0);
    auto *title = new ui::InterfaceLabel(text(""), header);
    title->setObjectName("settingsAdvancedTextTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::font(chrome::labelText, true));
    headerRow->addWidget(title, 1);
    auto *close = new ui::CellButton(ui::ControlIcon::Close, header);
    close->setObjectName(prefix + "Close");
    close->setAccessibleName(strings::get("settings.close"));
    close->setRule(Qt::LeftEdge);
    close->setFixedWidth(chrome::cellWidth);
    headerRow->addWidget(close);
    connect(close, &QPushButton::clicked, this, [this] {
        if (dismissed)
            dismissed();
    });
    rows->addWidget(header);

    QBoxLayout *previewRows = rows;
    if (paragraph) {
        // Keep the preview and controls together if the sheet pages its notes.
        auto *paragraphPage = new QWidget(card);
        previewRows = new QBoxLayout(QBoxLayout::TopToBottom, paragraphPage);
        previewRows->setContentsMargins(0, 0, 0, 0);
        previewRows->setSpacing(0);
        rows->addWidget(paragraphPage);
    }
    auto *preview = new StylingPreview(card);
    const qreal ratio = qMax<qreal>(1, devicePixelRatio());
    const int edgeHeight = vertical ? panel.stylingEdgeHeight() : 0;
    preview->setEdgeHeight(edgeHeight);
    const int sampleHeight = paragraph
            ? qMin(int(ui::px(580) + 2 * ui::px(24)), parentWidget()->height() * 2 / 5)
            : spacing
            ? ui::px(300) + 2 * ui::px(24)
            : qRound(panel.stylingPageSize(styleSamplePageSize(), vertical).height() / ratio)
                    + (edgeHeight ? edgeHeight + ui::px(16) : 0);
    preview->setFixedHeight(sampleHeight + 2 * ui::px(stylingPreviewPadding));
    preview->setProperty("preferred_height", preview->height());
    previewRows->addWidget(preview);
    stylingPreview = preview;
    detailRows.clear();
    stylingFeature = feature;
    stylingChoice = paragraph || wordSpacing ? 0 : current;
    stylingSampleReady = [timing, preview = QPointer<QWidget>(preview)]() mutable {
        timing.stage("sample");
        timing.finish(preview);
    };
    // Wrapped labels measure their height without contents margins, so their
    // inset comes from a container's layout.
    const auto padded = [card, rows](const QMargins &margins) {
        auto *area = new QWidget(card);
        auto *areaRows = new QVBoxLayout(area);
        areaRows->setContentsMargins(margins);
        areaRows->setSpacing(ui::px(12));
        rows->addWidget(area);
        return std::make_pair(area, areaRows);
    };
    if (!wordSpacing) {
        const auto [same, sameRows] = padded({ chrome::inset, ui::px(12), chrome::inset, 0 });
        same->setObjectName("settingsStylingSameNote");
        auto *sameText =
                new ui::InterfaceLabel(strings::get("settings.styling_preview_same"), same);
        sameText->setAlignment(Qt::AlignCenter);
        sameText->setWordWrap(true);
        ui::setTreeLook(sameText, ui::looks::font(chrome::descriptionText).inked(ui::Tone::Note));
        sameRows->addWidget(sameText);
        same->hide();
    }

    auto *choices = new QWidget(card);
    QVector<QPushButton *> buttons;
    if (wordSpacing) {
        auto *choiceRows = new QVBoxLayout(choices);
        choiceRows->setContentsMargins(chrome::inset, ui::px(24), chrome::inset, 0);
        QVector<int> markers;
        QStringList labels;
        for (int percent = appearance::minimumWordSpacing;
             percent <= appearance::maximumWordSpacing; percent += 10) {
            markers.append(percent);
            labels.append(strings::percentage(percent));
        }
        auto *slider = ui::sliderRow(
                choices, choiceRows, "settingsWordSpacingSlider", "settingsWordSpacingValue",
                strings::get("settings.space_width"), "settingsWordSpacingLess",
                "settingsWordSpacingMore", appearance::minimumWordSpacing,
                appearance::maximumWordSpacing, 1, chosen, {}, "%", labels);
        slider->setMarkers(markers);
        slider->setValue(current);
        slider->valueLabel()->setText(strings::localizedPercent(current));
        slider->installEventFilter(&panel);
    } else {
        auto *choiceRow = new QHBoxLayout(choices);
        choiceRow->setContentsMargins(chrome::inset, ui::px(24), chrome::inset, 0);
        choiceRow->setSpacing(0);
        auto *group = new QButtonGroup(choices);
        for (const auto &value : values)
            buttons.append(segmentButton(choices, choiceRow, group, prefix + "_" + value,
                                         text("_" + value)));
    }
    rows->addWidget(choices);
    const auto [texts, textRows] =
            padded({ chrome::inset, ui::px(paragraph ? 8 : 16), chrome::inset, ui::px(24) });
    auto *description = new ui::InterfaceLabel(texts);
    description->setObjectName("settingsAdvancedTextDescription");
    description->setWordWrap(true);
    ui::setTreeLook(description, ui::looks::font(chrome::descriptionText));
    textRows->addWidget(description);
    // Tracking depends on the alignment chosen in Text, so its note explains
    // whether the current text uses it.
    QString note;
    if (tracking) {
        const auto suffix = alignment == "left" ? "left"
                : alignment == "justify"        ? "justified"
                : alignment == "publisher"      ? "publisher"
                                                : "other";
        note = strings::get((QString("settings.justification_tracking_current_") + suffix)
                                    .toUtf8()
                                    .constData());
    } else {
        note = text("_description");
        if (paragraph)
            note = note.arg(strings::percentArgument(100));
    }
    auto *hint = new ui::InterfaceLabel(note, texts);
    hint->setObjectName(tracking ? "settingsTrackingAlignmentNotice" : "settingsAdvancedTextHint");
    hint->setWordWrap(true);
    ui::setTreeLook(hint, ui::looks::font(chrome::descriptionText).inked(ui::Tone::Note));
    textRows->addWidget(hint);

    const auto choiceDescription = [text, values, feature](int index) {
        const auto choice = '_' + values[index];
        auto detail = text(choice + "_description");
        if (feature == AdvancedText::VerticalSpacing && values[index] == "center")
            detail = detail.arg(strings::percentArgument(90));
        return text(choice) + ". " + detail;
    };
    const auto describe = [description, buttons, choiceDescription](int index) {
        for (int other = 0; other < buttons.size(); ++other)
            buttons[other]->setChecked(other == index);
        description->setText(choiceDescription(index));
    };
    if (wordSpacing) {
        description->hide();
    } else if (paragraph) {
        const auto section = padded({ chrome::inset, ui::px(12), chrome::inset, 0 });
        auto *area = section.first;
        auto *controls = section.second;
        area->setObjectName("settingsParagraphControls");
        rows->removeWidget(area);
        previewRows->addWidget(area);
        choices->hide();
        auto *slider = ui::sliderRow(
                area, controls, "settingsParagraphSpacingSlider", "settingsParagraphSpacingValue",
                strings::get("settings.paragraph_gap"), "settingsParagraphSpacingLess",
                "settingsParagraphSpacingMore", -1, 200, 1, {}, {}, {},
                { strings::get("reader.publisher_spacing"), "0", strings::percentage(50),
                  strings::percentage(100), strings::percentage(150), strings::percentage(200) });
        slider->setMarkers({ -1, 0, 50, 100, 150, 200 }, ui::SettingSlider::MarkerMode::Stops);
        slider->setAdditionalStops({ 25, 75, 125, 175 });
        description->setText(note);
        hint->hide();
        area->findChild<QLabel *>("settingsParagraphSpacingSliderCurrentPrefix")->hide();
        const auto showValue = [slider, area](int value) {
            area->findChild<QLabel *>("settingsParagraphSpacingValue")
                    ->setText(strings::get("controls.currently") + ' '
                              + StylingPage::paragraphSpacingLabel(value));
            slider->setAccessibleDescription(StylingPage::paragraphSpacingLabel(value));
        };
        connect(slider, &QSlider::valueChanged, slider, showValue);
        slider->setValue(current);
        showValue(current);
        auto *indentSlider = ui::sliderRow(
                area, controls, "settingsParagraphIndentSlider", "settingsParagraphIndentValue",
                strings::get("settings.paragraph_indent"), "settingsParagraphIndentLess",
                "settingsParagraphIndentMore", -1, 300, 1, {}, {}, {},
                { strings::get("reader.publisher_spacing"), "0", strings::percentage(100),
                  strings::percentage(200), strings::percentage(300) });
        indentSlider->setMarkers({ -1, 0, 100, 200, 300 }, ui::SettingSlider::MarkerMode::Stops);
        indentSlider->setAdditionalStops({ 25, 50, 75, 125, 150, 175 });
        area->findChild<QLabel *>("settingsParagraphIndentSliderCurrentPrefix")->hide();
        const auto showIndent = [indentSlider, area](int value) {
            area->findChild<QLabel *>("settingsParagraphIndentValue")
                    ->setText(strings::get("controls.currently") + ' '
                              + StylingPage::paragraphSpacingLabel(value));
            indentSlider->setAccessibleDescription(StylingPage::paragraphSpacingLabel(value));
        };
        connect(indentSlider, &QSlider::valueChanged, indentSlider, showIndent);
        indentSlider->setValue(secondary);
        showIndent(secondary);

        auto *skip =
                settingsOption(area, "settingsParagraphIndentSkipOpening",
                               strings::get("settings.paragraph_indent_skip_opening"),
                               strings::get("settings.paragraph_indent_skip_opening_description"));
        auto presentation = skip->presentation();
        presentation.horizontalInset = 0;
        presentation.dividers = {};
        presentation.minimumRowHeight = metrics::list::oneLine;
        presentation.descriptionPadding = ui::px(4);
        presentation.wrapLabel = true;
        skip->setPresentation(presentation);
        skip->setChecked(skipOpening);
        controls->addWidget(skip);

        slider->committed = [indentSlider, skip, paragraphChosen](int value) {
            paragraphChosen(value, indentSlider->value(), skip->isChecked());
        };
        indentSlider->committed = [slider, skip, paragraphChosen](int value) {
            paragraphChosen(slider->value(), value, skip->isChecked());
        };
        connect(skip, &QCheckBox::clicked, area, [slider, indentSlider, paragraphChosen](bool on) {
            paragraphChosen(slider->value(), indentSlider->value(), on);
        });
    } else {
        describe(current);
    }
    if (vertical && pairChosen) {
        auto selection = std::make_shared<std::pair<int, int>>(current, secondary);
        auto *area = new QWidget(card);
        area->setObjectName("settingsVerticalSpacingScopeControls");
        auto *rows = new QVBoxLayout(area);
        rows->setContentsMargins(chrome::inset, 0, chrome::inset, ui::px(24));
        rows->setSpacing(ui::px(16));
        auto *label = new ui::InterfaceLabel(strings::get("settings.vertical_spacing_scope"), area);
        ui::setTreeLook(label, ui::looks::font(chrome::labelText));
        rows->addWidget(label);
        auto *segments = new QHBoxLayout;
        segments->setSpacing(0);
        rows->addLayout(segments);
        auto *group = new QButtonGroup(area);
        const QStringList values{ "all", "protection" };
        const int segmentWidth = (sheetWidth(parentWidget()) - 2 * int(metrics::control::border)
                                  - 2 * int(chrome::inset))
                / 2;
        for (int index = 0; index < values.size(); ++index) {
            const QString key = "settings.vertical_spacing_scope_" + values[index];
            auto *button = segmentButton(area, segments, group,
                                         "settingsVerticalSpacingScope_" + values[index],
                                         strings::get(key.toUtf8().constData()));
            button->setAccessibleName(button->text());
            button->setAccessibleDescription(
                    strings::get((key + "_description").toUtf8().constData()));
            button->ensurePolished();
            if (ui::interfaceTextWidth(button->text(), button->font()) + ui::px(36) > segmentWidth)
                button->setText(strings::get((key + "_short").toUtf8().constData()));
            button->setChecked(index == secondary);
            connect(button, &QPushButton::clicked, this, [selection, pairChosen, index] {
                selection->second = index;
                pairChosen(selection->first, index);
            });
        }
        area->setEnabled(current != 0);
        card->rows()->addWidget(area);
        hint->hide();
        chosen = [area, selection, pairChosen](int value) {
            selection->first = value;
            area->setEnabled(value != 0);
            pairChosen(value, selection->second);
        };
    }
    if (!details.isEmpty()) {
        preview->keepLineScale();
        auto *groups = new QWidget(card);
        detailRows = new QBoxLayout(QBoxLayout::TopToBottom, groups);
        detailRows->setContentsMargins(0, 0, 0, 0);
        detailRows->setSpacing(0);
        card->rows()->addWidget(groups);
    }
    for (const auto &detail : details) {
        auto *area = new QWidget(card);
        area->setObjectName(detail.name + "Controls");
        auto *rows = new QVBoxLayout(area);
        rows->setContentsMargins(chrome::inset, 0, chrome::inset, ui::px(24));
        rows->setSpacing(ui::px(16));
        auto *label = new ui::InterfaceLabel(strings::get(detail.key), area);
        ui::setTreeLook(label, ui::looks::font(chrome::labelText));
        rows->addWidget(label);
        auto *segments = new QHBoxLayout;
        segments->setSpacing(0);
        rows->addLayout(segments);
        auto *group = new QButtonGroup(area);
        const auto picked = whileOpen(detail.chosen);
        for (int index = 0; index < detail.values.size(); ++index) {
            const QString key = detail.key + ('_' + detail.values[index]);
            auto *button =
                    segmentButton(area, segments, group, detail.name + '_' + detail.values[index],
                                  strings::get(key.toUtf8().constData()));
            button->setChecked(index == detail.current);
            connect(button, &QPushButton::clicked, this, [picked, index] { picked(index); });
        }
        area->setEnabled(current != 0);
        detailRows->addWidget(area, 1);
        chosen = [area, chosen](int value) {
            area->setEnabled(value != 0);
            chosen(value);
        };
    }
    for (int index = 0; index < buttons.size(); ++index)
        connect(buttons[index], &QPushButton::clicked, this, [this, index, describe, chosen] {
            stylingChoice = index;
            describe(index);
            showStylingPreview();
            chosen(index);
        });
    const int cardWidth = sheetWidth(parentWidget());
    // Reserve the height of the longest description, so choosing an option
    // does not move the controls below it.
    const auto reserve = [cardWidth](QLabel *label, const QStringList &texts) {
        label->ensurePolished();
        const int width =
                qMax(1, cardWidth - 2 * int(metrics::control::border) - 2 * int(chrome::inset));
        int tallest = 0;
        for (const auto &text : texts)
            tallest = qMax(tallest, ui::wrappedInterfaceTextHeight(text, label->font(), width));
        label->setMinimumHeight(tallest);
    };
    QStringList descriptions;
    for (int i = 0; i < values.size(); ++i)
        descriptions.append(choiceDescription(i));
    if (paragraph)
        descriptions = { note };
    reserve(description, descriptions);
    // Long labels do not fit their segments on a narrow card. Choices with a
    // short label use it there; the description below names the full choice.
    const int segmentWidth =
            (cardWidth - 2 * int(metrics::control::border) - 2 * int(chrome::inset))
            / qMax(1, int(buttons.size()));
    bool labelsFit = true;
    for (auto *button : buttons)
        labelsFit &=
                ui::interfaceTextWidth(button->text(), button->font()) + ui::px(36) <= segmentWidth;
    for (int index = 0; !labelsFit && index < buttons.size(); ++index) {
        const auto shortKey = key + "_" + values[index] + "_short";
        const auto label = strings::get(shortKey.toUtf8().constData());
        if (label != shortKey) {
            buttons[index]->setAccessibleName(buttons[index]->text());
            buttons[index]->setText(label);
        }
    }
    card->fitToWidth(cardWidth);
    fitStylingCard();
}

void StylingSheet::fitStylingCard()
{
    if (!stylingPreview)
        return;
    auto *card = this->card();
    auto *preview = stylingPreview.data();
    auto *paragraphLayout = stylingFeature == AdvancedText::ParagraphSpacing
            ? static_cast<QBoxLayout *>(preview->parentWidget()->layout())
            : nullptr;
    if (paragraphLayout) {
        paragraphLayout->setDirection(QBoxLayout::TopToBottom);
        paragraphLayout->setStretch(0, 0);
        paragraphLayout->setStretch(1, 0);
    }
    auto *hint = card->findChild<QWidget *>("settingsAdvancedTextHint");
    if (detailRows) {
        detailRows->setDirection(QBoxLayout::TopToBottom);
        hint->show();
    }
    preview->setFixedHeight(preview->property("preferred_height").toInt());
    card->fitToWidth(card->width());
    const int available = parentWidget()->height() - 2 * metrics::notice::sideClearance;
    int reducedHeight = preview->height() - qMax(0, card->height() - available);
    if (detailRows && reducedHeight < ui::px(250)
        && parentWidget()->width() > parentWidget()->height()) {
        // Put the extra choices next to each other on a short landscape screen,
        // and leave out the note. That leaves more height for the preview.
        detailRows->setDirection(QBoxLayout::LeftToRight);
        hint->hide();
        card->fitToWidth(card->width());
        reducedHeight = preview->height() - qMax(0, card->height() - available);
    }
    if (paragraphLayout && reducedHeight < ui::px(250) && card->width() >= ui::px(1180)
        && parentWidget()->width() > parentWidget()->height()) {
        // Use the width of a short landscape screen for a readable preview.
        paragraphLayout->setDirection(QBoxLayout::LeftToRight);
        paragraphLayout->setStretch(0, 1);
        paragraphLayout->setStretch(1, 3);
        preview->setMaximumHeight(QWIDGETSIZE_MAX);
        preview->setMinimumHeight(ui::px(120));
        card->fitToWidth(card->width());
    } else if (card->height() > available) {
        // Keep the text and controls at their normal size. The visual sample
        // uses the space left above them on a phone or a landscape screen.
        preview->setFixedHeight(qMax(ui::px(120), reducedHeight));
        card->fitToWidth(card->width());
    }
    this->centerCard();
}

void StylingSheet::showStylingPreview()
{
    auto *preview = static_cast<StylingPreview *>(stylingPreview.data());
    if (!preview)
        return;
    preview->show(sample, stylingChoice);
    preview->setProperty("sample_ready", sample.valid());
    if (sample.valid() && stylingSampleReady) {
        auto ready = stylingSampleReady;
        stylingSampleReady = {};
        ready();
    }
    if (auto *same = findChild<QWidget *>("settingsStylingSameNote")) {
        const bool shown = sample.valid() && !sample.differs;
        if (same->isVisible() != shown) {
            same->setVisible(shown);
            fitStylingCard();
        }
    }
}

void StylingSheet::setSample(const StyleSample &value)
{
    sample = value;
    showStylingPreview();
}

void StylingSheet::retire()
{
    if (stylingPreview)
        stylingPreview->setObjectName({});
    stylingPreview.clear();
    detailRows.clear();
    stylingSampleReady = {};
    dismissed = {};
}
} // namespace kobalt::reader
