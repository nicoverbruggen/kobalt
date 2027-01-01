#pragma once
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/labels/whole_line_label.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/controls/text_field.h"
#include "model/chapter.h"
#include "reading/search_results.h"
#include "engine/types.h"
#include "platform/api/keyboard_controller.h"
#include <QElapsedTimer>
#include <QTimer>
#include "ui/dialogs/modal_overlay.h"

namespace kobalt {
class SearchPanel : public ui::Panel
{
public:
    bool useScreens = false;
    SearchPanel(QWidget *parent, KeyboardFactory makeKeyboard);
    std::function<QString(int)> pageLabel;
    std::function<void(QString, bool)> requested;
    std::function<void(SearchHit)> selected;
    std::function<void(QVector<SearchHit>, std::function<void(QVector<SearchHit>)>)>
            detailsRequested;
    std::function<void()> dismissed, returnToStart;

    SearchOptions options() const { return searchOptions; }

    SearchScope scope() const { return searchScope; }

    // `originalPage` is the zero-based page that Return to original position opens.
    void setOrigin(bool returnAvailable, int originalPage, const QString &printedPage);

    bool fitsQuery(const QString &text) const { return text.size() <= query->maxLength(); }

    // A lookup that fits runs immediately. Longer passages open for editing.
    void open(const QString &initialQuery = {}, bool resume = false);
    // Excerpts are book text, so they use the family the book is displayed in.
    void setExcerptFont(const QString &family);
    void setChapters(const QVector<ChapterLink> &links);
    void refreshPagination(const QVector<ChapterLink> &links);
    void append(const SearchBatch &batch, int totalPages);
    void stop();
    void detach();
    // Discard the query, excerpts and editor before returning the panel to the host.
    void releaseBook();

    QAbstractButton *activatedButton() const { return activated.data(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    KeyboardFactory keyboardFactory;
    std::unique_ptr<KeyboardController> keyboard;
    ui::CellButton *back, *submit, *scopeButton, *settingsButton;
    QPushButton *pageJump;
    QPointer<ui::ModalOverlay> popup;
    void closePopup();
    void choosePage();
    ui::PagerBar *pager;
    ui::TextField *query;
    ui::CaptionButton *original;
    ui::InterfaceLabel *originalLocation;
    int layoutReturnRow();
    QPushButton *clear;
    QPushButton *previous;
    void layoutEmpty();
    QString previousQuery;
    SearchScope previousScope = SearchScope::Book;
    SearchOptions previousOptions;
    void startNewQuery();
    void resumeResults();
    QLabel *status, *empty, *hint, *scopeStatus;
    SearchScope searchScope = SearchScope::Book;
    QString scopeLabel() const;
    SearchOptions searchOptions;
    void chooseScope();
    void chooseOptions();
    void restartSearch();
    QString submittedQuery, excerptFamily;
    QVector<ChapterLink> chapters;
    bool canReturn = false;
    SearchResults hits;
    QVector<SearchHit> visibleHits;
    int visibleFirst = -1, visibleCount = 0;
    quint64 detailsEpoch = 0;
    void clearDetails();

    struct ResultRow
    {
        QPushButton *button;
        QLabel *metadata;
        ui::WholeLineLabel *label;
        QString renderedStart;
        QSize renderedSize;
    };

    QVector<ResultRow> resultRows;
    QPointer<QAbstractButton> activated;
    int resultPage = 0, pageSize = 1, resultPageCount = 1;
    int firstResult = 0;
    QString restoreStart;
    int shownCount = 0;
    bool scanning = false;
    bool searched = false, complete = false;
    QTimer updates;
    QElapsedTimer firstMatchTimer;
    QString pendingStatus;
    int rowHeight = 0, measuredWidth = 0;
    QFont excerptFont() const;
    QString locationLabel(int page, const QString &printed) const;
    QString caption(const SearchHit &hit, const QString &label) const;
    void invalidateRows();
    void flush();
    void visitPage(int page);
    void rememberFirstResult();
    void run(bool restorePage = false);
    void redraw(bool refreshDetails = false);
};
} // namespace kobalt
