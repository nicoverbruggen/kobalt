#pragma once
#include "platform/api/page_buttons.h"
#include "settings/page_navigation.h"
#include <array>
#include <functional>

class QWidget;

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
} // namespace kobalt::ui

namespace kobalt::reader {
namespace controlLabels {
QString actionLabel(int direction);
QString barButtons(pageNavigation::BarButtons mode);
QString navigation(pageNavigation::Mode mode);
QString tapZone(tapZones::Layout layout);
QString menuView(pageNavigation::MenuView mode);
QString tappableLinks(const QString &mode);
QString footnoteDetection(bool more);
QString annotationInteraction(const QString &mode);
QString chapterGroups(const QString &mode);
} // namespace controlLabels

class ControlsPage
{
public:
    ControlsPage() = default;
    ControlsPage(const ControlsPage &) = delete;
    ControlsPage &operator=(const ControlsPage &) = delete;

    enum class Row {
        PageNavigation,
        HardwareButtons,
        TapZones,
        LongPress,
        MenuView,
        TappableLinks,
        FootnoteDetection,
        AnnotationInteraction,
        ChapterGroups,
        NavigationBar
    };

    struct Draft
    {
        bool edgeLight = false, lightFeedback = false, minimalAnnotation = false;

        static Draft load(const QJsonObject &preferences);
        void applyToPreferences(QJsonObject &next) const;
    };

    void build(QWidget *page, bool lightSupported, bool screenBrightness, bool warmthSupported);
    void showFeatures(bool navigate, bool annotations);
    void updateButtonControls(const pageButtons::Buttons &buttons, const QJsonObject &preferences);
    // The reader updates the navigation bar caption and the page scrubber together.
    void showCaptions(const QJsonObject &preferences, bool pageButtons,
                      const std::function<void()> &showNavigationBar);
    void showPageNavigation(const QJsonObject &preferences, bool pageButtons);
    void showTapZones(const QJsonObject &preferences);
    void showLongPress(int duration);
    void showTappableLinks(const QJsonObject &preferences);
    void showFootnoteDetection(const QJsonObject &preferences);
    void showAnnotationInteraction(const QJsonObject &preferences);
    void showNavigationBar(pageNavigation::BarButtons mode);
    void showChapterGroups(const QJsonObject &preferences);
    void showMenuView(const QJsonObject &preferences);
    std::function<void(Row)> requested;

    // A book can open and apply Settings without building Controls. Preserve
    // these values independently of the rows that open their own dialogs.
    void setDraft(Draft value);
    Draft draft() const;

private:
    void setCaption(Row row, const QString &label);
    Draft initial;
    std::array<ui::CaptionButton *, int(Row::NavigationBar) + 1> rowButtons{};
    QWidget *annotationHeading = nullptr, *navigationBarHeading = nullptr;
    ui::DescribedOption *edgeLightOption = nullptr, *lightGestureFeedbackOption = nullptr,
                        *minimalAnnotationOption = nullptr;
};
} // namespace kobalt::reader
