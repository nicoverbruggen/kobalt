#pragma once
#include <QStringList>
#include <functional>

namespace kobalt {
// Names a page, counted from the first page of the book, as Chapters does.
using PageLabel = std::function<QString(int page)>;

// The publisher's label comes first. Without `label` the page counts from the first page.
inline QString locationPageLabel(int page, const QString &printed, const PageLabel &label)
{
    if (!printed.isEmpty())
        return printed;
    if (label)
        return label(page);
    return page >= 0 ? QString::number(page + 1) : QString();
}

QString screenLabel(const QString &label, bool useScreens);
QString remainingScreenUnit(int count, bool useScreens);

inline constexpr auto secondaryNumberKey = "secondary_page_numbers";
const QStringList &secondaryNumberStyles();
QString bookPageLabel(int page, int firstMain, int lastMain, const QString &style = {});
} // namespace kobalt
