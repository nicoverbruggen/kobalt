#include "page_labels.h"
#include "strings.h"

namespace kobalt {
QString screenLabel(const QString &label, bool useScreens)
{
    return useScreens && !label.isEmpty() ? strings::get("reader.screen_number").arg(label) : label;
}

QString remainingScreenUnit(int count, bool useScreens)
{
    if (useScreens)
        return strings::get(count == 1 ? "stats.screen_left" : "stats.screens_left");
    return strings::get(count == 1 ? "stats.page_left" : "stats.pages_left");
}

static QString romanPage(int page)
{
    QString result;

    static constexpr struct
    {
        int value;
        const char *digits;
    } numerals[] = { { 1000, "m" }, { 900, "cm" }, { 500, "d" }, { 400, "cd" }, { 100, "c" },
                     { 90, "xc" },  { 50, "l" },   { 40, "xl" }, { 10, "x" },   { 9, "ix" },
                     { 5, "v" },    { 4, "iv" },   { 1, "i" } };

    for (const auto &numeral : numerals)
        while (page >= numeral.value) {
            result += QLatin1String(numeral.digits);
            page -= numeral.value;
        }
    return result;
}

const QStringList &secondaryNumberStyles()
{
    static const QStringList styles{ "upper_roman", "roman", "arabic", "letters", "prefixed" };
    return styles;
}

QString bookPageLabel(int page, int firstMain, int lastMain, const QString &style)
{
    if (page < 0)
        return {};
    if (page >= firstMain && page <= lastMain)
        return QString::number(page - firstMain + 1);
    const bool front = page < firstMain;
    int number = front ? page + 1 : page - lastMain;
    if (style == "arabic")
        return QString::number(number);
    if (style == "prefixed")
        return (front ? QStringLiteral("F") : QStringLiteral("B")) + QString::number(number);
    if (style == "letters") {
        QString label;
        while (number > 0) {
            --number;
            label.prepend(QChar('a' + number % 26));
            number /= 26;
        }
        return label;
    }
    const auto roman = romanPage(number);
    return style == "roman" ? roman : roman.toUpper();
}
} // namespace kobalt
