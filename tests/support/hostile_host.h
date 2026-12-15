#pragma once
#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QWidget>
#include "ui/style/look.h"

namespace kobalt::test {
// The hostile-host gallery mode makes the desktop host behave like Nickel, so
// that host styling which leaks into Kobalt shows on the Mac. Kobalt must look
// the same with it as without it; see doc/validation/gallery.md.
//
// The sheet imitates the shapes of the rules in Nickel's application sheet on
// firmware 4 and 6, with values that no Kobalt look uses: odd colors, a serif
// family, italics and other sizes. Nickel marks its dark windows with the
// darkMode property; the dark rule also matches Kobalt's own reader_dark, so
// it reaches every dark Kobalt window. Nickel names fonts only for check
// boxes, radio buttons and its own classes, so the label rule names none.
inline QString hostileHostSheet()
{
    // Every rule reaches only Kobalt's windows. The desktop window around the
    // reader stands in for no Kobo widget, and its layout sets the preview
    // scale that test input goes through.
    const auto rule = [](const QStringList &selectors, const QString &body) {
        QStringList scoped;
        for (const auto &selector : selectors)
            scoped << QStringLiteral("*[kobalt_style_root=\"true\"] ") + selector;
        return scoped.join(',') + QStringLiteral(" { ") + body + QStringLiteral(" }");
    };
    return QStringList{
        QStringLiteral("*[kobalt_style_root=\"true\"] { background-color: #e040a0; }"),
        rule({ "*" }, "background-color: #e040a0;"),
        rule({ "*[darkMode=true] *", "*[reader_dark=true] *" },
             "color: #20c060; background-color: #2040d0;"),
        QStringLiteral("*[kobalt_style_root=\"true\"][reader_dark=true] * {"
                       " color: #20c060; background-color: #2040d0; }"),
        rule({ "QCheckBox" }, "font-family: \"Noto Serif\"; font-style: italic; font-size: 41px;"),
        rule({ "QRadioButton" },
             "font-family: \"Noto Serif\"; font-style: italic; font-size: 37px;"),
        rule({ "QSlider" }, "background-color: #e0c020; min-height: 90px; max-height: 90px;"),
        rule({ "QSlider::groove:horizontal" },
             "margin-left: 10px; margin-right: 10px; height: 1px; background-color: #ff2000;"),
        rule({ "QLineEdit" },
             "background-color: #ffb0b0; color: #a000a0; placeholder-text-color: #00a0a0;"),
        rule({ "QScrollBar" }, "background-color: #40e0e0; width: 31px;"),
        rule({ "QLabel[enabled=\"true\"]" }, "color: #c06000; background-color: #f0f040;"),
        rule({ "QLabel[enabled=\"false\"]" }, "color: #6000c0;"),
    }
            .join(QString());
}

// Kobo's Qt multiplies a widget's pixel-size font by the application property
// "fontScale" each time a style sheet resolves that font: at polish, and when
// a widget under a style sheet takes a new font (Large Print Mode; see
// updateStyleSheetFont in kobuild's nickel-qt6 qtbase patch). Stock Qt ignores
// the property. This filter applies it after the sheet has resolved the font,
// which is when Qt sends the font change. A sheet rule that names a size wins
// over the scaled size when Qt resolves the font again, which Kobo's Qt
// scales instead; the emulation misses only that case. Kobalt's hold clears
// the property while its windows are open, and then nothing is scaled.
class HostileFontScale final : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() != QEvent::FontChange || scaling || !object->isWidgetType())
            return false;
        auto *widget = static_cast<QWidget *>(object);
        const auto scale = qApp->property("fontScale");
        // Only Kobalt's widgets: the desktop window around the reader stands in
        // for no Kobo widget, and its size sets the preview scale that input
        // goes through.
        if (!scale.isValid() || !widget->testAttribute(Qt::WA_StyleSheet) || !ui::styled(widget))
            return false;
        auto font = widget->font();
        if (font.pixelSize() <= 0)
            return false;
        font.setPixelSize(qRound(font.pixelSize() * scale.toFloat()));
        scaling = true;
        widget->setFont(font);
        scaling = false;
        return false;
    }

private:
    bool scaling = false;
};

// Installs the sheet, Large Print Mode at 150% and the scaling, before any
// widget exists.
inline void installHostileHost(QApplication &app)
{
    app.setProperty("fontScale", 1.5f);
    app.installEventFilter(new HostileFontScale(&app));
    app.setStyleSheet(hostileHostSheet());
}

// Compares hostile captures with the normal captures in `reference`, file by
// file. For each capture that differs, writes the hostile capture with the
// differing pixels in red to `differences/` under `hostile`. Returns one line
// per problem; none means every capture matched.
inline QStringList hostileDifferences(const QString &reference, const QString &hostile,
                                      const QJsonArray &captures)
{
    QFile record(reference + "/manifest.json");
    if (!record.open(QIODevice::ReadOnly))
        return { "No normal gallery in " + reference
                 + ". Capture it from the same tree with the same selection first." };
    QHash<QString, QString> sums;
    for (const auto &value : QJsonDocument::fromJson(record.readAll()).object()["images"].toArray())
        sums.insert(value.toObject()["file"].toString(), value.toObject()["sha256"].toString());
    QStringList problems;
    const auto differences = hostile + "/differences";
    for (const auto &value : captures) {
        const auto file = value.toObject()["file"].toString();
        if (!sums.contains(file)) {
            problems.append(file + ": no normal capture");
            continue;
        }
        if (sums.take(file) == value.toObject()["sha256"].toString())
            continue;
        const QImage normal = QImage(reference + '/' + file).convertToFormat(QImage::Format_ARGB32);
        QImage marked = QImage(hostile + '/' + file).convertToFormat(QImage::Format_ARGB32);
        if (normal.size() != marked.size()) {
            problems.append(QStringLiteral("%1: %2x%3 instead of %4x%5")
                                    .arg(file)
                                    .arg(marked.width())
                                    .arg(marked.height())
                                    .arg(normal.width())
                                    .arg(normal.height()));
            continue;
        }
        QRect bounds;
        qsizetype count = 0;
        for (int y = 0; y < marked.height(); ++y) {
            const auto *expected = reinterpret_cast<const QRgb *>(normal.constScanLine(y));
            auto *line = reinterpret_cast<QRgb *>(marked.scanLine(y));
            for (int x = 0; x < marked.width(); ++x) {
                if (line[x] == expected[x]) {
                    // Fade the matching pixels, so the red ones stand out.
                    const int gray = 160 + qGray(line[x]) * 95 / 255;
                    line[x] = qRgb(gray, gray, gray);
                    continue;
                }
                line[x] = qRgb(255, 0, 0);
                bounds |= QRect(x, y, 1, 1);
                ++count;
            }
        }
        QDir().mkpath(differences);
        marked.save(differences + '/' + file);
        problems.append(QStringLiteral("%1: %2 pixels differ in %3,%4 %5x%6")
                                .arg(file)
                                .arg(count)
                                .arg(bounds.x())
                                .arg(bounds.y())
                                .arg(bounds.width())
                                .arg(bounds.height()));
    }
    for (auto it = sums.cbegin(); it != sums.cend(); ++it)
        problems.append(it.key() + ": no hostile capture");
    return problems;
}
} // namespace kobalt::test
