#include "settings_font_sheet.h"
#include "support/strings.h"
#include "ui/controls/paging.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/icons.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_content.h"
#include "ui/style/theme.h"
#include "support/qt_compat.h"
#include "support/reading_density.h"
#include "settings/typography.h"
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

QString fontSectionLabel(FontSection section)
{
    switch (section) {
    case FontSection::Recommended:
        return strings::get("reader.recommended_fonts");
    case FontSection::BuiltIn:
        return strings::get("reader.built_in_fonts");
    case FontSection::Supplemental:
        return strings::get("reader.supplemental_fonts");
    case FontSection::Ui:
        return strings::get("reader.ui_fonts");
    case FontSection::Sideloaded:
        return strings::get("reader.sideloaded_fonts");
    case FontSection::International:
        return strings::get("reader.international_supplemental_fonts");
    }
    Q_UNREACHABLE();
}

QVariantList choiceSheetAppearance(QWidget *parent)
{
    return { ui::density(),       ui::textScale(),  ui::iconPx(100),
             ui::interfaceFont(), ui::chromeFont(), parent->palette() };
}

SettingsFontSheet::SettingsFontSheet(QWidget *parent)
    : ui::ModalOverlay(parent), appearance(choiceSheetAppearance(parent))
{
    setDimmed(true);
    auto *rows = card()->rows();
    heading = card()->heading({}, {}, "settingsFontTitle").title;
    section = new ui::ListHeader(card());
    section->setObjectName("settingsFontSection");
    section->setShaded(true);
    section->setFixedHeight(section->sizeHint().height());
    rows->addWidget(section);
    choices = new ui::RadioList(card());
    choices->setObjectName("settingsFontChoices");
    choices->setMinimumRowHeight(metrics::list::oneLine);
    // fit() selects the first page after the entire catalog is available.
    choices->showRows(0, 0);
    rows->addWidget(choices);
    pager = new ui::PagerBar(card(), "settingsFont");
    rows->addWidget(pager);
    pager->onTurn(this, [this](int direction) { showPage(pager->turnTarget(direction)); });
}

bool SettingsFontSheet::accepts(int count) const
{
    return choices->options().size() == count
            && appearance == choiceSheetAppearance(parentWidget());
}

void SettingsFontSheet::configure(const QString &title, const QVector<ReadingFont> &catalog,
                                  const QString &current, const QString &emptyLabel,
                                  bool interfaceFonts, bool sideloadedFirst,
                                  std::function<void(const QString &)> chosen)
{
    setGeometry(parentWidget()->rect());
    heading->setText(title);
    fonts = catalog;
    sortFontSections(fonts, sideloadedFirst);
    int selected = 0;
    for (int index = 0; index < fonts.size(); ++index) {
        const auto &family = fonts[index].family;
        const auto label = family.isEmpty() ? emptyLabel : fontDisplayName(family);
        auto *option = index < choices->options().size()
                ? choices->options()[index]
                : choices->add(QString("settingsFontChoice%1").arg(index), label);
        option->setText(label);
        const bool tooLarge =
                interfaceFonts && !family.isEmpty() && !fitsInterfaceFont(fonts[index]);
        option->setEnabled(!tooLarge);
        option->setDescription(tooLarge ? strings::get("settings.font_too_large") : QString());
        if (family == current)
            selected = index;
    }
    choices->setCurrent(selected);
    choices->chosen = [this, chosen = std::move(chosen)](int index) {
        if (!choices->options()[index]->isEnabled())
            return;
        const auto family = fonts[index].family;
        dismissed();
        chosen(family);
    };
    fit(selected);
}

QString SettingsFontSheet::familyFor(const QWidget *option) const
{
    const auto &rows = choices->options();
    for (int i = 0; i < fonts.size() && i < rows.size(); ++i)
        if (rows[i] == option)
            return fonts[i].family;
    return {};
}

void SettingsFontSheet::release()
{
    choices->chosen = {};
    fonts.clear();
    pages.clear();
}

void SettingsFontSheet::resizeEvent(QResizeEvent *event)
{
    if (!fonts.isEmpty() && size() != fittedSize)
        fit(firstVisible);
    ui::ModalOverlay::resizeEvent(event);
}

void SettingsFontSheet::fit(int row)
{
    fittedSize = size();
    columns = isPhoneScreen(size(), ui::density()) ? 1 : 2;
    choices->setTwoColumns(columns == 2);
    cardWidth = qMin(width() - 2 * metrics::notice::sideClearance,
                     columns * int(metrics::notice::cardWidth));
    rowHeight = choices->rowHeight((cardWidth - 2 * metrics::control::border) / columns);
    auto *header = heading->parentWidget();
    header->ensurePolished();
    const auto margins = card()->rows()->contentsMargins();
    const int overhead = margins.top() + margins.bottom() + header->sizeHint().height()
            + section->height() + pager->height();
    const int perPage = columns
            * qMax(1, (height() - 2 * metrics::notice::sideClearance - overhead) / rowHeight);
    pages.clear();
    int initialPage = 0;
    for (int first = 0; first < fonts.size();) {
        int end = first + 1;
        while (end < fonts.size() && end - first < perPage
               && fontSection(fonts[end]) == fontSection(fonts[first]))
            ++end;
        if (first <= row && row < end)
            initialPage = pages.size();
        pages.append({ first, end - first });
        first = end;
    }
    showPage(initialPage);
}

void SettingsFontSheet::showPage(int page)
{
    if (pages.isEmpty())
        return;
    page = qBound(0, page, int(pages.size()) - 1);
    const auto range = pages[page];
    firstVisible = range.first;
    for (int index = range.first; index < range.first + range.second; ++index) {
        auto *option = choices->options()[index];
        option->setFontPreviewSource(
                ui::fontPreviewSource(fonts[index].family, fonts[index].files));
        auto presentation = option->presentation();
        presentation.opticalLabel = !fonts[index].family.isEmpty();
        option->setPresentation(presentation);
    }
    section->setCaptions(fontSectionLabel(fontSection(fonts[range.first])).toUpper());
    choices->showRows(range.first, range.second);
    choices->setFixedHeight(((range.second + columns - 1) / columns) * rowHeight);
    pager->setPage(page, pages.size());
    card()->fitToWidth(cardWidth);
    centerCard();
}

QString fontChoiceFamily(const QWidget *option)
{
    for (auto *parent = option->parentWidget(); parent; parent = parent->parentWidget())
        if (auto *sheet = dynamic_cast<const SettingsFontSheet *>(parent))
            return sheet->familyFor(option);
    return {};
}
} // namespace kobalt::reader
