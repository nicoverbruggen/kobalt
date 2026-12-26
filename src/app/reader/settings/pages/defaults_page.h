#pragma once
#include <QJsonObject>
#include <QStringList>
#include <functional>

class QWidget;

namespace kobalt::ui {
class CaptionButton;
}

namespace kobalt::reader {
class DefaultsPage
{
public:
    DefaultsPage() = default;
    DefaultsPage(const DefaultsPage &) = delete;
    DefaultsPage &operator=(const DefaultsPage &) = delete;

    enum class Restore { Book, Appearance, Presets };

    struct Actions
    {
        std::function<void()> newBookTextRequested;
        std::function<void(const QString &)> fontRequested;
        std::function<void(Restore)> restoreConfirmed;
        bool library = false;
    };

    void build(QWidget *content, const std::function<void(Restore)> &askRestore);
    void bind(const Actions &bindings);
    void setNewBookText(const QString &caption);
    void showFonts(const QString &face, const QJsonObject &families, const QStringList &defaults,
                   const std::function<void(ui::CaptionButton *, const QString &)> &sample);
    void resetRestoreButtons();
    void focusRestore(Restore which);
    bool confirmRestore(Restore which);

private:
    Actions actions;
    ui::CaptionButton *textForNewBooksButton = nullptr, *defaultFontButton = nullptr;
    ui::CaptionButton *serifFontButton = nullptr, *sansFontButton = nullptr,
                      *monoFontButton = nullptr;
    ui::CaptionButton *resetDefaults = nullptr, *resetPresets = nullptr, *resetBook = nullptr;
};
} // namespace kobalt::reader
