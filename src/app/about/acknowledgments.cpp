#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/text.h"
#include "ui/controls/rows.h"
#include "ui/controls/paging.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "acknowledgments.h"
#include "ui/style/metrics.h"
#include "ui/panel_timing.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QResizeEvent>

namespace kobalt {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;

namespace {
QString groupTitle(const QString &id)
{
    if (id == "kobalt")
        return strings::get("acknowledgments.group_kobalt");
    if (id == "engine")
        return strings::get("acknowledgments.group_engine");
    if (id == "nickel")
        return strings::get("acknowledgments.group_nickel");
    if (id == "fonts")
        return strings::get("acknowledgments.group_fonts");
    if (id == "icons")
        return strings::get("acknowledgments.group_icons");
    if (id == "author")
        return strings::get("acknowledgments.group_author");
    return id;
}
} // namespace

LicenseText::LicenseText(QWidget *parent) : ui::PagedText(parent)
{
    setObjectName("licenseText");
    // License text is laid out in columns. Firmware 4 ships no fixed-width
    // font, so every firmware uses the bundled one. At this size most notices
    // keep their own line breaks.
    const QFont font = kobalt::ui::chromeFont(metrics::acknowledgments::noticeText);
    setFont(font);
    setTextFont(font);
}

void LicenseText::setText(const QString &text)
{
    // Notices remain unchanged in the resources. Remove print-layout indentation
    // only for display so headings and wrapped lines share the left margin.
    auto lines = text.split('\n');
    for (auto &line : lines) {
        int first = 0;
        while (first < line.size() && (line[first] == ' ' || line[first] == '\t'))
            ++first;
        line.remove(0, first);
    }
    setPlainText(lines.join('\n'));
}

class Acknowledgments::ProjectRow final : public ui::ListRow
{
public:
    using ui::ListRow::ListRow;

    int entry() const { return index; }

    void setEntry(int next)
    {
        if (index == next)
            return;
        index = next;
        // A reused row refreshes its label styles before receiving the new text.
        QEvent event(ui::WidgetTraits::changeEventType());
        QCoreApplication::sendEvent(this, &event);
    }

private:
    int index = -1;
};

Acknowledgments::Acknowledgments(QWidget *parent) : QFrame(parent)
{
    setObjectName("acknowledgments");
    setAutoFillBackground(true);
    QFile file(":/kobalt/acknowledgments.json");
    if (file.open(QIODevice::ReadOnly))
        entries = QJsonDocument::fromJson(file.readAll()).array();
    back = new ui::CellButton(ui::ControlIcon::Back, this, chrome::backIcon);
    back->setObjectName("acknowledgmentsBack");
    back->setRule(Qt::RightEdge);
    back->setAccessibleName(strings::get("common.back"));
    title = new ui::PageHeading(QString(), this);
    title->setObjectName("acknowledgmentsTitle");
    title->setTextFormat(Qt::PlainText);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
    section = new ui::InterfaceLabel(this);
    section->setObjectName("acknowledgmentsSection");
    ui::captionLabel(section);
    detail = new ui::InterfaceLabel(this);
    detail->setObjectName("acknowledgmentsDetail");
    ui::captionLabel(detail);
    detail->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // The GNU GPL and AGPL ask an interactive program to state its license and
    // that it has no warranty. The Kobalt entry below holds the license texts.
    intro = new ui::InterfaceLabel(
            strings::get(
                    "acknowledgments.kobalt_is_distributed_under_the_gnu_agpl_v3_without_any_warranty")
                    + ' '
                    + strings::get(
                            "acknowledgments.thanks_to_the_open_source_projects_that_make_this_reader_possible"),
            this);
    description = new ui::InterfaceLabel(this);
    description->setObjectName("licenseDescription");
    for (auto *label : { intro, description }) {
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
    }
    ui::setTreeLook(intro, ui::looks::font(chrome::descriptionText).transparent().captionInk());
    ui::setTreeLook(description, ui::looks::font(chrome::labelText).transparent());
    version = new ui::InterfaceLabel(this);
    version->setObjectName("licenseVersion");
    ui::captionLabel(version);
    license = new ui::InterfaceLabel(this);
    license->setObjectName("licenseName");
    ui::captionLabel(license);
    url = new ui::InterfaceLabel(this);
    url->setObjectName("licenseUrl");
    url->setTextFormat(Qt::PlainText);
    ui::setTreeLook(url, ui::looks::caption(chrome::numberText));
    text = new LicenseText(this);
    pager = new ui::PagerBar(this, "acknowledgments");
    connect(back, &QPushButton::clicked, this, &Acknowledgments::goBack);
    pager->onTurn(this, [this](int direction) { turnPage(direction); });
}

void Acknowledgments::goBack()
{
    if (entry >= 0) {
        entry = -1;
        redraw();
    } else if (finished) {
        finished();
    }
}

void Acknowledgments::open()
{
    entry = -1;
    listPage = 0;
    listEntry = 0;
    redraw();
    show();
    raise();
}

void Acknowledgments::select(int index)
{
    ui::PanelTiming timing("licence");
    entry = index;
    const auto item = entries.at(index).toObject();
    const auto notices = item.value("notices").toArray();
    QString body;
    for (const auto &notice : notices) {
        QFile file(":/kobalt/notices/" + notice.toString());
        // Name each notice only when a project has several.
        if (!body.isEmpty())
            body += "\n\n";
        if (notices.size() > 1)
            body += notice.toString() + "\n\n";
        body += file.open(QIODevice::ReadOnly)
                ? QString::fromUtf8(file.readAll()).trimmed()
                : strings::get("acknowledgments.license_text_is_unavailable");
    }
    description->setText(item.value("description").toString());
    version->setText(item.value("version").toString());
    license->setText(item.value("license").toString());
    url->setText(item.value("url").toString());
    text->setText(body);
    redraw();
    timing.field("chars", body.size());
    timing.finish(this);
}

void Acknowledgments::resizeEvent(QResizeEvent *)
{
    if (entry < 0)
        listPage = -1;
    redraw();
}

void Acknowledgments::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event);
    QPainter painter(this);
    ui::paintHeaderRules(painter, this);
    painter.fillRect(0, divider, width(), metrics::control::border, ui::dividerColor(this));
}

void Acknowledgments::turnPage(int direction)
{
    if (entry >= 0) {
        const int count = text->pages();
        text->setPage(qBound(0, text->page() + direction, count - 1));
        pager->setPage(text->page(), count);
    } else {
        listPage = pager->turnTarget(direction);
        redraw(true);
    }
}

void Acknowledgments::redraw(bool paging)
{
    const bool reading = entry >= 0;
    const int textWidth = qMax(1, width() - 2 * chrome::inset),
              captionHeight = chrome::statusHeight - metrics::control::border;
    back->setGeometry(0, chrome::statusHeight, chrome::cellWidth,
                      chrome::actionHeight - chrome::heavyRule);
    title->setGeometry(chrome::cellWidth + chrome::inset, chrome::statusHeight,
                       qMax(1, width() - chrome::cellWidth - 2 * chrome::inset),
                       chrome::actionHeight - chrome::heavyRule);
    section->setGeometry(chrome::inset, 0, textWidth / 2, captionHeight);
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    const auto item = reading ? entries.at(entry).toObject() : QJsonObject();
    title->setText(ui::elideInterfaceText(reading ? item.value("name").toString()
                                                  : strings::get("acknowledgments.acknowledgments"),
                                          title->font(), title->width()));
    section->setText(reading ? strings::get("acknowledgments.acknowledgments")
                             : strings::get("settings.about"));
    // A long license list ends with an ellipsis after the section caption.
    // The body below repeats it in full.
    const int sectionWidth = ui::interfaceTextWidth(section->text(), section->font());
    const int detailLeft = chrome::inset + sectionWidth + metrics::acknowledgments::captionGap;
    detail->setGeometry(detailLeft, 0, qMax(1, width() - chrome::inset - detailLeft),
                        captionHeight);
    detail->setText(ui::elideInterfaceText(
            reading ? item.value("license").toString()
                    : strings::get("acknowledgments.projects").arg(entries.size()),
            detail->font(), detail->width()));
    int count = 1;
    if (reading) {
        int y = chrome::headerHeight() + chrome::blockTop;
        description->setGeometry(chrome::inset, y, textWidth,
                                 description->heightForWidth(textWidth));
        y = description->geometry().bottom() + 1 + chrome::textGap;
        const int captionLine = ui::interfaceLineHeight(ui::captionFont()) + chrome::textGap;
        const int versionWidth = version->text().isEmpty()
                ? 0
                : qMin(textWidth / 2, ui::interfaceTextWidth(version->text(), ui::captionFont()));
        version->setGeometry(chrome::inset, y, versionWidth, captionLine);
        const int licenseLeft = chrome::inset
                + (versionWidth ? versionWidth + metrics::acknowledgments::captionGap : 0);
        license->setGeometry(licenseLeft, y, qMax(1, width() - chrome::inset - licenseLeft),
                             captionLine);
        y += captionLine;
        url->setGeometry(chrome::inset, y, textWidth,
                         ui::interfaceLineHeight(ui::chromeFont(chrome::numberText))
                                 + chrome::textGap);
        divider = url->geometry().bottom() + 1 + chrome::blockTop;
        // The document supplies its own margin; line its text up with the inset.
        const int margin = metrics::acknowledgments::textMargin;
        const int top = divider + metrics::control::border + chrome::blockTop - margin;
        const int side = chrome::inset - margin;
        text->setMargins({ margin, margin, margin, margin });
        text->fitWithPager({ side, top, qMax(1, width() - 2 * side), qMax(1, height() - top) },
                           chrome::actionHeight);
        count = text->pages();
    } else {
        intro->setGeometry(chrome::inset, chrome::headerHeight() + chrome::blockTop, textWidth,
                           intro->heightForWidth(textWidth));
        divider = intro->geometry().bottom() + 1 + chrome::blockTop;
    }
    intro->setVisible(!reading);
    for (auto *label : { static_cast<QWidget *>(description), static_cast<QWidget *>(version),
                         static_cast<QWidget *>(license), static_cast<QWidget *>(url),
                         static_cast<QWidget *>(text) })
        label->setVisible(reading);
    const int rowsTop = divider + metrics::control::border;
    // Page the list by height. A group heading always has a row below it, and
    // a group that continues on the next page repeats its heading there.
    listPages.clear();
    const int available = qMax<int>(metrics::list::headerHeight + metrics::list::twoLines,
                                    height() - rowsTop - chrome::actionHeight);
    QVector<int> current;
    QString group;
    int used = 0;
    for (int index = 0; index < entries.size(); ++index) {
        const auto next = entries.at(index).toObject().value("group").toString();
        const int need =
                (next != group ? metrics::list::headerHeight : 0) + metrics::list::twoLines;
        if (!current.isEmpty() && used + need > available) {
            listPages.append(current);
            current.clear();
            used = 0;
        }
        if (next != group || current.isEmpty()) {
            current.append(-1);
            used += metrics::list::headerHeight;
        }
        current.append(index);
        used += metrics::list::twoLines;
        group = next;
    }
    if (!current.isEmpty())
        listPages.append(current);
    if (listPage < 0) {
        listPage = 0;
        for (int i = 0; i < listPages.size(); ++i)
            if (listPages.at(i).contains(listEntry))
                listPage = i;
    }
    if (!reading) {
        count = qMax(1, int(listPages.size()));
        listPage = qBound(0, listPage, count - 1);
    }
    const auto shown = reading || listPages.isEmpty() ? QVector<int>() : listPages.at(listPage);
    for (int index : shown)
        if (index >= 0) {
            listEntry = index;
            break;
        }
    int rowCount = 0, headingCount = 0;
    for (int index : shown)
        ++(index < 0 ? headingCount : rowCount);
    while (rows.size() < rowCount) {
        auto *button = new ProjectRow(this);
        rows.append(button);
        connect(button, &QPushButton::clicked, this, [this, button] { select(button->entry()); });
    }
    while (headings.size() < headingCount) {
        auto *heading = new ui::ListHeader(this);
        headings.append(heading);
    }
    int y = rowsTop, row = 0, heading = 0;
    for (int i = 0; i < shown.size(); ++i) {
        const int index = shown.at(i);
        // A heading takes the group of the entry after it.
        const auto project = entries.at(index >= 0 ? index : shown.at(i + 1)).toObject();
        if (index < 0) {
            auto *label = headings.at(heading++);
            label->leftLabel()->setObjectName("acknowledgmentsGroup_"
                                              + project.value("group").toString());
            label->setCaptions(groupTitle(project.value("group").toString()));
            label->setGeometry(0, y, width(), metrics::list::headerHeight);
            label->show();
            y += metrics::list::headerHeight;
            continue;
        }
        auto *button = rows.at(row++);
        button->setObjectName(QString("acknowledgment%1").arg(index));
        button->setEntry(index);
        button->setTitle(project.value("name").toString());
        button->setCaption(project.value("license").toString());
        button->setAccessory(ui::ListRow::Chevron{});
        button->setGeometry(0, y, width(), metrics::list::twoLines);
        button->show();
        button->update();
        y += metrics::list::twoLines;
    }
    for (; row < rows.size(); ++row)
        rows.at(row)->hide();
    for (; heading < headings.size(); ++heading)
        headings.at(heading)->hide();
    pager->setPage(reading ? text->page() : listPage, count, {}, !reading);
    if (!reading)
        pager->setBlankArea({ chrome::inset, y, width() - 2 * chrome::inset, pager->y() - y });
    if (reading)
        text->update();
    if (!paging)
        update();
}
} // namespace kobalt
