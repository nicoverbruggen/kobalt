#pragma once

namespace kobalt::ui {
class CaptionDropdown;
}

#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/buttons/caption_dropdown.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include "ui/dialogs/modal_overlay.h"
#include <functional>
#include "platform/api/keyboard_controller.h"
#include "support/page_labels.h"
#include "storage/custom_pins.h"

namespace kobalt {
class WordLayoutButton;
class WordList;
// Prefer a space between the minimum and maximum excerpt lengths.
QString elideBookmarkExcerpt(const QString &text, int minimum, int maximum);

struct BookmarkRow
{
    QString position, chapter, excerpt;
    QDateTime created;
    int page = -1; // Zero-based, or -1 when the position no longer resolves.
    bool current = false;
    int endPage = -1;
    QString style = {};
    QString color = QStringLiteral("gray");
    int sourceOrder = -1;
    QString pinName = {}, pinIcon = {};
    bool pagePending = false;
    // Annotation rows: whether the highlight has a note, and the note once read.
    bool hasNote = false;
    QString note = {};
    QString printedPage = {}, printedEnd = {};
    QString localId = {}, noteReference = {};
};

// The Bookmarks list covers the header's action row with its own bar, like
// the Chapters list. Bookmark rows open a page or an actions menu.
class BookmarkList : public ui::Panel
{
public:
    bool useScreens = false;
    bool quickAnnotations = false;
    PageLabel pageLabel;
    explicit BookmarkList(QWidget *parent, KeyboardFactory keyboard = {});
    ~BookmarkList() override;

    QWidget *pinDialog() const { return pinPopup.data(); }

    QString editedPin() const { return pinPopup ? pinLocalId : QString(); }

    QWidget *pinHelpDialog() const { return pinHelp.data(); }

    std::function<bool(const QString &)> canSyncPinName;
    std::function<bool(const QString &, const QString &, const QString &)> pinRequested;
    void showBookmarks(QVector<BookmarkRow> rows);
    void revealCurrentBookmark();
    void showAnnotations(QVector<BookmarkRow> rows, bool loading = false);
    void setSortOrder(const QString &order);
    void setFeatures(bool bookmarks, bool annotations, bool words = false);

    void setCustomPins(const storage::CustomPins &pins) { customPins = pins; }

    void setCustomPinDirectory(const QString &directory) { customPinDirectory = directory; }

    QString sortOrder() const { return order; }

    std::function<void(const QString &)> sortRequested;
    void setExcerptFont(const QString &family);

    // The reading font that excerpts use, at the excerpt size.
    QFont excerptFont() const { return excerptFontFor(excerptFamily); }

    // The same font for `family`, also for views that show an excerpt
    // while the list is not built.
    static QFont excerptFontFor(const QString &family);

    bool bookmarksShown() const { return !annotations && !wordsRequestedOrShown(); }

    // The old rows still handle taps while Words loads. Background updates
    // must not reopen Annotations and cancel the requested tab.
    bool annotationsShown() const { return annotations; }

    bool refreshAnnotations() const { return annotations && !wordsDelay.isActive(); }

    QAbstractButton *activatedButton() const { return activated.data(); }

    // The Words tab shows `view` below this list's strip. The strip's action
    // cell then opens every book's words.
    void setWordsView(WordList *view);
    void setLargeWords(bool enabled);
    void beginWords();
    void finishWords();
    // A child panel that covers the whole list, such as every book's words,
    // and follows its size.
    void addCoveringPanel(QWidget *panel);

    bool wordsRequestedOrShown() const { return words || wordsDelay.isActive(); }

    std::function<void()> wordsRequested, allWordsRequested;
    std::function<void()> wordsLayoutRequested;

    std::function<void(bool)> tabRequested;
    std::function<void(const BookmarkRow &)> selected;
    std::function<void(const QString &)> removeRequested;
    std::function<void()> back;
    std::function<void()> actionsRequested;
    std::function<void()> loadingCancelled;
    // Fill in chapter, excerpt and note for the visible rows in ID order.
    std::function<bool(const QStringList &, QVector<BookmarkRow> &)> annotationDetails;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void showItems(QVector<BookmarkRow> list, bool annotationTab, bool pending = false);
    void sortItems();
    void arrange();
    void redraw();
    int pageCount() const;
    QVector<BookmarkRow> items;
    QStringList visibleDetailIds;
    QVector<BookmarkRow> visibleDetails;
    bool visibleDetailsReady = false;
    QVector<QPushButton *> buttons, removes;
    KeyboardFactory makeKeyboard;
    std::unique_ptr<KeyboardController> keyboard;
    QPointer<ui::ModalOverlay> pinPopup;
    QString pinLocalId;
    QPointer<ui::ModalOverlay> pinHelp;
    void showPinHelp();
    void showPinErrors();
    void closePinHelp();
    void openPin(const BookmarkRow &row);
    void openRowActions(const BookmarkRow &row);
    void closePin();
    void placePin();
    ui::Button *bookmarksTab, *annotationsTab, *wordsTab = nullptr;
    WordList *wordsView = nullptr;
    QVector<QPointer<QWidget>> coveringPanels;
    bool words = false;
    QTimer wordsDelay;
    void cancelWordsDelay();
    void showWords();
    ui::CaptionDropdown *sortButton;
    ui::CellButton *moreButton;
    WordLayoutButton *wordsLayout = nullptr;
    QPointer<ui::ModalOverlay> sortPopup;
    QPointer<QAbstractButton> activated;
    void openSort();
    void closeSort();

    struct ItemLayout
    {
        int height;
        int excerptLines;
        int noteLines;
    };

    QVector<int> pageStarts;
    QVector<ItemLayout> itemLayouts;
    QHash<QString, int> excerptLineCache;
    QFont excerptCacheFont;
    int excerptCacheWidth = -1, excerptCacheLineHeight = -1;
    QString order = QStringLiteral("position");
    bool annotations = false;
    bool loading = false;
    QString excerptFamily;
    storage::CustomPins customPins;
    QString customPinDirectory = QStringLiteral("custom-pins/");
    int listTop() const;
    int rowHeight() const;
    int excerptLineHeight() const;
    int rowLineHeight() const;
    int rowTextWidth() const;
    // A row's height for these numbers of excerpt and note lines.
    int itemHeight(int excerptLineCount, int noteLineCount) const;
    QLabel *empty, *emptyHint;
    ui::CellButton *close;
    ui::PagerBar *pager;
    int page = 0, rows = 1, lastBookPage = 0;
};
} // namespace kobalt
