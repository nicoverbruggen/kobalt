#include "support/reading_density.h"
#include "ui/controls/text.h"
#include "ui/controls/options/radio_list.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/theme.h"
#include "app/reader/settings/appearance_preview.h"
#include "ui/style/qt_font.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include <QLabel>
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/paged_text.h"
#include "app/reader/navigation/link_panel.h"
#include "hosts/kobo/display/keyboard_refresh.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/reader/activity/stats_cell.h"
#include "support/strings.h"
#include "app/reader/navigation/chapter_contents.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"
#include "../../../ui/paint_observers.h"

// On a phone, a unit that cannot stand beside a large figure moves below it
// instead of shortening to one letter.
static void checkNarrowStatsCell()
{
    using namespace kobalt;
    namespace chapters = ui::metrics::chapters;
    QWidget host;
    ui::styleRoot(&host);
    StatsCell cell(&host, "narrow", "Book");
    host.show();
    const auto unitFont = ui::interfaceFont(chapters::unitText);
    const auto unit = strings::get("stats.pages_left");
    const auto word = unit.section(' ', 0, 0);
    const QString figure = "6725", detail = "14:28";
    cell.set(figure, unit, detail);
    cell.resize(2 * ui::metrics::chrome::inset + chapters::unitGap
                        + ui::interfaceTextWidth(figure, ui::brandFont(chapters::figureText))
                        + ui::interfaceTextWidth(word, unitFont) - ui::px(8),
                chapters::cellHeight);
    QApplication::processEvents();
    require(cell.unit->text().isEmpty() && cell.detail->text() == unit + '\n' + detail,
            "A narrow Stats cell shortened the unit of a large figure");
    cell.resize(1000, chapters::cellHeight);
    QApplication::processEvents();
    require(cell.unit->text() == unit && cell.detail->text() == detail,
            "A wide Stats cell moved the unit below its figure");
}

// At 125% text, a unit on two lines does not reach the caption above it.
static void checkLargeTextStatsCell()
{
    using namespace kobalt;
    namespace chapters = ui::metrics::chapters;
    const qreal scale = ui::textScale();
    ui::setTextScale(1.25);
    {
        QWidget host;
        ui::styleRoot(&host);
        StatsCell cell(&host, "large", "Time read");
        host.show();
        // Book Activity on a six-inch screen in landscape. Its detail needs both lines below.
        cell.resize(ui::px(241), chapters::cellHeight);
        cell.set("28", strings::get("activity.hours_minutes_unit").arg(32), "Started 12 Oct 2026");
        require(cell.unit->text().contains('\n')
                        && cell.unit->y() > cell.caption->geometry().bottom()
                        && cell.unit->geometry().bottom() < cell.detail->y(),
                "The time read touches its caption or the line below");
        // Stats for a long book in portrait.
        cell.resize(ui::px(301), chapters::cellHeight);
        const auto unit = strings::get("stats.pages_left");
        cell.set("4855", unit, "14:28");
        require(cell.unit->text().isEmpty() && cell.detail->text() == unit + "\n14:28",
                "The pages left break into two lines that touch the percentage");
    }
    ui::setTextScale(scale);
}

// On a last page with a few thin bars, the first and last numbers do not run together.
static void checkFewLastBars()
{
    using namespace kobalt;
    namespace chapters = ui::metrics::chapters;
    QWidget host;
    ui::styleRoot(&host);
    host.setFont(ui::interfaceFont());
    ChapterGraph graph(&host);
    graph.resize(1072, chapters::graphHeight);
    graph.setDense(true);
    host.resize(graph.size());
    host.show();
    graph.open();
    QVector<ChapterLink> many;
    const auto add = [&](int count) {
        for (int i = 0; i < count; ++i)
            many.append({ QString::number(many.size()), QString::number(many.size()),
                          int(many.size()), 0, 1000 });
        graph.setData(many, {}, true, {});
    };
    while (graph.graphPages() < 2)
        add(1);
    add(6);
    graph.findChild<QPushButton *>("graphNext")->click();
    QApplication::processEvents();
    auto *bars = graph.findChild<QWidget *>("chapterBars");
    QImage image(bars->size(), QImage::Format_RGB32);
    bars->render(&image);
    const int below = int(chapters::barsHeight) + chapters::numberTop;
    int first = -1, last = -1;
    for (int x = 0; x < image.width(); ++x)
        for (int y = below; y < image.height(); ++y)
            if (qGray(image.pixel(x, y)) < 200) {
                first = first < 0 ? x : first;
                last = x;
            }
    const int digits = ui::interfaceTextWidth(QString::number(many.size()), ui::captionFont());
    int widest = 0, gap = 0;
    for (int x = first; first >= 0 && x <= last; ++x) {
        bool ink = false;
        for (int y = below; y < image.height(); ++y)
            ink |= qGray(image.pixel(x, y)) < 200;
        gap = ink ? 0 : gap + 1;
        widest = qMax(widest, gap);
    }
    require(first >= 0 && (last - first < digits || widest >= int(chapters::tickHeight)),
            "The first and last chapter numbers of a short page run together");
}

void checkChapterGraph()
{
    checkNarrowStatsCell();
    checkLargeTextStatsCell();
    checkFewLastBars();
    {
        namespace chapterMetrics = kobalt::ui::metrics::chapters;
        namespace chrome = kobalt::ui::metrics::chrome;
        using kobalt::strings::get;
        QWidget host;
        host.resize(1072, 1448);
        // Match the font inherited from the production Reader window.
        host.setFont(kobalt::ui::interfaceFont());
        kobalt::ui::styleRoot(&host);
        kobalt::ChapterGraph graph(&host);
        graph.resize(1072, chapterMetrics::graphHeight);
        host.show();
        graph.open();
        QApplication::processEvents();
        auto *message = graph.findChild<QLabel *>("graphMessage");
        auto *bars = graph.findChild<QWidget *>("chapterBars");
        auto *bookCell = graph.findChild<QWidget *>("graphBookCell");
        auto text = [&](const char *name) { return graph.findChild<QLabel *>(name)->text(); };
        graph.setData({}, {}, false, {});
        require(message->isVisible() && message->text() == get("stats.counting")
                        && !bars->isVisible(),
                "Pending counts appeared as an empty graph");
        require(bookCell->isVisible(), "Page figures waited for word counts");
        graph.setData({}, {}, false, "Native count failed");
        require(message->text() == get("chapter_graph.chapter_lengths_are_unavailable")
                        && bookCell->isVisible(),
                "Failed counts remained in the loading state");
        QVector<kobalt::ChapterLink> chapters{ { "Short", "a", 0, 0, 100 },
                                               { "Long", "b", 1, 0, 400 } };
        QPalette colors = host.palette();
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        colors.setColor(QPalette::Mid, QColor(128, 128, 128));
        graph.setPalette(colors);
        graph.setData(chapters, {}, true, {});
        QApplication::processEvents();
        const auto image = bars->grab().toImage();
        const int chartHeight = chapterMetrics::barsHeight,
                  barWidth = chapterMetrics::maximumBarWidth;
        const int groupLeft = (image.width() - 2 * barWidth - chapterMetrics::gapWide) / 2;
        require(qGray(image.pixel(groupLeft, chartHeight / 2)) == 255
                        && qGray(image.pixel(image.width() - groupLeft - barWidth, chartHeight / 2))
                                == 0,
                "Graph heights do not distinguish native word counts from equal page lengths");
        require(qGray(image.pixel(groupLeft - 1, chartHeight - 4)) == 255
                        && qGray(image.pixel(groupLeft, chartHeight - 4)) == 0
                        && qGray(image.pixel(image.width() - groupLeft, chartHeight - 4)) == 255,
                "Short-book bars exceed their width cap or are not centered");
        require(!graph.findChild<QPushButton *>("graphNext")->isVisible(),
                "A short graph exposed paging controls");
        // Long chapters retain their ratios even when all exceed three times
        // the median. The maximum on another graph page still sets the scale.
        QVector<kobalt::ChapterLink> even;
        for (int i = 0; i < 21; ++i)
            even.append({ QString::number(i), QString::number(i), i, 0, 1000 });
        even[18].words = 6500;
        even[19].words = 9500;
        even[20].words = 10000;
        graph.setData(even, {}, true, {});
        QApplication::processEvents();
        require(graph.graphPages() == 1, "Twenty-one chapters did not fit on one dense chart");
        auto barHeight = [&](const QImage &image, int x) {
            for (int y = 0; y < chartHeight; ++y)
                if (qGray(image.pixel(x, y)) == 0)
                    return chartHeight - y;
            return 0;
        };
        const auto proportional = bars->grab().toImage();
        const int evenWidth = (proportional.width() - 20 * chapterMetrics::gapWide) / 21,
                  evenLeft = (proportional.width() - 21 * evenWidth - 20 * chapterMetrics::gapWide)
                / 2;
        auto barLeft = [&](int index) {
            return evenLeft + index * (evenWidth + chapterMetrics::gapWide);
        };
        require(barHeight(proportional, barLeft(18)) == int(0.65 * chartHeight)
                        && barHeight(proportional, barLeft(19)) == int(0.95 * chartHeight)
                        && barHeight(proportional, barLeft(20)) == chartHeight,
                "Unequal long chapters lost their proportions");
        graph.setDense(false);
        QApplication::processEvents();
        const auto firstPage = bars->grab().toImage();
        const int sparseWidth = (firstPage.width() - 19 * chapterMetrics::sparseGap) / 20;
        const int sparseLeft =
                (firstPage.width() - 20 * sparseWidth - 19 * chapterMetrics::sparseGap) / 2;
        require(barHeight(firstPage, sparseLeft + 19 * (sparseWidth + chapterMetrics::sparseGap))
                        == int(0.95 * chartHeight),
                "Paging normalized a chapter against only the visible chapters");
        graph.findChild<QPushButton *>("graphNext")->click();
        QApplication::processEvents();
        const auto secondPage = bars->grab().toImage();
        require(barHeight(secondPage, sparseLeft) == chartHeight,
                "The longest chapter lost its height on the final graph page");
        graph.setDense(true);
        even.last().words = 10000000;
        graph.setData(even, {}, true, {});
        QApplication::processEvents();
        const auto extreme = bars->grab().toImage();
        require(barHeight(extreme, barLeft(0)) == int(chapterMetrics::minimumBarHeight)
                        && barHeight(extreme, barLeft(20)) == chartHeight,
                "Short chapters lost their visible minimum or changed the longest chapter");
        require(!graph.findChild<QLabel *>("graphLengthCaption"),
                "A length label occupies the chart padding");
        for (int i = 21; i < 80; ++i)
            even.append({ QString::number(i), QString::number(i), i, 0, 1000 });
        graph.setData(even, {}, true, {});
        require(graph.graphPages() == 1
                        && !graph.findChild<QPushButton *>("graphNext")->isVisible(),
                "Eighty chapters did not fit on one dense chart");
        for (int i = 2; i < 180; ++i)
            chapters.append({ QString::number(i), QString::number(i), i, 0, i });
        graph.setData(chapters, { 120, 121, 2, 8 }, true, {});
        graph.open();
        require(graph.graphPage() == 1 && graph.graphPages() == 2,
                "A long dense graph did not page with narrow bars or open at the current chapter");
        auto *next = graph.findChild<QPushButton *>("graphNext");
        require(next->isVisible(), "A paged graph hides its pager");
        graph.findChild<QPushButton *>("graphPrevious")->click();
        while (next->isEnabled())
            next->click();
        require(graph.graphPage() == graph.graphPages() - 1,
                "Graph paging skipped its final entries");
        graph.resize(1448, chapterMetrics::graphHeight);
        QApplication::processEvents();
        require(graph.graphPage() < graph.graphPages(),
                "Resizing left the graph outside its page range");
        graph.resize(1072, chapterMetrics::graphHeight);
        // The sparse chart pages twenty chapters at a time.
        chapters.resize(21);
        graph.setDense(false);
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.open();
        require(graph.graphPage() == 1 && graph.graphPages() == 2,
                "The 21st chapter did not get its own sparse page");
        require(bars->accessibleName()
                        == get("chapter_graph.chapters_to_of").arg(21).arg(21).arg(21),
                "Final graph page has the wrong accessible chapter range");
        QApplication::processEvents();
        const auto lastPage = bars->grab().toImage();
        int filled = 0;
        for (int x = 0; x < lastPage.width(); ++x)
            if (qGray(lastPage.pixel(x, chartHeight - 2)) < 255)
                ++filled;
        require(filled == sparseWidth, "A single final chapter changed its page's bar width");
        // Inspect actual ink spans, including the dense chart's fallback pages.
        // Every last-page column must start at the same x as on a full page.
        auto spans = [&](const QImage &image) {
            QVector<QPair<int, int>> result;
            int start = -1;
            for (int x = 0; x <= image.width(); ++x) {
                const bool ink = x < image.width()
                        && image.pixelColor(x, chartHeight - 1) == QColor(Qt::black);
                if (ink && start < 0)
                    start = x;
                if (!ink && start >= 0) {
                    result.append(qMakePair(start, x - start));
                    start = -1;
                }
            }
            return result;
        };
        for (int width : { 720, 1072, 1264, 1448 }) {
            graph.resize(width, graph.height());
            for (bool dense : { false, true }) {
                QVector<kobalt::ChapterLink> many;
                for (int i = 0; i < (dense ? 180 : 43); ++i)
                    many.append({ QString::number(i), QString::number(i), i, 0, 1000 });
                graph.setDense(dense);
                graph.setData(many, {}, true, {});
                graph.open();
                QApplication::processEvents();
                const auto full = spans(bars->grab().toImage());
                require(!full.isEmpty(), "The full graph page has no bars");
                while (next->isEnabled())
                    next->click();
                QApplication::processEvents();
                const auto last = spans(bars->grab().toImage());
                require(!last.isEmpty() && last.size() <= full.size(),
                        "The final graph page lost its bars");
                for (int i = 0; i < last.size(); ++i)
                    require(last[i] == full[i],
                            "Graph pages changed their column widths, gaps or left alignment");
                if (dense)
                    require(full.first().second >= int(chapterMetrics::minimumBarWidth),
                            "Dense graph paging lost its minimum column width");
            }
        }
        // Replay the sidebar allocation around a normal reader refresh.
        // The current chapter must survive the temporary full-width layout.
        {
            kobalt::ChapterGraph pinned(&host);
            QVector<kobalt::ChapterLink> many;
            for (int i = 0; i < 385; ++i)
                many.append({ QString::number(i), QString::number(i), i, 0, 1000 });
            pinned.resize(1328, chapterMetrics::graphHeight);
            pinned.setDense(false);
            pinned.setData(many, { 150, 151, 1, 10 }, true, {});
            pinned.open();
            pinned.setDense(true);
            const int currentPage = pinned.graphPage();
            require(currentPage > 0, "Pinned graph fixture did not reach a later compact page");
            pinned.resize(1480, pinned.height());
            pinned.resize(1328, pinned.height());
            require(pinned.graphPage() == currentPage,
                    "A sidebar resize hid the current chapter after a graph mode change");
        }
        graph.resize(1072, graph.height());
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.setDense(false);
        graph.open();
        graph.findChild<QPushButton *>("graphPrevious")->click();
        int toggles = 0;
        graph.denseChanged = [&](bool) { ++toggles; };
        auto *mode = graph.findChild<QPushButton *>("graphMode");
        require(mode && !mode->isCheckable() && !mode->isChecked()
                        && mode->accessibleName() == get("chapter_graph.show_more_chapters"),
                "The graph mode control has the wrong state or action name");
        mode->click();
        require(!mode->isChecked() && graph.graphPages() == 1
                        && mode->accessibleName() == get("chapter_graph.show_wider_bars"),
                "The graph mode control did not show more chapters");
        mode->click();
        require(!mode->isChecked() && graph.graphPage() == 1 && toggles == 2,
                "Toggling did not return to the current reading chapter");
        graph.setDense(true);
        require(graph.graphPages() == 1, "The dense chart kept the sparse pages");
        const QString longTitle =
                "A chapter with a very long name that needs more than one line of the Stats panel to display completely";
        graph.setProgress(longTitle, 4, 10, 12, 25, 100);
        QApplication::processEvents();
        auto *title = graph.findChild<QLabel *>("graphChapterTitle");
        require(title->text().endsWith(QChar(0x2026)) && title->text().size() < longTitle.size()
                        && title->height() < 2 * title->fontMetrics().lineSpacing(),
                "A long chapter title did not elide on one line");
        graph.setProgress("The Second Voyage", 4, 10, 12, 25, 100);
        QApplication::processEvents();
        PaintCountingObserver graphPaints, barPaints, titlePaints;
        graph.installEventFilter(&graphPaints);
        bars->installEventFilter(&barPaints);
        title->installEventFilter(&titlePaints);
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.setProgress("The Second Voyage", 4, 10, 12, 25, 100);
        QApplication::processEvents();
        require(graphPaints.paints == 0 && barPaints.paints == 0 && titlePaints.paints == 0,
                "Repeated Stats data and progress repainted the graph");
        auto changedChapters = chapters;
        ++changedChapters[20].words;
        graph.setData(changedChapters, { 20, -1, 1, 1 }, true, {});
        QApplication::processEvents();
        require(barPaints.paints > 0, "Changed chapter word count did not repaint the bars");
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        require(title->text() == "The Second Voyage", "The chapter title is missing");
        // Nickel's count: chapter page 4 of 10 is 40%, book page 26 of 100 is 26%.
        require(text("graphChapterPercent") == kobalt::strings::percentage(40)
                        && text("graphChapterFigure") == "7"
                        && text("graphChapterUnit") == get("stats.pages_left"),
                "Chapter progress differs from the shared display rule");
        require(text("graphChapterPosition") == get("stats.page_of").arg(4).arg(10),
                "Chapter page position is missing");
        require(text("graphNextChapter")
                        == get("chapter_graph.next_chapter").arg(12).arg(get("common.pages")),
                "Next chapter length is missing");
        require(text("graphBookPercent") == kobalt::strings::percentage(26),
                "Book progress disagrees with the current page");
        require(text("graphBookFigure") == "75", "Book pages remaining omit the displayed page");
        graph.setChapterNumber(13, 24);
        graph.setReading(23, 35706, -1, -1, 17);
        require(text("graphSessionDetail") == get("stats.page_turns").arg(17),
                "Session page turns are missing");
        graph.setReading(23, 35706, -1, -1, 1);
        require(text("graphSessionDetail") == get("stats.page_turn").arg(1),
                "A changed turn count did not update without a minute change");
        graph.setReading(23, 35706);
        require(text("graphSessionDetail") == get("stats.page_turns").arg(0),
                "A new session did not clear its displayed page turns");
        require(text("graphChapterNumber") == get("stats.contents_position").arg(13).arg(24)
                        && text("graphSessionFigure") == "23" && text("graphBookDetail").isEmpty(),
                "Chapter number or session is missing, or the book cell kept the word count");
        // The word totals label the chart, between the bars and the cells.
        // Counts use the interface's English grouping.
        const auto chapterWords =
                get("stats.words").arg(kobalt::strings::count(chapters[20].words));
        require(text("graphChapterWords") == get("stats.chapter_words").arg(13).arg(chapterWords)
                        && text("graphBookWords")
                                == get("stats.main_words")
                                           .arg(get("stats.words").arg(QStringLiteral("35,706"))),
                "The word totals below the chart are missing");
        auto singleWord = chapters;
        singleWord[20].words = 1;
        graph.setData(singleWord, { 20, -1, 1, 1 }, true, {});
        graph.setReading(23, 1);
        require(text("graphChapterWords")
                                == get("stats.chapter_words").arg(13).arg(get("words.count_one"))
                        && text("graphBookWords")
                                == get("stats.main_words").arg(get("words.count_one")),
                "Stats must use the singular for a one-word chapter or book");
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        graph.setReading(23, 35706);
        graph.setChapterNumber(0, 24);
        require(text("graphChapterWords") == get("stats.this_chapter_words").arg(chapterWords),
                "A position before the contents named a chapter number");
        graph.setChapterNumber(13, 24);
        graph.setData(chapters, { 20, -1, 1, 1 }, false, {});
        require(text("graphChapterWords").isEmpty(),
                "The chapter's word total did not wait for the counts");
        graph.setData(chapters, { 20, -1, 1, 1 }, true, {});
        for (int width : { 758, 1072, 1448 }) {
            graph.resize(width, chapterMetrics::graphHeight);
            QApplication::processEvents();
            const auto *bars = graph.findChild<QWidget *>("chapterBars");
            const auto *left = graph.findChild<QLabel *>("graphChapterWords");
            const auto *right = graph.findChild<QLabel *>("graphBookWords");
            const auto *cell = graph.findChild<QWidget *>("graphChapterCell");
            require(left->y() >= bars->geometry().bottom() && left->y() == right->y()
                            && left->geometry().bottom() < cell->y()
                            && left->geometry().right() < right->x()
                            && kobalt::qt::textWidth(right->fontMetrics(), right->text())
                                    <= right->width(),
                    "The word totals overlap the chart, the cells or each other");
        }
        for (int width : { 758, 1072, 1448 }) {
            graph.resize(width, chapterMetrics::graphHeight);
            graph.setProgress("Large book", 1, 3500, 3500, 1, 10000);
            QApplication::processEvents();
            for (const auto *name : { "graphChapterCell", "graphBookCell", "graphSessionCell" }) {
                const auto *cell = graph.findChild<QWidget *>(name);
                const auto *figure = cell->findChildren<QLabel *>().at(2),
                           *unit = cell->findChildren<QLabel *>().at(3),
                           *detail = cell->findChildren<QLabel *>().at(4);
                require(figure->width()
                                >= kobalt::qt::textWidth(figure->fontMetrics(), figure->text()),
                        "Stats clips a large figure");
                require(unit->geometry().right() < cell->width() - chrome::inset + 1,
                        "A figure unit runs past its cell");
                // A single-line label draws a line break as a missing glyph.
                for (const auto *label : { unit, detail })
                    require(!label->text().contains('\n') || label->wordWrap(),
                            "A two-line Stats unit or detail does not break its line");
                // The same padding sits above the caption and below the last line.
                require(cell->findChildren<QLabel *>().at(0)->y() == chapterMetrics::cellPadding
                                && detail->geometry().bottom() + 1 + chapterMetrics::cellPadding
                                        <= cell->height(),
                        "A Stats cell lost its padding");
            }
        }
        // Times at the session's pace fit on one line from the Clara up, and
        // wrap evenly on narrower screens instead of shortening.
        graph.setReading(23, 35706, 45 * 60000, (12 * 60 + 45) * 60000);
        for (int width : { 758, 1072, 1264 }) {
            graph.resize(width, chapterMetrics::graphHeight);
            QApplication::processEvents();
            for (const auto *name : { "graphChapterCell", "graphBookCell", "graphSessionCell" }) {
                const auto *detail =
                        graph.findChild<QWidget *>(name)->findChildren<QLabel *>().at(4);
                const auto lines = detail->text().split('\n');
                require(!detail->text().contains(QChar(0x2026))
                                && lines.size() <= chapterMetrics::detailLines
                                && (width < 1072 || lines.size() == 1),
                        "A Stats detail was cut off or wrapped on a wide screen");
                for (const auto &line : lines)
                    require(kobalt::qt::textWidth(detail->fontMetrics(), line) <= detail->width(),
                            "A Stats detail line is wider than its cell");
            }
        }
        require(text("graphBookDetail")
                        == get("stats.time_left").arg(get("stats.duration_hours").arg(12).arg(45)),
                "Book time left is missing");
        // On the Nia the hours use a clock format instead of wrapping.
        graph.setReading(23, 35706, 45 * 60000, (12 * 60 + 5) * 60000);
        graph.resize(758, chapterMetrics::graphHeight);
        QApplication::processEvents();
        // The units of these large figures take the line above the time.
        require(text("graphBookDetail").section('\n', -1)
                                == get("stats.time_left")
                                           .arg(get("stats.duration_clock").arg(12).arg("05"))
                        && text("graphNextChapter").section('\n', -1)
                                == get("stats.time_left")
                                           .arg(get("stats.duration_minutes").arg(45)),
                "A narrow cell did not use the clock format for hours only");
        graph.setReading(23, 35706);
        graph.resize(1072, chapterMetrics::graphHeight);
        // At its own density a Nia has the Clara's physical layout, so every
        // detail fits on one line, as it does on the Clara.
        for (const int ppi : { 212, 227 }) {
            kobalt::ui::setDensity(ppi);
            kobalt::ChapterGraph scaled(&host);
            scaled.resize(ppi == 212 ? 758 : 1404, chapterMetrics::graphHeight);
            scaled.setData(chapters, { 20, -1, 1, 1 }, true, {});
            scaled.setProgress("The Second Voyage", 4, 10, 12, 25, 100);
            scaled.setReading(23, 35706, 45 * 60000, (12 * 60 + 45) * 60000);
            scaled.open();
            QApplication::processEvents();
            require(scaled.height() >= int(chapterMetrics::graphHeight)
                            && int(chapterMetrics::cellHeight) == kobalt::ui::px(253),
                    "Stats did not scale its height");
            for (const auto *name : { "graphChapterCell", "graphBookCell", "graphSessionCell" }) {
                const auto *cell = scaled.findChild<QWidget *>(name);
                const auto labels = cell->findChildren<QLabel *>();
                require(cell->height() == int(chapterMetrics::cellHeight)
                                && labels.at(0)->y() == int(chapterMetrics::cellPadding),
                        "A scaled Stats cell lost its size or padding");
                require(!labels.at(4)->text().contains('\n')
                                && !labels.at(4)->text().contains(QChar(0x2026))
                                && kobalt::qt::textWidth(labels.at(4)->fontMetrics(),
                                                         labels.at(4)->text())
                                        <= labels.at(4)->width(),
                        "A Stats detail did not fit one line at its own density");
            }
        }
        kobalt::ui::setDensity(300);
        graph.setProgress("Last chapter", 1, 1, 0, 0, 1);
        require(text("graphNextChapter") == get("stats.last_chapter"),
                "Last chapter still names a next chapter");
        // Without shared counts, Stats charts chapters by their length in pages.
        const auto lengths = kobalt::chapterPageLengths({ { "One", "a", 0 },
                                                          { "Two", "b", 4 },
                                                          { "Part", "c", 4 },
                                                          { "Lost", "d", -1 },
                                                          { "End", "e", 9 } },
                                                        12);
        require(lengths.size() == 5 && lengths[0].words == 4 && lengths[1].words == 5
                        && lengths[2].words == 5 && lengths[3].words == 0 && lengths[4].words == 3,
                "Page lengths did not follow the chapter starts");
        require(kobalt::chapterPageLengths({ { "Lost", "a", -1 } }, 12).isEmpty(),
                "Chapters without pages gave a chart");
        graph.setData({}, {}, true, {});
        require(message->isVisible()
                        && message->text()
                                == kobalt::strings::get(
                                        "chapter_graph.no_chapter_lengths_available")
                        && !bars->isVisible(),
                "Empty completed counts appeared as loading or stale bars");
    }
    {
        using namespace kobalt;
        namespace cm = ui::metrics::chapters;
        const QVector<ChapterLink> balanced{ { "One", "a", 0, 0, 1000 },
                                             { "Two", "b", 1, 0, 1000 },
                                             { "Three", "c", 2, 0, 1000 } };
        auto uneven = balanced;
        uneven.last().words = 10000;
        for (const int ppi : { 300, 227 }) {
            ui::setDensity(ppi);
            for (const qreal textScale : { 1.0, 1.5 }) {
                ui::setLargeText(textScale);
                for (const QSize design :
                     { QSize(1072, 1448), QSize(1264, 1680), QSize(1855, 2474), QSize(1448, 1072),
                       QSize(720, 1600), QSize(1600, 720) }) {
                    const bool phone = qMin(design.width(), design.height()) == 720;
                    if (phone && textScale > 1)
                        continue; // Phone mode supports 100% interface text.
                    const int controls = ui::px(phone ? 224 : 300);
                    QWidget host;
                    host.resize(ui::px(design.width()), ui::px(design.height()));
                    ChapterGraph graph(&host, phone);
                    graph.resize(host.width(), cm::graphHeight);
                    graph.setAvailableHeight(host.height() - controls);
                    graph.setData(balanced, {}, true, {});
                    graph.setChapterNumber(4, 385);
                    graph.setProgress("Chapter I", 1, 24, 24, 1, 240);
                    auto *bars = graph.findChild<QWidget *>("chapterBars");
                    host.show();
                    graph.open();
                    const auto *contents = graph.findChild<QLabel *>("graphChapterNumber");
                    const auto *page = graph.findChild<QLabel *>("graphChapterPosition");
                    const auto *separator = graph.findChild<QLabel *>("graphPositionSeparator");
                    require(contents->isVisible() != phone && separator->isVisible() != phone
                                    && page->isVisible(),
                            "Phone Stats keeps a contents count or loses its chapter page");
                    require(!phone
                                    || (page->x() == int(ui::metrics::chrome::inset)
                                        && qt::textWidth(page->fontMetrics(), page->text())
                                                <= page->width()),
                            "The phone chapter page is clipped or keeps the hidden count's gap");
                    const int bottom = graph.geometry().bottom();
                    const int balancedHeight = bars->height();
                    graph.setData(uneven, {}, true, {});
                    require(graph.geometry().bottom() == bottom,
                            "Chart growth moved the bottom edge into the navigation bar");
                    const bool larger = qMin(design.width(), design.height()) > 1072;
                    require(larger ? bars->height() > balancedHeight
                                   : bars->height() == balancedHeight,
                            "Chart growth ignores physical screen size or chapter lengths");
                    require(graph.height() <= host.height() - controls,
                            "Stats overlaps the reserved toolbars");
                    require(bars->y() == int(cm::rowHeight) + int(cm::barsTop),
                            "The graph lost its top padding");
                    for (const auto *name :
                         { "graphChapterCell", "graphBookCell", "graphSessionCell" })
                        require(graph.findChild<QWidget *>(name)->height() == int(cm::cellHeight),
                                "Chart growth shrank a Stats cell");
                }
            }
        }
        ui::setDensity(300);
        ui::setLargeText(1);
    }
}
