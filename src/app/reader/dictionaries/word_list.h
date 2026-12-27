#pragma once

namespace kobalt::ui {
class CaptionDropdown;
}

#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/controls/rows/list_row.h"
#include "storage/saved_words.h"
#include <QHash>
#include <QPointer>
#include "support/page_labels.h"
#include <functional>
#include "word_layout_button.h"

namespace kobalt {
namespace ui {
class ModalOverlay;
}
class LargeWordRow;

void confirmWordRemoval(QWidget *host, const SavedWord &word, std::function<void()> confirmed);

// Saved words, in the rows of the Bookmarks list. The Book scope fills the
// Words tab under the Bookmarks list's own bar. The Library scope is a full
// screen with its own bar, a book filter and every book's words.
class WordList : public ui::Panel
{
public:
    bool useScreens = false;
    PageLabel pageLabel;
    enum class Scope { Book, Library };
    WordList(QWidget *parent, Scope scope);
    void showLoading();
    void showLoadError();

    // A selected word can still be waiting for its page label.
    quint64 selectionId() const { return selectionRequest; }

    void cancelPendingSelection() { ++selectionRequest; }

    // With a source, words are list fields and full records are read one page at a time.
    void setWords(QVector<SavedWord> words, SavedWords *source = nullptr);
    // Book scope: the zero-based page of each saved position, as the reader
    // resolved it. A position without a page has none in this layout.
    void setPages(QHash<QString, int> pages, QHash<QString, QString> labels = {});

    int pageOf(const QString &position) const { return pages.value(position, -1); }

    // "position" (Book scope only), "newest", "oldest" or "alphabetical".
    void setSortOrder(const QString &order);

    QString sortOrder() const { return order; }

    void setLargeWords(bool enabled);

    bool largeWordsShown() const { return largeWords; }

    // The grid needs locations only when they can change the order of its words.
    bool needsPages() const { return !largeWords || (order == "position" && items.size() > 1); }

    void setExcerptFont(const QString &family);
    // The definition line under each word uses the dictionary font setting.
    void setGlossFont(const QString &family);

    std::function<void(const SavedWord &)> selected, removeRequested;
    std::function<void(const QString &)> sortRequested;
    std::function<void(bool)> layoutRequested;
    std::function<void()> back;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *event) override;

private:
    Scope scope;
    QVector<SavedWord> all, items, pageDetails;

    // Only the alphabetical pages already visited have rows in items.
    struct PendingWord
    {
        QString key;
        int index;
    };

    QVector<PendingWord> pending;
    int firstPending = 0;
    enum class Heap { None, First, Last };
    Heap heap = Heap::None;
    void orderPage(int first, int end);
    QPointer<SavedWords> source;
    QVector<QPair<QString, QString>> requestedKeys;
    quint64 pageRequest = 0, selectionRequest = 0;
    void readPage(int first, int count);
    QString order = QStringLiteral("newest"), book, excerptFamily, glossFamily;
    QString emptyStatus;
    bool largeWords = true;
    int page = 0;
    QVector<int> pageStarts;
    QHash<QString, int> pages;
    QHash<QString, QString> printedLabels;
    QString locationLabel(const QString &position) const;
    ui::CellButton *backButton = nullptr, *sortButton = nullptr;
    WordLayoutButton *layoutButton = nullptr;
    QLabel *title = nullptr, *count = nullptr, *empty, *emptyHint;
    ui::CaptionDropdown *filter = nullptr;
    ui::PagerBar *pager;
    QVector<ui::ListRow *> buttons;
    QVector<LargeWordRow *> largeWordButtons;
    QRect blankGridCell;
    QVector<QPushButton *> removes;
    QPointer<ui::ModalOverlay> popup;
    int top() const;
    int columns() const;
    int rowHeight() const;
    void openWordAt(int offset);
    QFont excerptFont(int pixels) const;
    void filterItems();
    void arrange();
    void redraw();
    void redrawLargeWords(int first, int count, int height);
    void closePopup();
    void openSort();
    void openFilter();
};
} // namespace kobalt
