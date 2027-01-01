#pragma once
#include "app/reader/settings/settings_draft.h"
#include "app/reader/settings/styling_samples.h"
#include "app/reader/dictionaries/dictionary_settings.h"

namespace kobalt {
class Acknowledgments;

namespace library {
class LibraryView;
class LibrarySync;
class LibrarySleep;

// A Library opening owns a fresh draft and the same panel and sheets as the reader.
// No reading session or book record participates in the edit.
class LibrarySettings final : public ui::Panel
{
public:
    LibrarySettings(LibraryView &library, ReaderHostServices services,
                    const EngineFontInputs &inputs, const QString &accountPath);
    ~LibrarySettings() override;
    void open();
    void dismiss();
    void finishForOpen(std::function<void(bool)> ready);
    void prepareForSleep();
    void pageButton(int direction);
    std::function<void()> closed;
    std::function<DictionaryManager *()> dictionaryManager;
    std::function<void(const QJsonObject &, const QJsonObject &, std::function<void(bool)>)> save;

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    ReaderHostServices host;
    QJsonObject preferences, original;
    reader::SettingsDraft draft;
    reader::StylingSamples stylingSamples;
    reader::DictionarySettings dictionaries;
    reader::SettingsPanel *panel;
    std::unique_ptr<LibrarySync> sync;
    std::unique_ptr<LibrarySleep> sleepSettings;
    const QString accountPath;
    Acknowledgments *credits = nullptr;
    QVector<ReadingFont> fonts;
    QStringList families;
    std::function<void(bool)> pendingOpen;
    bool saving = false;
    bool buttons = false, warmth = false;
    void fit();
    void previewIconColor();
    void previewTheme();
    void apply(std::function<void()> afterSave = {});
    void saveFailed(std::function<void()> afterSave);
    void bind(reader::SettingsPanelInputs &inputs);
    void showPage(reader::SettingsPage page);
    void openTextSize();
    QString dictionaryDefault() const;
    void openFont(const QString &key);
    void openTheme(reader::ThemingPage::Row row);
    void openControl(reader::ControlsPage::Row row);
    void newBookText();
    void timeout();
    void gesture();
    void refreshMode(bool strength);
    void swipeLimits();
    void choose(const QString &name, const QString &title, const QString &hint,
                const QStringList &labels, int current, std::function<void(int)> selected,
                const QStringList &descriptions = {});
    ui::ModalOverlay *activeModal() const;
};
} // namespace library
} // namespace kobalt
