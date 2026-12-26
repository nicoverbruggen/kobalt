#pragma once
#include "app/reader/navigation/chapter_contents.h"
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

#include "choice.h"

namespace kobalt {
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

    ui::ModalOverlay *listPopup() const { return contents->listPopup(); }

    void showPrintedPageInput(const QHash<QString, QString> &pages, bool hasOtherLabels,
                              std::function<void(QString)> jump, std::function<void()> other)
    {
        contents->showPrintedPageInput(pages, hasOtherLabels, std::move(jump), std::move(other));
    }

    void setChapterPosition(const QString &text);
    void refreshChapters(const QVector<ChapterLink> &chapters);

    void setChapterBoundaries(int start, int end, int firstPage, int lastPage)
    {
        contents->setBoundaries(start, end, firstPage, lastPage);
    }

    void selectValue(const QString &value);
    int chapterPage() const;
    int fontPanelHeight() const;

    bool isFontPicker() const { return mode == Mode::Fonts; }

    QAbstractButton *activatedButton() const { return contents->activatedButton(); }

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
