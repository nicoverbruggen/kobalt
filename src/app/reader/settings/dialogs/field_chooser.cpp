#include "ui/controls/panel.h"
#include "ui/controls/buttons/cell_button.h"
#include "field_chooser.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/views/reading_page.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"

#include <QPainter>
#include <QResizeEvent>
#include <QtMath>
#include <QVBoxLayout>

#include "app/reader/settings/header_footer_style.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace headerFooterMetrics = metrics::headerFooter;
using headerfooter::Content;
using headerfooter::Field;
using headerfooter::Layout;
using headerfooter::Preset;
using ui::px;

namespace {
// The bar that takes the place of the header's action row, as in Chapters:
// a serif title and the close cell on the right.
void arrangeBar(QWidget *owner, QWidget *cell, QLabel *title)
{
    const int barHeight = metrics::chrome::actionHeight - metrics::chrome::heavyRule;
    const int cellLeft = owner->width() - metrics::chrome::cellWidth;
    cell->setGeometry(cellLeft, 0, metrics::chrome::cellWidth, barHeight);
    title->setGeometry(metrics::chrome::inset, 0,
                       qMax(1, cellLeft - 2 * int(metrics::chrome::inset)), barHeight);
}

void paintBarRule(QWidget *owner, int height)
{
    QPainter painter(owner);
    painter.fillRect(0, height - metrics::chrome::heavyRule, owner->width(),
                     metrics::chrome::heavyRule, owner->palette().color(QPalette::WindowText));
}
} // namespace

class FieldChooser::SlotOptionsPreview final : public QWidget
{
public:
    explicit SlotOptionsPreview(QWidget *parent) : QWidget(parent)
    {
        setObjectName("headerFooterOptionsPreview");
        setAccessibleDescription(strings::get("reader.appearance_preview"));
        setFixedHeight(metrics::chrome::actionHeight);
    }

    void setSample(const QString &title, int textPixels)
    {
        sample = title.isEmpty() ? strings::get("header_footer.field.title") : title;
        pixels = textPixels > 0 ? textPixels : int(headerFooterMetrics::valueText);
        refresh();
    }

    void setOptions(bool useUppercase, bool useGreyscale)
    {
        uppercase = useUppercase;
        greyscale = useGreyscale;
        refresh();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::WindowText));
        if (greyscale)
            painter.setOpacity(headerfooter::greyscaleOpacity);
        const auto font = ui::headerFooterFont(pixels);
        painter.setFont(font);
        const int inset = metrics::chrome::inset;
        const auto area = rect().adjusted(inset, 0, -inset, 0);
        ui::drawOpticalPrivateText(painter, area,
                                   ui::elideInterfaceText(text, font, area.width(), stripDigits),
                                   Qt::AlignHCenter, ui::headerFooterTextWeight(), {}, stripDigits);
    }

private:
    void refresh()
    {
        text = uppercase ? sample.toUpper() : sample;
        setAccessibleName(text);
        update();
    }

    QString sample, text;
    int pixels = headerFooterMetrics::valueText;
    bool uppercase = false;
    bool greyscale = false;
};

FieldChooser::FieldChooser(QWidget *parent) : ui::Panel(parent)
{
    setObjectName("headerFooterChooser");
    // The same close cell as Chapters: it leaves without a new choice.
    auto *close = new ui::CellButton(ui::ControlIcon::Close, this);
    close->setRule(Qt::LeftEdge);
    close->setObjectName("headerFooterFieldsClose");
    close->setAccessibleName(strings::get("header_footer.close_fields"));
    finish = close;
    connect(finish, &QPushButton::clicked, this, [this] {
        if (done)
            done();
    });
    title = barTitle(this, "headerFooterChooserTitle");
    auto *wrench = new ui::CellButton(ui::ControlIcon::Advanced, this);
    wrench->setRule(Qt::LeftEdge);
    wrench->setObjectName("headerFooterSlotOptions");
    wrench->setAccessibleName(strings::get("header_footer.slot_options"));
    optionsButton = wrench;
    optionsPopup = new ui::ModalOverlay(this);
    optionsPopup->setObjectName("headerFooterSlotOptionsPopup");
    optionsPopup->setStandardModal(true);
    optionsPopup->setDimmed(true);
    optionsPopup->dismissed = [this] { optionsPopup->hide(); };
    auto *card = optionsPopup->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::notice::cardMargins.top(),
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);
    const auto modalHeading = card->heading(strings::get("header_footer.slot_options"));
    auto *headingArea = modalHeading.title->parentWidget();
    auto *headingRows = static_cast<QVBoxLayout *>(headingArea->layout());
    const auto headingMargins = headingRows->contentsMargins();
    headingRows->setContentsMargins(0, headingMargins.top(), 0, 0);
    // Keep the title fixed and let the preview move to its own page on short screens.
    auto *previewRow = new QWidget(card);
    auto *previewRows = new QVBoxLayout(previewRow);
    previewRows->setContentsMargins(0, metrics::notice::cardGap, 0, 0);
    previewRows->setSpacing(0);
    auto *previewHeading = new ui::ListHeader(previewRow);
    previewHeading->setObjectName("headerFooterOptionsPreviewHeading");
    previewHeading->setCaptions(strings::get("reader.appearance_preview").toUpper());
    previewHeading->setShaded(true);
    previewHeading->setFixedHeight(previewHeading->sizeHint().height());
    previewRows->addWidget(previewHeading);
    optionsPreview = new SlotOptionsPreview(previewRow);
    previewRows->addWidget(optionsPreview);
    rows->addWidget(previewRow);
    uppercase =
            checklistOption(card, "headerFooterUppercase", strings::get("header_footer.uppercase"),
                            strings::get("header_footer.uppercase_description"), true);
    alignToMargin = checklistOption(
            card, "headerFooterAlignToMargin", strings::get("header_footer.align_to_margin"),
            strings::get("header_footer.align_to_margin_description"), false);
    greyscale =
            checklistOption(card, "headerFooterGreyscale", strings::get("header_footer.greyscale"),
                            strings::get("header_footer.greyscale_description"), false);
    for (auto *option : { uppercase, greyscale, alignToMargin })
        rows->addWidget(option);
    const auto refreshPreview = [this] {
        optionsPreview->setOptions(uppercase->isChecked(), greyscale->isChecked());
    };
    connect(uppercase, &QCheckBox::toggled, optionsPreview, refreshPreview);
    connect(greyscale, &QCheckBox::toggled, optionsPreview, refreshPreview);
    auto *cancel = ui::makeModalButton(
            card, { strings::get("common.cancel"), "headerFooterOptionsCancel" }, false);
    auto *apply = ui::makeModalButton(
            card, { strings::get("common.done"), "headerFooterOptionsDone" }, true);
    card->adaptiveActions({ cancel, apply });
    connect(cancel, &QPushButton::clicked, optionsPopup, &QWidget::hide);
    connect(apply, &QPushButton::clicked, this, [this] {
        optionsPopup->hide();
        if (optionsChanged)
            optionsChanged({ uppercase->isChecked(),
                             alignToMargin->isEnabled() && alignToMargin->isChecked(),
                             greyscale->isChecked() });
    });
    connect(optionsButton, &QPushButton::clicked, this, [this, refreshPreview] {
        uppercase->setChecked(slotOptions.uppercase);
        alignToMargin->setEnabled(currentSlot % 3 != 1);
        alignToMargin->setChecked(slotOptions.alignToMargin);
        greyscale->setChecked(slotOptions.greyscale);
        refreshPreview();
        optionsPopup->fitCard();
        optionsPopup->show();
        optionsPopup->raise();
        optionsPopup->setFocus();
    });
    optionsPopup->hide();
    heading = new ui::ListHeader(this);
    heading->setObjectName("headerFooterChooserHeading");
    heading->setCaptions(strings::get("header_footer.fields"), strings::get("header_footer.shows"));
    // A pick-one list: the slot's field has the filled radio, and each row
    // shows on its right what the field would show now.
    list = new ui::RadioList(this);
    list->setObjectName("headerFooterFields");
    list->setMinimumRowHeight(headerFooterMetrics::fieldRowHeight);
    // Only the described fields need the room for a second line.
    list->setUniformRows(false);
    for (const auto field : headerfooter::choosableFields)
        list->add("headerFooterField_" + headerfooter::fieldValue(field),
                  headerfooter::fieldLabel(field), headerfooter::fieldDescription(field));
    list->chosen = [this](int index) {
        if (selected)
            selected(headerfooter::choosableFields[index]);
    };
    // Rows that do not fit go to further pages, with the same pager as Chapters.
    pager = new ui::PagerBar(this, "headerFooterFields");
    pager->previous->setAccessibleName(strings::get("header_footer.previous_fields"));
    pager->next->setAccessibleName(strings::get("header_footer.next_fields"));
    pager->onTurn(this, [this](int direction) {
        page = pager->turnTarget(direction);
        arrange();
    });
    hide();
}

namespace {
void setFieldValue(ui::DescribedOption *row, Field field, const headerfooter::Values &values,
                   headerfooter::SlotOptions options, int textPixels)
{
    auto shown = headerfooter::content(field, values, options.uppercase);
    const bool batterySample = needsBatteryWarningSample(field, shown);
    if (batterySample)
        shown = batteryWarningSample();
    // Before the first turn the page turn time shows a typical value.
    if (field == Field::PageTurnTime && values.pageTurnMilliseconds < 0) {
        auto sample = values;
        sample.pageTurnMilliseconds = headerfooter::samplePageTurnMilliseconds;
        shown = headerfooter::content(field, sample, options.uppercase);
    }
    // Each row shows what the slot would: text, a battery, or both.
    ui::DescribedOption::ValueStyle style;
    if (shown.empty())
        shown.text = strings::get("header_footer.unavailable");
    else
        style.opacity = previewOpacity(batterySample, options.greyscale);
    style.battery = shown.batteryIcon;
    style.percent = shown.battery;
    style.charging = shown.charging;
    style.halfSpaces = headerfooter::pageCount(field);
    style.digits = stripDigits;
    if (textPixels > 0) {
        style.sampleFont = ui::headerFooterFont(textPixels);
        style.sampleWeight = ui::interfaceBaseWeight() + ui::headerFooterAddedWeight();
    }
    row->setValue(shown.text, style);
}
} // namespace

void FieldChooser::updateBattery(const headerfooter::Values &values, int textPixels)
{
    const auto &rows = list->options();
    for (int index = 0; index < rows.size(); ++index) {
        const auto field = headerfooter::choosableFields[index];
        if (headerfooter::batteryField(field))
            setFieldValue(rows[index], field, values, slotOptions, textPixels);
    }
}

void FieldChooser::open(int slot, Field current, const headerfooter::Values &values,
                        headerfooter::SlotOptions options, int textPixels)
{
    const bool resetPage = slot != currentSlot || current != currentField || !isVisible();
    currentSlot = slot;
    currentField = current;
    slotOptions = options;
    optionsPreview->setSample(values.title, textPixels);
    title->setText(strings::get("header_footer.customize_slot").arg(headerfooter::slotLabel(slot)));
    const auto &rows = list->options();
    for (int index = 0; index < rows.size(); ++index) {
        const auto field = headerfooter::choosableFields[index];
        list->setLeftOut(index, headerfooter::debugField(field) && !debug && field != current);
        rows[index]->setText(headerfooter::fieldLabel(field, values.useScreens));
        setFieldValue(rows[index], field, values, slotOptions, textPixels);
        if (field == current)
            list->setCurrent(index);
    }
    // Open on the page that holds the slot's field. The chooser may not have
    // its final size yet, so the page is chosen once it has room for rows.
    if (resetPage) {
        page = 0;
        openRow = 0;
        for (int index = 0; index < rows.size(); ++index)
            if (headerfooter::choosableFields[index] == current)
                openRow = index;
    }
    arrange();
}

QVector<int> FieldChooser::pageStarts() const
{
    // Fill each page with the rows that fit, at their own heights. Leave room
    // for the pager only when the list needs more than one page.
    const int listTop = barHeight() + metrics::list::headerHeight;
    const auto starts = [this](int available) {
        QVector<int> result{ 0 };
        int used = 0;
        for (int index = 0; index < list->options().size(); ++index) {
            const int row = list->rowHeight(index, width());
            if (used > 0 && used + row > available) {
                result.append(index);
                used = 0;
            }
            used += row;
        }
        return result;
    };
    const auto single = starts(height() - listTop);
    return single.size() > 1 ? starts(height() - listTop - metrics::chrome::actionHeight) : single;
}

void FieldChooser::arrange()
{
    const auto starts = pageStarts();
    const int pages = starts.size();
    if (openRow >= 0
        && height()
                > barHeight() + metrics::list::headerHeight + headerFooterMetrics::fieldRowHeight) {
        page = 0;
        while (page + 1 < pages && starts[page + 1] <= openRow)
            ++page;
        openRow = -1;
    }
    page = qBound(0, page, pages - 1);
    pager->setPage(page, pages);
    const int listTop = barHeight() + metrics::list::headerHeight;
    const int first = starts[page];
    const int count = (page + 1 < pages ? starts[page + 1] : int(list->options().size())) - first;
    list->showRows(first, count);
    list->setGeometry(0, listTop, width(), list->heightForWidth(width()));
    const int used = list->geometry().bottom() + 1;
    pager->setBlankArea({ metrics::chrome::inset, used, width() - 2 * metrics::chrome::inset,
                          pager->y() - used });
}

void FieldChooser::paintEvent(QPaintEvent *event)
{
    ui::Panel::paintEvent(event);
    paintBarRule(this, barHeight());
    if (barHeight() > metrics::chrome::actionHeight) {
        QPainter painter(this);
        painter.fillRect(0, int(metrics::chrome::actionHeight) - int(metrics::control::border),
                         width(), metrics::control::border, ui::dividerColor(this));
    }
}

int FieldChooser::barHeight() const
{
    const bool stacked = ui::interfaceTextWidth(title->text(), title->font())
                    + 2 * (int(metrics::chrome::cellWidth) + int(metrics::chrome::inset))
            > width();
    return int(metrics::chrome::actionHeight) * (stacked ? 2 : 1);
}

void FieldChooser::resizeEvent(QResizeEvent *)
{
    for (auto *row : list->options()) {
        auto look = row->presentation();
        look.valueBelowLabel = width() < qRound(ui::px(850) * ui::textScale());
        row->setPresentation(look);
    }
    const int barHeight = metrics::chrome::actionHeight - metrics::chrome::heavyRule;
    const int cellWidth = metrics::chrome::cellWidth;
    const bool stacked = this->barHeight() > metrics::chrome::actionHeight;
    optionsButton->setGeometry(width() - (stacked ? cellWidth : 2 * cellWidth),
                               stacked ? int(metrics::chrome::actionHeight) : 0, cellWidth,
                               barHeight);
    arrangeBar(this, finish, title);
    if (!stacked)
        title->setGeometry(title->x(), 0, qMax(1, optionsButton->x() - 2 * title->x()), barHeight);
    heading->setGeometry(0, this->barHeight(), width(), metrics::list::headerHeight);
    // The pager keeps the bottom, as in Chapters.
    pager->setGeometry(0, height() - metrics::chrome::actionHeight, width(),
                       metrics::chrome::actionHeight);
    optionsPopup->setGeometry(rect());
    arrange();
}

void FieldChooser::hideEvent(QHideEvent *event)
{
    optionsPopup->hide();
    ui::Panel::hideEvent(event);
}
} // namespace kobalt::reader
