#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/dialogs/choice_modal.h"
#include "text_presets_controller.h"
#include "platform/api/keyboard_state.h"
#include "appearance_controller.h"
#include "reading/appearance_settings.h"
#include "reading/reading_book.h"
#include "storage/preview_store.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include "platform/api/display_refresh.h"
#include "settings_panel.h"
#include "text_preset_section.h"
#include "text_preset_gallery.h"
#include "text_preset_view.h"
#include "assets/font_catalog.h"
#include "reading/style_sample.h"
#include "reading/style_sample_cache.h"
#include "settings/text_presets.h"
#include "support/qt_compat.h"
#include "support/percentage_text.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/look.h"
#include "ui/dialogs/action_menu.h"
#include "ui/style/font_preview.h"
#include "ui/style/metrics.h"
#include "ui/style/scale.h"

#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
namespace strings = kobalt::strings;
namespace metrics = kobalt::ui::metrics;
using textpresets::Preset;

namespace {
// Nickel clears a QLineEdit's selection immediately before forwarding a key.
// Keep that selection for the synchronous key delivery, but let a tap or a
// later event leave the cursor wherever the user put it.
class PresetNameEdit final : public QLineEdit
{
public:
    explicit PresetNameEdit(QWidget *parent) : QLineEdit(parent)
    {
        connect(this, &QLineEdit::textChanged, this, [this] { forgetSelection(); });
        connect(this, &QLineEdit::selectionChanged, this, [this] {
            if (hasSelectedText()) {
                start = selectionStart();
                length = selectedText().size();
                ++revision;
            } else {
                const auto pending = revision;
                qt::later(0, this, [this, pending] {
                    if (revision == pending)
                        forgetSelection();
                });
            }
        });
    }

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (platform::nativeKeyboardEditor(this) && !hasSelectedText() && start >= 0)
            setSelection(start, length);
        forgetSelection();
        QLineEdit::keyPressEvent(event);
        if (hasSelectedText()) {
            start = selectionStart();
            length = selectedText().size();
            ++revision;
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        forgetSelection();
        QLineEdit::mousePressEvent(event);
    }

private:
    void forgetSelection()
    {
        start = -1;
        length = 0;
        ++revision;
    }

    int start = -1, length = 0;
    quint64 revision = 0;
};

QString presetDetail(const Preset &preset)
{
    return textpresets::sizeLabel(preset.halfPoints) + QStringLiteral(" · ")
            + strings::percentage(preset.lineSpacing);
}

QString presetSummary(const Preset &preset)
{
    return fontDisplayName(preset.fontFace) + QStringLiteral(" · ") + presetDetail(preset);
}

// Preset tiles are drawn once on this canvas, whatever the device, and
// scaled to the gallery's tiles. Its pixels are at 300 PPI, so a preset's
// text size in points decides its size on the canvas.
constexpr int sampleCanvasPpi = 300;
constexpr int sampleCanvasWidth = 680, sampleCanvasHeight = 480;
constexpr int sampleMargin = 32;

} // namespace

// A gallery tile: the top of a preset's sample, scaled to the tile's width
// and drawn in the theme's ink on its paper.
QImage presetTileImage(const QImage &sample, QSize size, const ui::ThemeColors &colors)
{
    if (sample.isNull() || size.isEmpty())
        return {};
    const auto source = sample.convertToFormat(QImage::Format_RGB32);
    if (source.isNull())
        return {};
    QImage grey(source.size(), QImage::Format_Indexed8);
    if (grey.isNull())
        return {};
    for (int y = 0; y < source.height(); ++y) {
        const auto *from = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        auto *to = grey.scanLine(y);
        for (int x = 0; x < source.width(); ++x)
            to[x] = uchar(qGray(from[x]));
    }
    // The sample's black becomes the ink and its white the paper.
    const auto ink = colors.ink, paper = colors.paper;
    QVector<QRgb> table(256);
    for (int level = 0; level < 256; ++level) {
        const auto mix = [level](int dark, int light) {
            return (dark * (255 - level) + light * level + 127) / 255;
        };
        table[level] = qRgb(mix(ink.red(), paper.red()), mix(ink.green(), paper.green()),
                            mix(ink.blue(), paper.blue()));
    }
    grey.setColorTable(table);
    const auto scaled = grey.scaledToWidth(size.width(), Qt::SmoothTransformation);
    if (scaled.isNull())
        return {};
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    image.fill(paper);
    const int height = qMin(scaled.height(), size.height() - ui::px(12));
    if (height <= 0)
        return image;

    // Smooth scaling can leave a partly transparent pixel at the edge of every row.
    // Draw on paper before looking for the blank row above a cut line.
    QPainter painter(&image);
    painter.drawImage(QPoint(), scaled, QRect(0, 0, size.width(), height));
    const auto hasInk = [&image, paper](int y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (row[x] != paper.rgb())
                return true;
        return false;
    };
    int visible = height;
    while (visible > 0 && hasInk(visible - 1))
        --visible;
    painter.fillRect(0, visible, image.width(), height - visible, paper);
    painter.end();
    return image;
}

TextPresetsController::TextPresetsController(QWidget &surface, ReadingBook &book,
                                             AppearanceController &appearanceEdit,
                                             QJsonObject &preferences,
                                             const KeyboardFactory &keyboard, Callbacks callbacks)
    : surface(surface),
      book(book),
      session(book.session()),
      appearanceEdit(appearanceEdit),
      preferences(preferences),
      keyboard(keyboard),
      callbacks(std::move(callbacks))
{
}

TextPresetsController::~TextPresetsController()
{
    detachPanels();
}

void TextPresetsController::addOverlays(OverlayManager::Inventory &inventory) const
{
    using Role = OverlayManager::Role;
    using Removal = OverlayManager::Removal;
    // The feature raises its own dialogs over the gallery. The window must
    // not raise them over another popup when it restacks the reader.
    inventory.add({
            { textPresetGallery.data(), Role::Panel, Removal::Dialogs },
            { textPresetEditor.data(), Role::Panel, Removal::Dialogs },
            { textPresetActions.data(), Role::Panel, Removal::Dialogs },
            { deleteDialog.data(), Role::Panel, Removal::Dialogs },
            { limitNotice.data(), Role::Panel, Removal::Dialogs },
    });
}

void TextPresetsController::cancelPreviews()
{
    if (previewRender)
        previewRender->store(true);
    previewRender.reset();
    previewKeys.clear();
}

void TextPresetsController::detachPanels()
{
    cancelPreviews();
    // The window can still deliver widget events as it hides its children.
    if (presetSection) {
        presetSection->toggled = {};
        presetSection->chosen = {};
        presetSection->held = {};
        presetSection->saveAsRequested = {};
        presetSection->updateRequested = {};
        presetSection->allRequested = {};
        presetSection.clear();
    }
    if (textPresetGallery) {
        textPresetGallery->closed = {};
        textPresetGallery->chosen = {};
        textPresetGallery->held = {};
        textPresetGallery->saveRequested = {};
        textPresetGallery->pageChanged = {};
        textPresetGallery.clear();
    }
    const auto detach = [this](ui::ModalOverlay *dialog) {
        if (!dialog)
            return;
        dialog->dismissed = {};
        for (auto *child : dialog->findChildren<QObject *>())
            QObject::disconnect(child, nullptr, this, nullptr);
    };
    detach(textPresetEditor);
    detach(textPresetActions);
    detach(deleteDialog);
    detach(limitNotice);
    textPresetEditor.clear();
    textPresetActions.clear();
    deleteDialog.clear();
    limitNotice.clear();
    if (presetKeyboard)
        presetKeyboard->submitted = {};
    presetKeyboard.reset();
    general = nullptr;
    choosingNewBook = false;
}

void TextPresetsController::attachSettings(SettingsPanel &panel)
{
    general = &panel;
}

ReaderSession *TextPresetsController::currentSettings()
{
    return appearanceEdit.edited() && appearanceEdit.preview()
                    && appearanceEdit.previewState() != AppearanceController::PreviewState::Failed
            ? appearanceEdit.preview()
            : session;
}

TextPresetView TextPresetsController::presetView(const Preset &preset)
{
    TextPresetView view;
    view.id = preset.id;
    view.name = preset.name;
    view.detail = presetDetail(preset);
    const auto face =
            preset.fontFace.isEmpty() ? QString::fromLatin1(defaultFontFace) : preset.fontFace;
    for (const auto &font : currentSettings()->fontCatalog())
        if (font.family.compare(face, Qt::CaseInsensitive) == 0) {
            view.font = ui::fontPreviewSource(font.family, font.files);
            view.thickness = qBound(0, preset.weightSteps, 12);
            if (font.weightAxis.available())
                view.axisWeight =
                        qBound(font.weightAxis.minimum, preset.fontWeight, font.weightAxis.maximum);
            break;
        }
    return view;
}

void TextPresetsController::attachSection(TextPresetSection &section)
{
    presetSection = &section;
    presetSection->toggled = [this] {
        auto next = preferences;
        next[textpresets::rowKey] = !presetSection->isOpen();
        callbacks.writePreferences(next, [this](const QJsonObject &applied, bool saved) {
            if (!saved)
                return;
            preferences = applied;
            sync();
            // While the preview opens, refresh skips the appearance controls and their layout.
            if (appearanceEdit.previewState() == AppearanceController::PreviewState::Opening)
                callbacks.fitVisibleAppearance();
            callbacks.refresh();
        });
    };
    presetSection->chosen = [this](const QString &id) { applyPreset(id); };
    presetSection->held = [this](const QString &id) { showActions(id); };
    presetSection->saveAsRequested = [this] { saveNewPreset(); };
    presetSection->updateRequested = [this] { updatePreset(book.textPreset()); };
    presetSection->allRequested = [this] { openGallery(); };
}

void TextPresetsController::presetChoice(QVector<Preset> *presets, QString *selected,
                                         bool *modified)
{
    *presets = textpresets::load(preferences);
    const auto state = currentSettings()->requestedAppearance().fields();
    const QString applied = book.textPreset();
    selected->clear();
    for (const auto &preset : *presets)
        if (textpresets::matches(preset, state) && (selected->isEmpty() || preset.id == applied))
            *selected = preset.id;
    *modified = false;
    if (selected->isEmpty() && textpresets::find(*presets, applied)) {
        *selected = applied;
        *modified = true;
    }
}

void TextPresetsController::setGalleryPresets(TextPresetGallery *gallery,
                                              const QVector<Preset> &presets,
                                              const QString &selected)
{
    QVector<TextPresetView> all;
    for (const auto &preset : presets)
        all.append(presetView(preset));
    gallery->setPresets(
            all, selected,
            // The first cell always offers Save current text.
            true,
            presetSummary(textpresets::capture(currentSettings()->requestedAppearance().fields())));
}

void TextPresetsController::sync()
{
    QVector<Preset> presets;
    QString selected;
    bool modified = false;
    presetChoice(&presets, &selected, &modified);
    // A book whose text matches a preset uses that preset, even when it got
    // there without a tap, so a later change shows as a change to it.
    if (!selected.isEmpty() && !modified && selected != book.textPreset())
        book.setTextPreset(selected);
    // The bar is built with the Text controls.
    if (!presetSection)
        return;
    QVector<TextPresetView> cards;
    int selectedIndex = -1;
    for (int index = 0; index < presets.size(); ++index) {
        if (presets[index].id == selected)
            selectedIndex = index;
        if (index < TextPresetSection::cardCount)
            cards.append(presetView(presets[index]));
    }
    // The cards keep their order. A preset further down takes the last card.
    if (selectedIndex >= TextPresetSection::cardCount && !cards.isEmpty())
        cards.last() = presetView(presets[selectedIndex]);
    const auto *chosen = textpresets::find(presets, selected);
    presetSection->setState(cards, selected, chosen ? chosen->name : QString(), modified,
                            preferences.value(textpresets::rowKey).toBool(false));
    if (!choosingNewBook)
        galleryEntries = presets;
    if (textPresetGallery && !choosingNewBook)
        setGalleryPresets(textPresetGallery, presets, selected);
}

void TextPresetsController::applyPreset(const QString &id)
{
    const auto presets = textpresets::load(preferences);
    const auto *preset = textpresets::find(presets, id);
    if (!preset || session->temporaryTypography())
        return;
    book.setTextPreset(id);
    // A pending preview can still show the preset we are switching back to.
    if (!appearanceEdit.edited()
        && textpresets::matches(*preset, currentSettings()->requestedAppearance().fields())) {
        sync();
        callbacks.refresh();
        return;
    }
    const auto values = textpresets::values(*preset);
    appearanceEdit.mutate([values](ReaderSession &preview) {
        preview.editAppearance(appearance::Patch(values));
    });
}

void TextPresetsController::savePresets(QJsonObject next, const QVector<Preset> &presets,
                                        std::function<void()> saved)
{
    textpresets::store(next, presets);
    callbacks.writePreferences(
            next, [this, presets, saved = std::move(saved)](const QJsonObject &applied, bool ok) {
                if (!ok) {
                    appearanceEdit.setError(strings::get("text_presets.could_not_save"));
                    callbacks.refresh();
                    return;
                }
                preferences = applied;
                if (saved)
                    saved();
                drawTiles(presets);
                sync();
                if (general && general->isVisible()) {
                    showSettings();
                    callbacks.fitSettings();
                }
                callbacks.refresh();
            });
}

void TextPresetsController::updatePreset(const QString &id)
{
    auto presets = textpresets::load(preferences);
    for (auto &preset : presets) {
        if (preset.id != id)
            continue;
        auto captured = textpresets::capture(currentSettings()->requestedAppearance().fields());
        captured.id = preset.id;
        captured.name = preset.name;
        preset = captured;
        savePresets(preferences, presets, [this, id] { book.setTextPreset(id); });
        return;
    }
}

void TextPresetsController::saveNewPreset()
{
    const auto presets = textpresets::load(preferences);
    if (presets.size() >= textpresets::maximumCount) {
        auto *notice = new ui::NoticeModal(
                &surface,
                { strings::get("text_presets.limit").arg(textpresets::maximumCount),
                  strings::get("text_presets.save_title"),
                  {} },
                { strings::get("common.ok"), "textPresetLimitOk" });
        limitNotice = notice;
        notice->setObjectName("textPresetLimit");
        notice->setDimmed(true);
        notice->setGeometry(surface.rect());
        const auto close = [notice] {
            notice->hide();
            notice->deleteLater();
        };
        connect(notice->primaryButton(), &QPushButton::clicked, notice, close);
        notice->dismissed = close;
        notice->show();
        notice->raise();
        return;
    }
    editName({});
}

// The save and rename dialogs: a name field, with the widget keyboard where
// the host has no input method. Like the
// Night greeting editor, the card stays above the keyboard.
void TextPresetsController::editName(const QString &id)
{
    if (textPresetEditor)
        return;
    const auto presets = textpresets::load(preferences);
    const auto *existing = textpresets::find(presets, id);
    if (!id.isEmpty() && !existing)
        return;
    auto preset = existing
            ? *existing
            : textpresets::capture(currentSettings()->requestedAppearance().fields());
    auto *dialog = new ui::ChoiceModal(
            &surface,
            { QString(),
              strings::get(existing ? "text_presets.rename_title" : "text_presets.save_title"),
              {} },
            { strings::get("common.cancel"), "textPresetNameCancel" },
            { strings::get("common.save"), "textPresetNameSave" });
    textPresetEditor = dialog;
    dialog->setObjectName("textPresetName");
    dialog->setDimmed(true);
    dialog->setGeometry(surface.rect());
    auto *card = dialog->card();
    auto *editor = new PresetNameEdit(card);
    ui::prepareNativeEditor(editor);
    editor->setObjectName("textPresetNameInput");
    dialog->setFocusProxy(editor);
    editor->setMaxLength(textpresets::maximumName);
    editor->setText(existing ? preset.name : textpresets::suggestedName(presets, preset));
    editor->selectAll();
    editor->setAccessibleName(strings::get("text_presets.name"));
    editor->setInputMethodHints(Qt::ImhNoPredictiveText);
    // The suggested name starts selected; the reader palette shows the
    // selection in ink, not the system's accent colour.
    ui::setLook(editor,
                ui::looks::font(metrics::chrome::labelText)
                        .edged(metrics::control::border, ui::Tone::Disabled)
                        .padded(0)
                        .filled(ui::Tone::Paper)
                        .inked(ui::Tone::Ink));
    editor->setTextMargins(metrics::notice::cardMargins.left(), 0,
                           metrics::notice::cardMargins.right(), 0);
    editor->setMinimumHeight(metrics::chrome::actionHeight);
    auto *inputRow = new QWidget(card);
    auto *inputLayout = new QVBoxLayout(inputRow);
    inputLayout->setContentsMargins(metrics::notice::cardMargins.left(),
                                    metrics::notice::cardMargins.top(),
                                    metrics::notice::cardMargins.right(), metrics::notice::cardGap);
    inputLayout->addWidget(editor);
    // The dialog has no description, so it has no description label. A taken
    // name shows its note here, in the description's type, under the input.
    auto *note = new ui::InterfaceLabel(QString(), inputRow);
    note->setObjectName("textPresetNameNote");
    note->setTextFormat(Qt::PlainText);
    note->setWordWrap(true);
    note->setAlignment(Qt::AlignCenter);
    ui::setTreeLook(note, ui::looks::font(int(metrics::chrome::descriptionText)));
    note->hide();
    inputLayout->addSpacing(metrics::notice::headingGap);
    inputLayout->addWidget(note);
    card->rows()->insertWidget(1, inputRow);
    const auto close = [this, editorDialog = textPresetEditor] {
        if (!editorDialog || editorDialog.data() != textPresetEditor.data())
            return;
        if (presetKeyboard) {
            presetKeyboard->hide();
            presetKeyboard->submitted = {};
        }
        textPresetEditor->hide();
        presetKeyboard.reset();
        textPresetEditor->deleteLater();
        textPresetEditor.clear();
    };
    const auto submit = [this, dialog, editor, note, close, id, preset] {
        auto name = editor->text().simplified();
        auto presets = textpresets::load(preferences);
        if (name.isEmpty())
            name = textpresets::suggestedName(presets, preset);
        if (textpresets::nameTaken(presets, name, id)) {
            note->setText(strings::get("text_presets.name_taken"));
            note->show();
            dialog->fitCard();
            return;
        }
        auto saved = preset;
        saved.name = name;
        if (id.isEmpty()) {
            saved.id = textpresets::newId(presets);
            saved.example = false;
            presets.prepend(saved);
        } else {
            for (auto &entry : presets)
                if (entry.id == id)
                    entry.name = name;
        }
        // Native submission runs inside the controller; close after it returns.
        textPresetEditor->hide();
        qt::later(0, this, close);
        savePresets(preferences, presets, [this, id, created = saved.id] {
            if (id.isEmpty())
                book.setTextPreset(created);
        });
    };
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, close);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, submit);
    connect(editor, &QLineEdit::returnPressed, this, submit);
    dialog->dismissed = close;
    if (keyboard) {
        presetKeyboard = keyboard(dialog, editor);
        presetKeyboard->setSubmitText(strings::get("common.save"));
        presetKeyboard->submitted = submit;
    }
    dialog->show();
    dialog->raise();
    editor->setFocus();
    if (presetKeyboard)
        presetKeyboard->show();
    // Keep the card above the keyboard.
    const auto bounds = presetKeyboard ? platform::keyboardBounds(&surface) : QRect();
    if (!bounds.isEmpty()) {
        const int bottom = dialog->mapFrom(surface.window(), bounds.topLeft()).y();
        // As for the Night greeting: a wider card on a short landscape.
        if (card->height() > bottom && dialog->width() > dialog->height())
            card->fitToWidth(dialog->width() - 2 * int(metrics::notice::sideClearance));
        // On short landscapes, as for the Night greeting, the input row
        // gives up its spacing so the name and actions stay above the keyboard.
        if (card->height() > bottom) {
            inputLayout->setContentsMargins(metrics::notice::cardMargins.left(), 0,
                                            metrics::notice::cardMargins.right(), 0);
            card->fitToWidth(card->width());
        }
        const QRect area(0, 0, dialog->width(), qMax(1, bottom));
        dialog->setCardArea(area);
        // Changed margins invalidate nested layout constraints on the next turn.
        qt::later(0, dialog, [dialog, area] {
            dialog->card()->fitToWidth(dialog->card()->width());
            dialog->setCardArea(area);
        });
    }
    for (auto *widget : dialog->findChildren<QWidget *>())
        platform::textRefresh(widget);
}

TextSampleRequest TextPresetsController::sampleRequest(const Preset &preset)
{
    TextSampleRequest request;
    request.face =
            preset.fontFace.isEmpty() ? QString::fromLatin1(defaultFontFace) : preset.fontFace;
    request.ppi = sampleCanvasPpi;
    request.pixels = qRound(preset.halfPoints * sampleCanvasPpi / 144.0);
    request.lineSpacing = preset.lineSpacing;
    request.alignment = preset.alignment;
    // Automatic hyphenation follows the book, and the sample has no rules.
    request.hyphenate = preset.hyphenation == QLatin1String("on");
    request.extraWeight = qBound(0, preset.weightSteps, 12);
    request.opticalSize = preset.opticalSize;
    // A face without a weight axis is read at its regular weight.
    for (const auto &font : session->fontCatalog())
        if (font.family.compare(request.face, Qt::CaseInsensitive) == 0
            && font.weightAxis.available())
            request.weight =
                    qBound(font.weightAxis.minimum, preset.fontWeight, font.weightAxis.maximum);
    request.canvas = QSize(sampleCanvasWidth, sampleCanvasHeight);
    request.margin = sampleMargin;
    setTextSampleText(request);
    return request;
}

void TextPresetsController::showActions(const QString &id)
{
    const auto presets = textpresets::load(preferences);
    const auto *preset = textpresets::find(presets, id);
    if (!preset || textPresetActions)
        return;
    QVector<ui::ActionMenuItem> items{
        ui::actionItem(strings::get("text_presets.update_from_current"), "textPresetUpdateFrom",
                       ui::ControlIcon::Check, [this, id] { updatePreset(id); }),
        ui::actionItem(strings::get("text_presets.delete"), "textPresetDelete",
                       ui::ControlIcon::Trash, [this, id] { confirmDelete(id); }),
    };
    ui::ActionMenuHeader header;
    header.title = preset->name;
    header.caption = presetSummary(*preset);
    if (textpresets::newBookChoice(preferences) == id)
        header.detail = strings::get("text_presets.used_for_new_books");
    // Rename is the header's edit cell.
    const auto rename =
            ui::actionItem(strings::get("text_presets.rename"), "textPresetRename",
                           ui::ControlIcon::EditHighlight, [this, id] { editName(id); });
    auto *actions = new ui::ActionMenu(&surface, header, items, rename);
    textPresetActions = actions;
    actions->setObjectName("textPresetActions");
    actions->dismissed = [this] {
        if (!textPresetActions)
            return;
        textPresetActions->hide();
        textPresetActions->deleteLater();
        textPresetActions.clear();
    };
    actions->setDimmed(true);
    actions->setGeometry(surface.rect());
    actions->fitCard();
    actions->show();
    actions->raise();
    actions->setFocus();
}

void TextPresetsController::confirmDelete(const QString &id)
{
    const auto presets = textpresets::load(preferences);
    const auto *preset = textpresets::find(presets, id);
    if (!preset)
        return;
    auto *dialog =
            new ui::ChoiceModal(&surface,
                                { strings::get("text_presets.delete_detail"),
                                  strings::get("text_presets.delete_prompt").arg(preset->name),
                                  {} },
                                { strings::get("common.cancel"), "textPresetDeleteCancel" },
                                { strings::get("text_presets.delete"), "textPresetDeleteConfirm" });
    deleteDialog = dialog;
    dialog->setObjectName("textPresetDeleteDialog");
    dialog->setDimmed(true);
    dialog->setGeometry(surface.rect());
    const auto close = [dialog] {
        dialog->hide();
        dialog->deleteLater();
    };
    connect(dialog->secondaryButton(), &QPushButton::clicked, dialog, close);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, id, close] {
        close();
        auto list = textpresets::load(preferences);
        for (int at = 0; at < list.size(); ++at)
            if (list[at].id == id) {
                list.removeAt(at);
                break;
            }
        auto next = preferences;
        if (next.value(textpresets::newBookKey).toString() == id)
            next.remove(textpresets::newBookKey);
        savePresets(next, list, [this, id] {
            if (book.textPreset() == id)
                book.setTextPreset({});
        });
    });
    dialog->dismissed = close;
    dialog->show();
    dialog->raise();
}

void TextPresetsController::openGallery()
{
    if (textPresetGallery)
        return;
    textPresetGallery = new TextPresetGallery(&surface);
    textPresetGallery->setGeometry(callbacks.galleryBounds());
    textPresetGallery->closed = [this] { closeGallery(); };
    textPresetGallery->chosen = [this](const QString &id) {
        // The release that ends a long press can arrive as a tap. The open
        // actions own it.
        if (textPresetActions)
            return;
        applyPreset(id);
        closeGallery();
    };
    textPresetGallery->held = [this](const QString &id) { showActions(id); };
    textPresetGallery->saveRequested = [this] { saveNewPreset(); };
    textPresetGallery->pageChanged = [this] { renderGallery(); };
    sync();
    textPresetGallery->show();
    textPresetGallery->raise();
    renderGallery();
    callbacks.refresh();
}

storage::PreviewStore &TextPresetsController::tiles()
{
    if (!tileStore)
        tileStore = std::make_unique<storage::PreviewStore>(book.paths().previews());
    return *tileStore;
}

QVector<TextPresetsController::Preview>
TextPresetsController::previewsFor(const QVector<Preset> &presets, const QStringList &ids)
{
    const auto fonts = session->fontInputs();
    const auto catalog = session->fontCatalog();
    // Landscape tiles use the available lines to show the preset's body text.
    const bool bodyOnly = surface.width() > surface.height();
    QVector<Preview> previews;
    for (const auto &id : ids)
        if (const auto *preset = textpresets::find(presets, id)) {
            Preview preview{ preset->id, sampleRequest(*preset), {} };
            if (bodyOnly)
                preview.request.heading.clear();
            preview.tile = textSampleKey(fonts, preview.request, catalog);
            previews.append(preview);
        }
    return previews;
}

void TextPresetsController::drawTile(const Preview &preview,
                                     std::function<void(const QImage &)> finished)
{
    // Tests read how many tiles this reader drew.
    surface.setProperty("text_preset_tile_draws",
                        surface.property("text_preset_tile_draws").toInt() + 1);
    renderTextSample(session->fontInputs(), preview.request, this,
                     [this, key = preview.tile, finished = std::move(finished)](QImage sample) {
                         if (!sample.isNull())
                             tiles().insert(key, sample);
                         finished(sample);
                     });
}

void TextPresetsController::drawTiles(const QVector<Preset> &presets)
{
    // A saved preset's tile is drawn now, so the gallery shows it at once.
    // The examples are drawn the first time a gallery needs them. An open
    // gallery draws the tiles it shows itself.
    if (textPresetGallery)
        return;
    QStringList ids;
    for (const auto &preset : presets)
        if (!preset.example)
            ids.append(preset.id);
    const auto previews = previewsFor(presets, ids);
    QVector<QByteArray> keys;
    for (const auto &preview : previews)
        keys.append(preview.tile);
    if (keys.isEmpty())
        return;
    tiles().load(keys, this, [this, previews] {
        for (const auto &preview : previews) {
            QImage kept;
            if (!tiles().find(preview.tile, &kept))
                drawTile(preview, [](const QImage &) { });
        }
    });
}

void TextPresetsController::renderGallery()
{
    // Showing the gallery resizes it and refreshes the reader more than once.
    // Render only for the laid-out grid, and only once for each page.
    if (!textPresetGallery || !textPresetGallery->isVisible())
        return;
    const auto size = textPresetGallery->previewSize();
    if (size.isEmpty())
        return;
    const auto wanted = previewsFor(galleryEntries, textPresetGallery->visibleIds());
    // The tile's size and the theme decide how a sample is shown.
    QVector<QByteArray> keys{ QByteArray::number(size.width()) + 'x'
                              + QByteArray::number(size.height())
                              + (callbacks.darkTheme() ? 'd' : 'l') };
    // The grid looks up images by preset ID. Two pages can show identical
    // samples under different IDs and still need separate handovers.
    for (const auto &preview : wanted) {
        keys.append(preview.id.toUtf8());
        keys.append(preview.tile);
    }
    if (keys == previewKeys)
        return;
    // A newer page replaces an unfinished one.
    cancelPreviews();
    previewKeys = keys;
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    previewRender = cancelled;

    // A page's previews arrive one by one. Hand them over together, so the
    // e-ink screen gets one update for the page, not one per preview. When
    // memory holds every tile, that happens before the gallery's first paint.
    struct Round
    {
        QHash<QString, QImage> images;
        int pending = 0;
    };

    auto round = std::make_shared<Round>();
    round->pending = wanted.size();
    const QPointer<TextPresetGallery> gallery(textPresetGallery);
    const auto colors = ui::themeColors(&surface);
    const auto finished = [gallery, round, cancelled, size, colors](const QString &id,
                                                                    const QImage &sample) {
        // A failed sample still finishes, so a page of previews is not held
        // back by one of them.
        if (cancelled->load() || !gallery)
            return;
        if (!sample.isNull())
            round->images.insert(id, presetTileImage(sample, size, colors));
        if (--round->pending == 0)
            gallery->setPreviews(round->images);
    };
    QVector<Preview> missing;
    QVector<QByteArray> missingKeys;
    for (const auto &preview : wanted) {
        QImage kept;
        if (tiles().find(preview.tile, &kept)) {
            finished(preview.id, kept);
            continue;
        }
        missing.append(preview);
        missingKeys.append(preview.tile);
    }
    if (missing.isEmpty())
        return;
    // Then storage, read on its worker, and the engine for the rest.
    tiles().load(missingKeys, textPresetGallery, [this, gallery, missing, finished, cancelled] {
        if (cancelled->load())
            return;
        int started = 0;
        for (const auto &preview : missing) {
            QImage kept;
            if (tiles().find(preview.tile, &kept)) {
                finished(preview.id, kept);
            } else {
                ++started;
                drawTile(preview, [finished, id = preview.id](const QImage &sample) {
                    finished(id, sample);
                });
            }
        }
        // Tests read how many tiles this gallery sent to the engine.
        gallery->setProperty("preview_renders",
                             gallery->property("preview_renders").toInt() + started);
    });
}

void TextPresetsController::closeGallery()
{
    if (!textPresetGallery)
        return;
    cancelPreviews();
    textPresetGallery->hide();
    textPresetGallery->deleteLater();
    textPresetGallery.clear();
    choosingNewBook = false;
    callbacks.refresh();
}

// Settings > Defaults: what new books start with.
void TextPresetsController::showSettings()
{
    auto *panel = general;
    if (!panel || !panel->pageIsBuilt(SettingsPage::Defaults))
        return;
    const auto presets = textpresets::load(preferences);
    const auto choice = textpresets::newBookChoice(preferences);
    const auto *chosen = textpresets::find(presets, choice);
    panel->defaultsPage.setNewBookText(
            chosen ? chosen->name
                   : strings::get(choice == "book" ? "settings.new_book_book_default"
                                                   : "settings.new_book_last_used"));
}

// Text for new books uses the All presets grid: the book defaults, the last
// book's text and every preset, each as its own sample. A tap chooses.
void TextPresetsController::openNewBookText()
{
    if (textPresetGallery)
        return;
    const auto starting = [this](const char *choice, const char *id, const char *label) {
        auto settings = preferences;
        settings[textpresets::newBookKey] = QString::fromLatin1(choice);
        auto preset = textpresets::capture(appearance::bookDefaults(settings));
        preset.id = QString::fromLatin1(id);
        preset.name = strings::get(label);
        return preset;
    };
    galleryEntries = { starting("book", "book", "settings.new_book_book_default"),
                       starting("last", "last", "settings.new_book_last_used") };
    galleryEntries += textpresets::load(preferences);
    QVector<TextPresetView> views;
    for (const auto &preset : galleryEntries)
        views.append(presetView(preset));
    choosingNewBook = true;
    textPresetGallery = new TextPresetGallery(&surface);
    textPresetGallery->setHeading(strings::get("settings.text_for_new_books_title"),
                                  strings::get("settings.new_book_text_heading"));
    textPresetGallery->setGeometry(general ? general->geometry() : surface.rect());
    textPresetGallery->setPresets(views, textpresets::newBookChoice(preferences), false, {});
    textPresetGallery->closed = [this] { closeGallery(); };
    textPresetGallery->chosen = [this](const QString &value) {
        auto next = preferences;
        next[textpresets::newBookKey] = value;
        // Older builds read only the inheritance switch.
        next[appearance::inheritTextLayoutKey] = value != "book";
        callbacks.writePreferences(next, [this](const QJsonObject &applied, bool saved) {
            if (saved) {
                preferences = applied;
                showSettings();
            }
            closeGallery();
        });
    };
    textPresetGallery->pageChanged = [this] { renderGallery(); };
    for (auto *widget : textPresetGallery->findChildren<QWidget *>())
        platform::textRefresh(widget);
    textPresetGallery->show();
    textPresetGallery->raise();
    renderGallery();
}
} // namespace kobalt::reader
