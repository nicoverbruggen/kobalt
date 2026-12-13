#include "ui/controls/paged_text.h"
#include "license_text.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paging.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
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
} // namespace kobalt
