#include "support/reading_density.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/icons.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/paging.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "assets/font_catalog.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include <QDir>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include <QApplication>
#include <QVariant>
#include <QPainter>
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QtMath>
#include "check.h"

void checkPagedText(QApplication &app)
{
    kobalt::ui::PagedText definition;
    definition.resize(400, 95);
    definition.show();
    app.processEvents();
    QString paragraphs;
    for (int n = 0; n < 17; ++n)
        paragraphs += "<p style='margin:0;font-size:24px'>MMMM</p>";
    definition.setHtml(paragraphs);
    int completeLines = 0;
    for (int page = 0; page < definition.pages(); ++page) {
        definition.setPage(page);
        const QImage pixels = definition.grab().toImage();
        int inkRows = 0;
        for (int y = 0; y < pixels.height(); ++y) {
            bool ink = false;
            for (int x = 0; x < pixels.width(); ++x)
                ink |= qGray(pixels.pixel(x, y)) < 128;
            if (ink)
                ++inkRows;
            else if (inkRows) {
                require(inkRows >= 15, "Definition page clipped part of a text line");
                ++completeLines;
                inkRows = 0;
            }
        }
        require(inkRows == 0, "Definition text reaches the bottom edge");
    }
    require(completeLines == 17, "Definition paging omitted or repeated a line");
    definition.resize(980, 426);
    QString table = "<table><tr><td>";
    for (int n = 0; n < 40; ++n)
        table += "<p style='margin:0;font-size:36px'>MMMM MMMM</p>";
    table += "</td><td>";
    for (int n = 0; n < 40; ++n)
        table += "<p style='margin:0;font-size:37px;color:#ff0000'>MMMM MMMM</p>";
    table += "</td></tr></table>";
    definition.setHtml(table);
    require(definition.pages() >= 5, "Multi-column definition was compressed into too few pages");
    for (bool secondColumn : { false, true }) {
        int tableLines = 0;
        for (int page = 0; page < definition.pages(); ++page) {
            definition.setPage(page);
            const auto pixels = definition.grab().toImage();
            int inkRows = 0;
            for (int y = 0; y < pixels.height(); ++y) {
                bool ink = false;
                // Separate the columns by ink colour so either can wrap freely.
                for (int x = 0; x < pixels.width(); ++x) {
                    const auto pixel = pixels.pixel(x, y);
                    ink |= secondColumn
                            ? qRed(pixel) > 160 && qGreen(pixel) < 80 && qBlue(pixel) < 80
                            : qRed(pixel) < 128 && qGreen(pixel) < 128 && qBlue(pixel) < 128;
                }
                if (ink)
                    ++inkRows;
                else if (inkRows) {
                    require(inkRows >= 23, "Definition page shrank or clipped its text");
                    ++tableLines;
                    inkRows = 0;
                }
            }
            require(inkRows == 0, "Definition column reaches the bottom edge");
        }
        require(tableLines == 40, "Table pagination omitted or repeated a line");
    }
    {
        QString uneven = "<table><tr><td>";
        for (int line = 0; line < 14; ++line)
            uneven += "<p style='margin:0;font-size:36px;color:#ff0000'>MMMM</p>";
        uneven += "</td><td><p style='margin:0;font-size:36px'>MMMM</p></td></tr>"
                  "<tr><td><p style='margin:0;font-size:36px;color:#00aa00'>MMMM</p></td>"
                  "<td><p style='margin:0;font-size:36px;color:#0000ff'>MMMM</p></td></tr></table>";
        definition.setHtml(uneven);
        int counts[4] = {}, firstRows[4] = { -1, -1, -1, -1 };
        for (int page = 0; page < definition.pages(); ++page) {
            definition.setPage(page);
            const auto pixels = definition.grab().toImage();
            int inkRows[4] = {};
            for (int y = 0; y < pixels.height(); ++y) {
                bool ink[4] = {};
                for (int x = 0; x < pixels.width(); ++x) {
                    const auto pixel = pixels.pixel(x, y);
                    ink[0] |= qRed(pixel) > 160 && qGreen(pixel) < 80 && qBlue(pixel) < 80;
                    ink[1] |= qRed(pixel) < 80 && qGreen(pixel) < 80 && qBlue(pixel) < 80;
                    ink[2] |= qRed(pixel) < 80 && qGreen(pixel) > 120 && qBlue(pixel) < 80;
                    ink[3] |= qRed(pixel) < 80 && qGreen(pixel) < 80 && qBlue(pixel) > 160;
                }
                for (int color = 0; color < 4; ++color) {
                    if (ink[color]) {
                        if (firstRows[color] < 0)
                            firstRows[color] = page * pixels.height() + y;
                        ++inkRows[color];
                    } else if (inkRows[color]) {
                        require(inkRows[color] >= 23, "Uneven table clipped a line");
                        ++counts[color];
                        inkRows[color] = 0;
                    }
                }
            }
            for (int color = 0; color < 4; ++color)
                require(inkRows[color] == 0, "Uneven table reaches the page edge");
        }
        require(counts[0] == 14 && counts[1] == 1 && counts[2] == 1 && counts[3] == 1,
                "Uneven table lost or repeated a line");
        require(firstRows[2] == firstRows[3],
                "A table cell acquired a page break from its neighbor");
        definition.setHtml(table);
    }
    const int portraitPages = definition.pages();
    definition.resize(1100, 600);
    app.processEvents();
    definition.resize(980, 426);
    app.processEvents();
    require(definition.pages() == portraitPages,
            "Resizing retained obsolete definition page breaks");
    {
        const QString list = "<ol style='margin:0;font-size:36px'>"
                             "<li style='margin:0'>MMMM</li><li style='margin:0'>MMMM</li>"
                             "<li style='margin:0 0 12px 0'>MMMM</li><li style='margin:0'>"
                + QString("MMMM ").repeated(32) + "</li><li style='margin:0'>MMMM</li></ol>";
        kobalt::ui::PagedDocument continuous;
        continuous.setDefaultFont(kobalt::ui::interfaceFont(36));
        continuous.setDocumentMargin(0);
        auto option = continuous.defaultTextOption();
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        continuous.setDefaultTextOption(option);
        continuous.setHtml(list);
        const int margin = kobalt::ui::metrics::acknowledgments::textMargin;
        const int width = 400;
        continuous.setTextWidth(width - 2 * margin);
        continuous.size();
        QVector<QTextBlock> items;
        for (auto block = continuous.begin(); block.isValid(); block = block.next())
            if (block.text().startsWith("MMMM"))
                items.append(block);
        require(items.size() == 5 && items[3].layout()->lineCount() > 1,
                "List fixture did not wrap its fourth item");
        const auto first = items[2].layout()->lineAt(0);
        const qreal firstBottom = items[2].layout()->position().y() + first.y() + first.height();
        const qreal secondTop =
                items[3].layout()->position().y() + items[3].layout()->lineAt(0).y();
        // Put the page boundary inside the margin, so neither adjacent line
        // crosses it. A later wrapped line must not jump back to that boundary.
        const int pageHeight = qRound((firstBottom + secondTop) / 2);
        require(firstBottom < pageHeight && pageHeight < secondTop,
                "List fixture lacks a margin-only page crossing");
        auto lines = [](const QImage &pixels) {
            int count = 0, inkRows = 0;
            for (int y = 0; y < pixels.height(); ++y) {
                bool ink = false;
                for (int x = 0; x < pixels.width(); ++x)
                    ink |= qGray(pixels.pixel(x, y)) < 128;
                if (ink)
                    ++inkRows;
                else if (inkRows) {
                    require(inkRows >= 23 && inkRows <= 32,
                            "Wrapped list line was clipped or overlapped");
                    ++count;
                    inkRows = 0;
                }
            }
            require(inkRows == 0, "Wrapped list reaches the page edge");
            return count;
        };
        QImage reference(width, qCeil(continuous.size().height()) + 2 * margin,
                         QImage::Format_RGB32);
        reference.fill(Qt::white);
        {
            QPainter painter(&reference);
            painter.translate(margin, margin);
            QAbstractTextDocumentLayout::PaintContext context;
            context.palette = definition.palette();
            continuous.documentLayout()->draw(&painter, context);
        }
        const int expected = lines(reference);
        auto checkList = [&] {
            int count = 0;
            for (int page = 0; page < definition.pages(); ++page) {
                definition.setPage(page);
                count += lines(definition.grab().toImage());
            }
            require(count == expected,
                    "Margin-only page crossing lost or repeated wrapped list lines");
        };
        definition.resize(width, pageHeight + 2 * margin);
        app.processEvents();
        definition.setHtml(list);
        checkList();
        definition.resize(width, pageHeight + 2 * margin + 17);
        app.processEvents();
        checkList();
        definition.resize(width, pageHeight + 2 * margin);
        app.processEvents();
        checkList();
    }
    definition.hide();
    for (const bool dark : { false, true }) {
        for (const auto alignment : { Qt::AlignLeft, Qt::AlignHCenter }) {
            QWidget host;
            kobalt::ui::WidgetTheme::setDark(&host, dark);
            kobalt::ui::styleRoot(&host);
            kobalt::ui::Button button("Get", &host);
            button.resize(220, 66);
            button.setPalette(kobalt::ui::readerPalette(button.palette(), dark));
            button.setContentAlignment(alignment);
            kobalt::ui::setLook(&button, kobalt::ui::looks::outlined().size(34).padded(0));
            QPixmap glyph(28, 28);
            glyph.fill(Qt::magenta);
            button.setIcon(QIcon(glyph));
            button.setIconSize(glyph.size());
            button.show();
            app.processEvents();
            const auto image = button.grab().toImage();
            QRect iconInk, textInk;
            for (int y = 4; y < image.height() - 4; ++y)
                for (int x = 4; x < image.width() - 4; ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (pixel == QColor(Qt::magenta))
                        iconInk |= QRect(x, y, 1, 1);
                    else if (dark ? qGray(pixel.rgb()) > 192 : qGray(pixel.rgb()) < 64)
                        textInk |= QRect(x, y, 1, 1);
                }
            if (qEnvironmentVariableIsSet("KOBALT_DICTIONARY_CONTROLS_CAPTURE")) {
                const auto path = qEnvironmentVariable("KOBALT_DICTIONARY_CONTROLS_CAPTURE");
                QDir().mkpath(path);
                image.save(path + QString("/button-%1-%2.png").arg(dark).arg(int(alignment)));
            }
            require(!iconInk.isEmpty() && !textInk.isEmpty()
                            && textInk.left() - iconInk.right() >= 8,
                    "Shared button icon and text overlap or lack a horizontal gap");
            require(qAbs(iconInk.center().y() - textInk.center().y()) <= 2
                            && qAbs(textInk.center().y() - button.rect().center().y()) <= 2,
                    "Shared button text and icon are not vertically centered");
            require(alignment == Qt::AlignLeft
                            ? qAbs(iconInk.left() - kobalt::ui::px(24)) <= 1
                            : qAbs((iconInk | textInk).center().x() - button.rect().center().x())
                                    <= 3,
                    "Shared button does not honor its horizontal content alignment");
        }
    }
}
