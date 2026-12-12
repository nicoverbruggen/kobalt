#pragma once
#include <QString>
#include <functional>

class QBoxLayout;
class QWidget;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
class Panel;
} // namespace kobalt::ui

namespace kobalt::reader {
// Qt owns the controls. The page shares the panel's heading and uses a
// separate leave bar in portrait, outside the paged settings rows.
class ZenPage
{
public:
    ZenPage() = default;
    ZenPage(const ZenPage &) = delete;
    ZenPage &operator=(const ZenPage &) = delete;

    struct Actions
    {
        std::function<void(bool)> darkChanged;
        std::function<void()> lightRequested, leaveRequested, aboutRequested;
    };

    void build(QWidget *content, QWidget *column, QBoxLayout *heading, QWidget *close,
               const std::function<void(QWidget *)> &widgetCreated);
    void bind(bool warmthSupported, Actions actions);
    void setMarkVisible(bool visible);
    int fitLeave(bool shown, bool landscape, const std::function<void(QWidget *)> &widgetCreated);

    // Tests shorten or pause the three steps without changing the press and release path.
    static int holdStep(const QWidget *button);
    static bool setHoldInterval(QWidget *button, int milliseconds);

    void setDarkMode(bool checked, bool enabled);
    // Return true when the visible rows changed and the panel needs another fit.
    bool setLightAvailable(bool available);
    bool setSync(bool show, bool enabled, const QString &last, const QString &automatic);
    // The sync controller attaches these independently of the full Sync page.
    std::function<void()> syncRequested, scheduleRequested;

private:
    class HoldButton;
    Actions actions;
    QWidget *page = nullptr, *closeButton = nullptr, *markBox = nullptr, *syncSection = nullptr;
    ui::Panel *leaveBar = nullptr;
    HoldButton *leave = nullptr;
    QBoxLayout *headingLayout = nullptr, *leaveLayout = nullptr;
    ui::DescribedOption *darkOption = nullptr;
    ui::CaptionButton *lightButton = nullptr, *syncButton = nullptr, *automaticButton = nullptr;
};
} // namespace kobalt::reader
