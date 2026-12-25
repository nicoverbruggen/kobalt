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
#include <QRegularExpression>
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
    // font, so every firmware uses the bundled one.
    const QFont font = kobalt::ui::chromeFont(metrics::acknowledgments::noticeText);
    setFont(font);
    setTextFont(font);
}

namespace {
// Lines that keep their own row: list items, code comments, fields such as
// "License:" and copyright notices, also after the name of a project.
bool keepsRow(const QString &line)
{
    static const QRegularExpression start(QStringLiteral(
            "^(?:[-*+\u2022]|[(\\[]?(?:[0-9]{1,2}|[A-Za-z]|[ivx]{1,4})[.)\\]])(?:\\s|$)|^(?:%|//)"
            "|^[A-Z][\\w-]*(?: [\\w-]+)?:(?:\\s|$)|^(?:Copyright|\\([cC]\\)|\u00a9)"
            "|^.{1,40}(?:Copyright (?:[(\u00a9]|[0-9])|\\([cC]\\) [0-9])"));
    return start.match(line).hasMatch();
}

bool isTableOrRule(const QString &line)
{
    static const QRegularExpression table(QStringLiteral("\\S\\s{4,}\\S|\\t"));
    static const QRegularExpression word(QStringLiteral("\\w"));
    return table.match(line).hasMatch() || !word.match(line).hasMatch();
}

// Whether the notice broke the line only because the next word did not fit in
// `width` columns. A shorter line ends on purpose, such as a heading.
bool brokenToFit(const QString &line, const QString &next, int width)
{
    static const QRegularExpression notice(QStringLiteral("^(?:Copyright|\\([cC]\\)|\u00a9)"));
    // The ragged edge of most notices stays within this many columns.
    constexpr int slack = 10;
    if (keepsRow(next) || isTableOrRule(line) || isTableOrRule(next))
        return false;
    if (notice.match(line).hasMatch() && !next[0].isLower() && !next[0].isDigit())
        return false;
    return line.size() + 1 + next.section(' ', 0, 0).size() + slack >= width;
}

// Joins the lines that a notice broke for print, one paragraph at a time.
QStringList joinedParagraph(const QStringList &lines)
{
    int width = 0;
    for (const auto &line : lines)
        width = qMax(width, int(line.size()));
    // Shorter blocks are titles and addresses. Longer ones were never broken.
    if (width < 45 || width > 120)
        return lines;
    static const QRegularExpression justified(QStringLiteral("(?<=\\S) {2,3}(?=\\S)"));
    static const QRegularExpression hyphenated(QStringLiteral("\\w-+$"));
    QStringList result{ lines.first() };
    for (int i = 1; i < lines.size(); ++i) {
        if (!brokenToFit(lines[i - 1], lines[i], width)) {
            result.append(lines[i]);
            continue;
        }
        auto &row = result.last();
        if (!hyphenated.match(row).hasMatch())
            row += ' ';
        row += lines[i];
        // Some notices pad words to justify each line.
        row.replace(justified, QStringLiteral(" "));
    }
    return result;
}
} // namespace

QString licenseParagraphs(const QString &notice)
{
    QStringList result, paragraph;
    const auto finish = [&] {
        if (!paragraph.isEmpty())
            result += joinedParagraph(paragraph);
        paragraph.clear();
    };
    for (const auto &line : notice.split('\n')) {
        const auto content = line.trimmed();
        if (content.isEmpty()) {
            finish();
            result.append(QString());
        } else {
            paragraph.append(content);
        }
    }
    finish();
    return result.join('\n');
}

void LicenseText::setText(const QString &text)
{
    // Notices remain unchanged in the resources.
    setPlainText(licenseParagraphs(text));
}
} // namespace kobalt
