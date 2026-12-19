#pragma once
#include "navigation_destination.h"
#include "ui/controls/panel.h"
#include "ui/controls/widget_traits.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/buttons/caption_button.h"
#include <QBoxLayout>

namespace kobalt::reader {
class ZenFrame;

class BottomNavigation : public ui::Panel, public ui::WidgetTraits
{
public:
    explicit BottomNavigation(QWidget *parent);
    void clearBook();
    std::function<void(NavigationDestination)> activated;
    void select(int destination, bool enabled, bool lightAvailable);
    static int barHeight();
    void setPanelOpen(bool open);
    void setProgressAttached(bool attached);
    void setTextFace(const QString &face);
    void setReturnLabel(const QString &label, const QString &note, bool besideTabs = false,
                        const QString &compactLabel = {}, const QString &chapter = {});
    void setLightTab(bool shown);
    void setDefaultView(int destination, bool navigateEnabled = true, bool statsEnabled = true);
    void setLabelsHidden(bool hidden);
    void setZen(bool zen, bool annotations, bool bookmarks, bool annotating, bool bookmarksOpen,
                bool annotateAvailable, bool bookmarksAvailable, bool annotationsOnly);

    bool zenMode() const { return zen; }

    // Under a full-screen view, Zen mode's tabs keep their cells but lose the
    // rounded frame: the view's heavy rule runs above them.
    void setZenAttached(bool attached);

    // The width of each tab in Zen mode's centered group.
    int zenCellWidth(int available) const;
    int zenTabCount() const;
    std::function<void()> returnRequested;
    std::function<void()> stayRequested;
    int navigationHeight() const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // Shows the labels unless the option hides them or one does not fit.
    void updateLabels();
    bool panelOpen = false;
    bool progressAttached = false;
    bool labelsHidden = false;
    bool zen = false;
    bool zenAnnotating = false, zenBookmarksOpen = false, zenAnnotateAvailable = true,
         zenBookmarksAvailable = true;
    QVector<QPushButton *> tabs;
    QBoxLayout *rows;
    QBoxLayout *tabLayout = nullptr;
    ZenFrame *zenFrame = nullptr;
    ui::CaptionButton *returnButton;
    ui::CellButton *stay;
    QWidget *returnRow;
};
} // namespace kobalt::reader
