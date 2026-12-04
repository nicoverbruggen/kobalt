#pragma once
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include "reading/chapter.h"
#include <QVector>

namespace kobalt {
class ChapterBars;
class StatsCell;

// Stats: the current chapter, a chart of every chapter's length with the
// chapter's and the book's word totals below it, and chapter, book and session
// figures. Page figures do not need word counts; only the chart and the word
// totals wait for them.
class ChapterGraph : public ui::Panel
{
public:
    explicit ChapterGraph(QWidget *parent, bool phoneLayout = false);
    void setData(QVector<ChapterLink> chapters, ChapterSelection selection, bool ready,
                 const QString &error);
    void setProgress(const QString &title, int chapterPage, int chapterPages, int nextChapterPages,
                     int page, int pages, int bookPercent = -1, bool estimated = false,
                     bool useScreens = false);
    // `number` counts from 1 in the contents; 0 when the position is before them.
    void setChapterNumber(int number, int count);
    // `words` is the total for the selected scope, or -1 while unavailable.
    // The times are the rest of
    // the chapter and of the book at the session's pace, or -1 without a pace.
    void setReading(int minutes, qint64 words, qint64 chapterMilliseconds = -1,
                    qint64 bookMilliseconds = -1, int pageTurns = 0, bool wholeVolume = false);
    // Dense charts show every chapter on one row; sparse charts page 20 at a time.
    void setDense(bool value);
    void setWordScopeAvailable(bool available);


    // The row under the cells that opens Activity, with today's reading and
    // the streak. Hidden without a handler.
    void setActivity(const QString &summary);
    QString activitySummary() const;
    std::function<void()> activityRequested, wordScopeRequested;

    void open();

    void setTopPadding(int padding)
    {
        topPadding = padding;
        arrange();
    }

    // The height the panel may take. A short screen, such as a phone in
    // landscape, shortens the chart; the chapter row and the figures keep theirs.
    void setAvailableHeight(int height)
    {
        if (availableHeight == height)
            return;
        availableHeight = height;
        arrange();
    }

    int graphPage() const;
    int graphPages() const;
    std::function<void()> changed;
    std::function<void(bool)> denseChanged;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;

private:
    QVector<ChapterLink> chapters;
    ChapterSelection selection;
    // Retain a chapter through capacity changes, rather than a rounded page start.
    int anchor = 0;
    int topPadding = 0, availableHeight = 0;
    // The chart can grow on larger screens and shrink on short ones.
    double chapterSpread = 1.0;
    void updateChartScale();
    int chartHeight() const;
    bool inlinePager() const;
    // On a short screen the word totals move from their row into the cells.
    bool wordsInCells() const;
    int wordsRowHeight() const;
    int wordsHeight() const;
    int pagerHeight() const;
    int activityHeight() const;
    bool activityRowShown() const;
    // The cells' width: all of it, or what the Activity column leaves.
    int cellsWidth() const;
    const bool phoneLayout;
    bool activityAvailable = false;
    class ActivityRow *activityRow = nullptr;
    class ActivityCell *activityCell = nullptr;
    bool ready = false, dense = true, cellWords = false;
    qint64 words = -1, chapterTime = -1, bookTime = -1;
    int minutes = 0, pageTurns = 0, chapterNumber = 0;

    struct Progress
    {
        int chapterPage = 0, chapterPages = 0, nextChapterPages = 0, page = 0, pages = 0;
        int bookPercent = -1;
        // True for page totals that are an estimate.
        bool estimated = false, useScreens = false;
    } progress;

    QString error;
    QLabel *message, *chapterCaption, *positionSeparator, *chapterPage, *chapterTitle;
    QString title;
    int progressWeight = -1;
    ui::PagerBar *pager;
    ui::CellButton *mode, *wordScope;
    ChapterBars *bars;
    QLabel *chapterWords, *bookWords;
    QString chapterWordsText, bookWordsText;
    bool wholeVolume = false;
    StatsCell *chapterCell, *bookCell, *sessionCell;
    int capacity() const;
    void refreshCells();
    void arrangeWords();
    bool paged() const;
    int chartTop() const;
    void arrange();
    void redraw(bool paging = false);
};
} // namespace kobalt
