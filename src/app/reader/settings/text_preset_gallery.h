#pragma once
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/panel.h"
#include "ui/style/font_preview.h"

#include <QHash>
#include <QImage>
#include <QTimer>
#include <QVector>
#include <functional>

class QLabel;

namespace kobalt::ui {
class CellButton;
class ListHeader;
class PagerBar;
struct ThemeColors;
} // namespace kobalt::ui

#include "text_preset_view.h"

namespace kobalt::reader {
// All presets: a full-screen grid of large previews, six to a page or three
// on a phone in portrait, with a
// title and close cell like the sleep screen gallery. Each preview is the
// reader's own rendering of a sample paragraph in that preset. The first tile
// saves the current text.
class TextPresetGallery final : public ui::Panel
{
public:
    explicit TextPresetGallery(QWidget *parent);
    void setPresets(const QVector<TextPresetView> &presets, const QString &selected, bool canSave,
                    const QString &currentDetail);
    // Text for new books reuses the grid with its own title and hint.
    void setHeading(const QString &title, const QString &hint);
    // The reader renders a page's previews in the background and hands them
    // over together, so the grid repaints once.
    void setPreviews(const QHash<QString, QImage> &images);
    void clearPreviews();
    QSize previewSize() const;
    // Previews the reader should render for the page on show.
    QStringList visibleIds() const;

    std::function<void(const QString &)> chosen, held;
    std::function<void()> closed, saveRequested, pageChanged;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    friend class TextPresetGrid;
    void showPage(int page);
    int columns() const;
    int rows() const;
    int perPage() const;
    // The page of the preset in force, or the current page without one.
    int selectedPage() const;
    int pageCount() const;
    int tileCount() const;

    QVector<TextPresetView> presets;
    QHash<QString, QImage> previews;
    // The preview size the previews were rendered for. A resize that keeps
    // it keeps them.
    QSize renderedSize;
    QString selected, currentDetail;
    bool canSave = true;
    QLabel *title;
    ui::ListHeader *hint;
    class TextPresetGrid *grid;
    ui::PagerBar *pager;
    int page = 0, arrangedPerPage = 0;
};
} // namespace kobalt::reader
