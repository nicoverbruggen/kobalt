#pragma once
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QWidget>

namespace kobalt {
// A caption with an optional percentage, a large figure with its unit, and one
// grey line of detail. A short screen adds the word total as a second line.
class StatsCell : public QWidget
{
public:
    StatsCell(QWidget *parent, const QString &prefix, const QString &title, bool compact = false);

    QLabel *caption, *percent, *figure, *unit, *detail;

    static int compactHeight();

    // A short detail replaces the full one when only the short one fits on a line.
    void set(const QString &value, const QString &unitText, const QString &detailText,
             const QString &percentText = {}, const QString &shortDetail = {},
             const QString &extraLine = {});

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    const bool compact;
    QString unitValue, detailValue, shortValue, extraValue;

    static int compactShift();

    void arrange();

    // A detail that does not fit breaks at the space that gives the most even
    // lines, so "≈ 12 h 45 min left" never leaves one word alone. Without such
    // a space, the first line takes what fits and the second line shortens.
    static QString twoLines(const QFont &metrics, const QString &text, int width);
};
} // namespace kobalt
