#pragma once
#include "app/reader/controllers/overlay_manager.h"
#include "text_preset_section.h"
#include "text_preset_gallery.h"
#include "text_preset_view.h"
#include "platform/api/keyboard_controller.h"
#include "reading/style_sample.h"
#include "settings/text_presets.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include <QObject>
#include <QPointer>
#include <atomic>
#include <functional>
#include <memory>

namespace kobalt {
class ReadingBook;
class ReaderSession;

namespace storage {
class PreviewStore;
}

namespace ui {
struct ThemeColors;
}

namespace reader {
QImage presetTileImage(const QImage &sample, QSize size, const ui::ThemeColors &colors);

class AppearanceController;
class SettingsPanel;

// One per book. The tile cache and the applied preset survive overlay rebuilds.
// The window owns the widgets and attaches the panels as it builds them.
class TextPresetsController final : public QObject
{
public:
    struct Callbacks
    {
        std::function<void(const QJsonObject &)> applyPreferences;
        std::function<void()> refresh;
        std::function<void()> fitVisibleAppearance;
        std::function<void()> fitSettings;
        std::function<QRect()> galleryBounds;
        std::function<bool()> darkTheme;
    };

    TextPresetsController(QWidget &surface, ReadingBook &book, AppearanceController &appearanceEdit,
                          QJsonObject &preferences, const KeyboardFactory &keyboard,
                          Callbacks callbacks);
    ~TextPresetsController() override;
    void attachSection(TextPresetSection &section);
    void attachSettings(SettingsPanel &panel);
    void sync();
    void showSettings();
    void openNewBookText();
    // Fits an open grid to the reader's current size.
    void placeGallery();
    void addOverlays(OverlayManager::Inventory &inventory) const;

    bool ownsPageButtons(const QWidget *view) const { return view == textPresetGallery.data(); }

    void detachPanels();

private:
    QWidget &surface;
    ReadingBook &book;
    ReaderSession *const session;
    AppearanceController &appearanceEdit;
    QJsonObject &preferences;
    const KeyboardFactory &keyboard;
    const Callbacks callbacks;
    SettingsPanel *general = nullptr;
    QPointer<TextPresetSection> presetSection;
    QPointer<TextPresetGallery> textPresetGallery;
    QPointer<ui::ChoiceModal> textPresetEditor;
    QPointer<ui::ModalOverlay> textPresetActions;
    QPointer<ui::ChoiceModal> deleteDialog;
    QPointer<ui::NoticeModal> limitNotice;
    std::unique_ptr<KeyboardController> presetKeyboard;
    // The presets the All grid shows: the saved ones, or for Text for new
    // books also the book defaults and the last book's text.
    QVector<textpresets::Preset> galleryEntries;
    bool choosingNewBook = false;

    ReaderSession *currentSettings();
    TextPresetView presetView(const textpresets::Preset &preset);
    void applyPreset(const QString &id);
    void savePresets(QJsonObject next, const QVector<textpresets::Preset> &presets,
                     std::function<void()> saved = {});
    void updatePreset(const QString &id);
    void saveNewPreset();
    void editName(const QString &id);
    // Size, theme, preset IDs and sample keys for the current page.
    QVector<QByteArray> previewKeys;
    std::shared_ptr<std::atomic_bool> previewRender;
    // previewsFor chooses whether to keep the heading before computing the cache key.
    TextSampleRequest sampleRequest(const textpresets::Preset &preset);

    struct Preview
    {
        QString id;
        TextSampleRequest request;
        // Everything that decides the sample's pixels.
        QByteArray tile;
    };

    QVector<Preview> previewsFor(const QVector<textpresets::Preset> &presets,
                                 const QStringList &ids);
    // Draws the sample on the engine worker, keeps it and calls `finished`
    // with it, or with a null image when it failed.
    void drawTile(const Preview &preview, std::function<void(const QImage &)> finished);
    // Draws the missing tiles of the user's presets in the list. Memory holds
    // only some tiles, so pass the presets that changed, not a full list.
    void drawTiles(const QVector<textpresets::Preset> &presets);
    storage::PreviewStore &tiles();
    std::unique_ptr<storage::PreviewStore> tileStore;
    // The presets, the one in force and whether the text differs from it.
    void presetChoice(QVector<textpresets::Preset> *presets, QString *selected, bool *modified);
    void setGalleryPresets(TextPresetGallery *gallery, const QVector<textpresets::Preset> &presets,
                           const QString &selected);
    void showActions(const QString &id);
    void confirmDelete(const QString &id);
    void openGallery();
    void renderGallery();
    void cancelPreviews();
    void closeGallery();
};
} // namespace reader
} // namespace kobalt
