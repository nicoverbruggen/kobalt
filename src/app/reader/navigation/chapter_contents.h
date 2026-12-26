#pragma once
#include "model/chapter.h"
#include "platform/api/reader_panel_events.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include <QJsonObject>
#include <QStringList>
#include <functional>
#include <memory>

namespace kobalt::ui {
class ModalOverlay;
}

#include "app/reader/panels/choice.h"

namespace kobalt {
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

    ui::ModalOverlay *listPopup() const { return listMenu; }

    void showPrintedPageInput(const QHash<QString, QString> &pages, bool hasOtherLabels,
                              std::function<void(QString)> jump, std::function<void()> other);
    std::function<void(ContentsList)> switchList;
    std::function<void(const QString &)> previewImage;
    void setPosition(const QString &text);
    void refreshChapters(const QVector<ChapterLink> &chapters);
    void setBoundaries(int start, int end, int firstPage, int lastPage);

    int currentPage() const { return page; }

    std::function<void(int)> boundaryRequested;
    std::function<QString(int)> pageLabel, printedLabel;

    void refreshPageLabels() { redraw(); }

    std::function<void(const QString &)> selected;
    std::function<void()> back, changed;

    QAbstractButton *activatedButton() const { return activated.data(); }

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
    QPointer<QAbstractButton> activated;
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
} // namespace kobalt
