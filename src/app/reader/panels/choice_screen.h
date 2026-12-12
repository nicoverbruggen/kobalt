#pragma once
#include "platform/api/reader_panel_events.h"
#include "ui/controls/buttons.h"
#include "ui/controls/text.h"
#include "ui/controls/rows.h"
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include <QJsonObject>
#include <QStringList>
#include <functional>
#include <memory>

namespace kobalt::ui {
class ModalOverlay;
}

namespace kobalt {
// `page` is the zero-based page a chapter starts on, or -1 when it is unknown.
struct Choice
{
    QString label, value, name;
    QString section = {};
    int depth = 0;
    int page = -1;
    QString detail = {};
    bool placeholder = false;
    QStringList fontFiles = {};
    QString labelImage = {};
};

enum class ContentsList { Chapters, PrintedPages, Landmarks };

enum class ChapterGroups { Current, All, Off };

// The chapter list covers the header's action row with its own Chapters bar.
// Its close cell and the Chapters tab both close it.
class ChapterContents : public ui::Panel
{
public:
    explicit ChapterContents(QWidget *parent, const ReaderPanelEvents &events = {});
    void showChapters(const QString &title, QVector<Choice> choices, const QString &current,
                      ChapterGroups groups = ChapterGroups::Current);
    bool useScreens = false;
    void setListMode(ContentsList active, const QVector<ContentsList> &available);
    void showPrintedPageInput(const QHash<QString, QString> &pages, bool hasOtherLabels,
                              std::function<void(QString)> jump, std::function<void()> other);
    std::function<void(ContentsList)> switchList;
    std::function<void(const QString &)> previewImage;
    void setPosition(const QString &text);
    void setPages(const QVector<int> &pages);
    void setBoundaries(int start, int end, int firstPage, int lastPage);

    int currentPage() const { return page; }

    std::function<void(int)> boundaryRequested;
    std::function<QString(int)> pageLabel, printedLabel;

    void refreshPageLabels() { redraw(); }

    std::function<void(const QString &)> selected;
    std::function<void()> back, changed;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *) override;

private:
    ReaderPanelEvents panelEvents;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void openListMenu();
    void closeListMenu();
    void arrange(int anchor = -1);
    void redraw();
    void rebuildVisible();
    void toggleGroup(int index);
    int itemIndex(int row) const;
    bool hasChildren(int index) const;
    int pageCount() const;
    QVector<Choice> items;
    QVector<int> parents, visible;
    QVector<bool> expanded;
    QVector<QPushButton *> buttons;
    QVector<QPushButton *> disclosures, previews;
    QVector<QLabel *> labels;
    QString current;
    QLabel *title, *position, *summary, *pageHeading, *empty;
    ui::ListHeader *listHeader;
    ui::CellButton *moreButton;
    QVector<ContentsList> availableLists;
    ui::ModalOverlay *listMenu = nullptr;
    ContentsList listMode = ContentsList::Chapters;
    ui::CellButton *close;
    ui::PagerBar *pager;
    int page = 0, rows = 1;
    bool collapsible = true;
    int startRow = -1, endRow = -1, firstMainPage = -1, lastMainPage = -1;
};

class ChoiceScreen : public kobalt::ui::Panel
{
public:
    enum class Mode { Chapters, Fonts, Sizes };
    std::function<void(int)> boundaryRequested;
    std::function<QString(int)> pageLabel, printedLabel;

    void refreshPageLabels() { contents->refreshPageLabels(); }

    std::function<void(const QString &)> selected;
    std::function<void()> back, changed;
    std::function<void(const QString &, bool instructions)> defaultRequested;
    QJsonObject fontSamples() const;
    void setFontAppearance(const ui::SampleAppearance &appearance);
    explicit ChoiceScreen(QWidget *parent, const ReaderPanelEvents &events = {});
    ~ChoiceScreen() override;
    void showChoices(const QString &heading, QVector<Choice> choices, const QString &current = {},
                     Mode presentation = Mode::Chapters,
                     ChapterGroups groups = ChapterGroups::Current);
    void setDropdownGeometry(const QRect &bounds);

    void setListMode(ContentsList active, const QVector<ContentsList> &available,
                     bool useScreens = false)
    {
        contents->useScreens = useScreens;
        contents->setListMode(active, available);
    }

    std::function<void(ContentsList)> switchList;
    std::function<void(const QString &)> previewImage;

    void showPrintedPageInput(const QHash<QString, QString> &pages, bool hasOtherLabels,
                              std::function<void(QString)> jump, std::function<void()> other)
    {
        contents->showPrintedPageInput(pages, hasOtherLabels, std::move(jump), std::move(other));
    }

    void setChapterPosition(const QString &text);
    void setChapterPages(const QVector<int> &pages);

    void setChapterBoundaries(int start, int end, int firstPage, int lastPage)
    {
        contents->setBoundaries(start, end, firstPage, lastPage);
    }

    void selectValue(const QString &value);
    int chapterPage() const;
    int fontPanelHeight() const;

    bool isFontPicker() const { return mode == Mode::Fonts; }

    void setFontGeometry(const QRect &bounds);

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    int pageCount() const;
    int itemIndex(int row) const;
    int pageForIndex(int index) const;
    void layoutChoices();
    QVector<Choice> items;
    ui::SampleAppearance fontAppearance;
    QVector<QVector<int>> fontPages;
    QVector<QPushButton *> buttons;
    QVector<kobalt::ui::SampleLabel *> labels;
    QVector<ui::ListRow *> sizeRows;
    QString selectedValue;
    Mode mode = Mode::Chapters;
    int page = 0, pageSize = 1;
    bool fittingHeight = false;
    void redraw();
    ChapterContents *contents;
    struct FontPageStyle;
    std::unique_ptr<FontPageStyle> fontPageStyle;
    void redrawFonts();
    void presentFontButton(int row, const Choice &item, const QRect &bounds);
    bool refreshFontButtonSelection();
    ui::Panel *fontHeader;
    QPushButton *fontClose;
    QLabel *fontTitle, *fontSection;
    ui::Panel *fontSectionBar;
    ui::PagerBar *fontPager;
};

} // namespace kobalt
