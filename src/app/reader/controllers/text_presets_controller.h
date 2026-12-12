#pragma once
#include "app/reader/settings/text_presets_panel.h"
#include "platform/api/keyboard_controller.h"
#include "reading/style_sample.h"
#include "settings/text_presets.h"
#include "ui/dialogs/modals.h"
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

namespace reader {
class AppearanceEditSession;
class SettingsPanel;

// One per book. The tile cache and the applied preset survive overlay rebuilds.
// The window owns the widgets and attaches the panels as it builds them.
class TextPresetsController final : public QObject
{
public:
    using Written = std::function<void(const QJsonObject &, bool)>;

    struct Callbacks
    {
        std::function<void(const QJsonObject &, Written)> writePreferences;
        std::function<void(std::function<void(ReaderSession &)>)> mutateAppearance;
        std::function<void()> refresh;
        std::function<void()> fitVisibleAppearance;
        std::function<void()> fitSettings;
        std::function<QRect()> galleryBounds;
        std::function<bool()> darkTheme;
    };

    TextPresetsController(QWidget &surface, ReadingBook &book,
                          AppearanceEditSession &appearanceEdit, QJsonObject &preferences,
                          const KeyboardFactory &keyboard, Callbacks callbacks);
    ~TextPresetsController() override;
    void attachSection(TextPresetSection &section);
    void attachSettings(SettingsPanel &panel);
    void sync();
    void showSettings();
    void openNewBookText();
    void cancelPreviews();
    void detachPanels();

    QWidget *galleryWidget() const { return textPresetGallery.data(); }

    QWidget *editorWidget() const { return textPresetEditor.data(); }

    QWidget *actionsWidget() const { return textPresetActions.data(); }

private:
    QWidget &surface;
    ReadingBook &book;
    ReaderSession *const session;
    AppearanceEditSession &appearanceEdit;
    QJsonObject &preferences;
    const KeyboardFactory &keyboard;
    const Callbacks callbacks;
    SettingsPanel *general = nullptr;
    QPointer<TextPresetSection> presetSection;
    QPointer<TextPresetGallery> textPresetGallery;
    QPointer<ui::ChoiceModal> textPresetEditor;
    QPointer<ui::ModalOverlay> textPresetActions;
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
    // The gallery page whose previews are rendering or shown, as the sample
    // keys of its previews, and the flag that stops its renders when another
    // page or a close replaces it.
    QVector<QByteArray> previewKeys;
    std::shared_ptr<std::atomic_bool> previewRender;
    // The preset's sample on the fixed tile canvas. It depends only on the
    // preset, so its tile is the same on every device and in every book.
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
    // Draws the missing tiles of the user's presets.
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
    void closeGallery();
};
} // namespace reader
} // namespace kobalt
