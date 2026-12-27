#pragma once
#include "app/reader/settings/controls/mode_options.h"
#include "app/reader/settings/settings_check.h"
#include "platform/api/page_animation_support.h"
#include <functional>
#include <memory>

namespace kobalt::ui {
class CaptionButton;
class DescribedOption;
} // namespace kobalt::ui

namespace kobalt::reader {
// Qt owns the controls. Preparing them before a book opens does not bind
// them to a reader or change its draft.
class DisplayPage
{
public:
    struct Checks
    {
        SettingsCheck &dark, &animations, &zen, &bold;
    };

    struct Actions
    {
        std::function<void()> textSizeRequested, refreshRequested, columnsRequested;
        std::function<void()> readingTimeoutRequested;
        std::function<void(bool)> darkChanged, boldChanged;
    };

    void build(QWidget *content, PageAnimationSupport animations, bool screenRefreshSupported,
               bool readingTimeoutSupported);
    void setAnimationSupport(PageAnimationSupport support);
    // The checks belong to the reader. Detach before replacing the controls
    // or destroying the reader, keeping the values for the next binding.
    void bind(QObject *context, Checks checks, Actions actions);
    void detach();
    void fitWidth(int width);
    void leaveZen();
    void setDarkEnabled(bool enabled);
    void setColumns(bool landscape);

    bool hasRefresh() const { return refreshButton != nullptr; }

    void setRefresh(bool visible, const QString &caption);
    void setTextSizeCaption(const QString &caption);
    void setReadingTimeout(int minutes);
    static QString readingTimeoutLabel(int minutes);
    QWidget *textSizeAnchor() const;

private:
    std::unique_ptr<ModeOptions> modes;
    QCheckBox *zenModeOption = nullptr, *darkOption = nullptr, *bionicOption = nullptr;
    ui::DescribedOption *animationOption = nullptr;
    ui::CaptionButton *textSizeButton = nullptr, *columnsButton = nullptr, *refreshButton = nullptr;
    ui::CaptionButton *readingTimeoutButton = nullptr;
    QVector<QMetaObject::Connection> connections;
    QVector<SettingsCheck *> boundChecks;
};
} // namespace kobalt::reader
