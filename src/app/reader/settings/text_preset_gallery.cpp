#include "text_preset_gallery.h"
#include "text_preset_style.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/theme.h"
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRect>
#include <QTimer>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;
using presetStyle::holdMilliseconds;

class TextPresetGrid final : public QWidget
{
public:
    explicit TextPresetGrid(TextPresetGallery *gallery) : QWidget(gallery), gallery(gallery)
    {
        setObjectName("textPresetGrid");
        setAttribute(Qt::WA_OpaquePaintEvent);
        hold.setSingleShot(true);
        hold.setInterval(holdMilliseconds);
        connect(&hold, &QTimer::timeout, this, [this] {
            const auto id = presetAt(pressed);
            if (id.isEmpty() || !this->gallery->held)
                return;
            cancelPress();
            this->gallery->held(id);
        });
    }

    void cancelPress()
    {
        hold.stop();
        if (pressed >= 0) {
            pressed = -1;
            update();
        }
    }

    QRect cell(int slot) const
    {
        const int columns = gallery->columns(), rows = gallery->rows();
        const int column = slot % columns, row = slot / columns;
        const int left = width() * column / columns, right = width() * (column + 1) / columns;
        const int top = height() * row / rows, bottom = height() * (row + 1) / rows;
        return { left, top, right - left, bottom - top };
    }

    int labelHeight() const
    {
        return ui::interfaceLineHeight(ui::interfaceFont(metrics::text::secondary)) + ui::px(30);
    }

    QSize previewSize() const
    {
        const auto area = cell(0);
        return { qMax(1, area.width() - metrics::control::border),
                 qMax(1, area.height() - labelHeight() - metrics::control::border) };
    }

    // The slot's index in the gallery's tiles, or -1.
    int tileAt(QPoint point) const
    {
        for (int slot = 0; slot < gallery->perPage(); ++slot)
            if (cell(slot).contains(point)) {
                const int index = gallery->page * gallery->perPage() + slot;
                return index < gallery->tileCount() ? index : -1;
            }
        return -1;
    }

    QString presetAt(int tile) const
    {
        const int index = tile - (gallery->canSave ? 1 : 0);
        return tile >= 0 && index >= 0 && index < gallery->presets.size()
                ? gallery->presets[index].id
                : QString();
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::TouchCancel || event->type() == QEvent::UngrabMouse
            || event->type() == QEvent::Hide)
            cancelPress();
        return QWidget::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto colors = ui::themeColors(this);
        painter.fillRect(rect(), colors.paper);
        const int perPage = gallery->perPage();
        for (int slot = 0; slot < perPage; ++slot) {
            const int index = gallery->page * perPage + slot;
            if (index >= gallery->tileCount())
                break;
            paintTile(painter, slot, index, colors);
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return QWidget::mousePressEvent(event);
        event->accept();
        pressed = tileAt(event->pos());
        if (pressed >= 0)
            hold.start();
        update();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (tileAt(event->pos()) != pressed)
            cancelPress();
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return QWidget::mouseReleaseEvent(event);
        const int tile = tileAt(event->pos());
        const int was = pressed;
        cancelPress();
        if (tile < 0 || tile != was)
            return;
        if (gallery->canSave && tile == 0) {
            if (gallery->saveRequested)
                gallery->saveRequested();
            return;
        }
        gallery->selected = presetAt(tile);
        update();
        if (gallery->chosen)
            gallery->chosen(gallery->selected);
    }

private:
    void paintTile(QPainter &painter, int slot, int index, const ui::ThemeColors &colors)
    {
        const auto area = cell(slot);
        const int rule = metrics::control::border;
        const auto divider = ui::dividerColor(this);
        if (area.right() + 1 < width())
            painter.fillRect(area.right() + 1 - rule, area.top(), rule, area.height(), divider);
        painter.fillRect(area.left(), area.bottom() + 1 - rule, area.width(), rule, divider);
        const QRect body(area.left(), area.top(), area.width() - rule, area.height() - rule);
        const int label = labelHeight();
        const QRect preview(body.left(), body.top(), body.width(), body.height() - label);
        const QRect caption(body.left(), preview.bottom() + 1, body.width(), label);
        const QFont nameFont = ui::interfaceFont(metrics::text::secondary);
        const QFont detailFont = ui::captionFont(chrome::captionText);
        const int inset = chrome::inset;
        if (gallery->canSave && index == 0) {
            // Save current text.
            const bool down = pressed == index;
            painter.fillRect(body, down ? colors.pressedPaper : colors.paper);
            const int icon = ui::px(56);
            const int lineHeight = ui::interfaceLineHeight(nameFont);
            const int top = body.center().y() - (icon + ui::px(16) + 2 * lineHeight) / 2;
            ui::controlIcon(ui::ControlIcon::Plus, colors.ink)
                    .paint(&painter, QRect(body.center().x() - icon / 2, top, icon, icon));
            painter.setPen(colors.ink);
            painter.setFont(nameFont);
            ui::drawInterfaceText(
                    painter, QRect(body.left(), top + icon + ui::px(16), body.width(), lineHeight),
                    strings::get("text_presets.save_current"), Qt::AlignCenter);
            painter.setFont(detailFont);
            painter.setPen(colors.secondaryInk);
            ui::drawInterfaceText(painter,
                                  QRect(body.left(), top + icon + ui::px(16) + lineHeight,
                                        body.width(), lineHeight),
                                  gallery->currentDetail.toUpper(), Qt::AlignCenter);
            return;
        }
        const auto &view = gallery->presets[index - (gallery->canSave ? 1 : 0)];
        const bool selected = view.id == gallery->selected;
        const bool down = pressed == index;
        painter.fillRect(preview, colors.paper);
        const auto image = gallery->previews.value(view.id);
        if (!image.isNull())
            painter.drawImage(preview.topLeft(), image);
        // Selected tiles get a heavy frame and an inverted caption.
        const bool marked = selected || down;
        painter.fillRect(caption, marked ? colors.ink : colors.paper);
        painter.fillRect(caption.left(), caption.top(), caption.width(), rule, colors.ink);
        if (marked)
            ui::paintEdges(painter, body,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           colors.ink, ui::px(6));
        const auto ink = marked ? colors.paper : colors.ink;
        painter.setPen(ink);
        // The name always shows. On a narrow tile the size and spacing give
        // way to it.
        const auto detail = view.detail.toUpper();
        const int detailWidth = ui::interfaceTextWidth(detail, detailFont);
        const int nameFull = ui::interfaceTextWidth(view.name, nameFont);
        const auto room = [&](bool withDetail) {
            return caption.width() - 2 * inset - (withDetail ? detailWidth + inset : 0);
        };
        const bool showDetail = nameFull <= room(true);
        // The name and size share one baseline, so text in different fonts
        // sits on the same line.
        const int nameHeight = ui::interfaceLineHeight(nameFont);
        // Centre the capitals, not the line box, as optical labels do.
        const int capitals = ui::interfaceInkBounds(QStringLiteral("H"), nameFont).height();
        const int baseline = caption.top() + (caption.height() + capitals) / 2;
        const int captionAscent = ui::interfaceLineAscent(detailFont);
        const int captionHeight = ui::interfaceLineHeight(detailFont);
        const auto onBaseline = [&](int left, int width, int ascent, int height) {
            return QRect(left, baseline - ascent, width, height);
        };
        if (showDetail) {
            painter.setFont(detailFont);
            ui::drawInterfaceText(painter,
                                  onBaseline(caption.right() + 1 - inset - detailWidth,
                                             detailWidth + 2, captionAscent, captionHeight),
                                  detail, Qt::AlignLeft | Qt::AlignTop);
        }
        painter.setFont(nameFont);
        const auto name = ui::elideInterfaceText(view.name, nameFont, qMax(0, room(showDetail)));
        const int nameWidth = ui::interfaceTextWidth(name, nameFont);
        ui::drawInterfaceText(painter,
                              onBaseline(caption.left() + inset, nameWidth + 2,
                                         ui::interfaceLineAscent(nameFont), nameHeight),
                              name, Qt::AlignLeft | Qt::AlignTop);
    }

    TextPresetGallery *gallery;
    QTimer hold;
    int pressed = -1;
};

TextPresetGallery::TextPresetGallery(QWidget *parent) : ui::Panel(parent)
{
    setObjectName("textPresetGallery");
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    // The header matches the sleep screen gallery: a title in the brand face,
    // a heavy rule under it and a close cell on the right.
    auto *heading = new ui::Panel(this, Qt::BottomEdge);
    heading->setObjectName("textPresetGalleryHeader");
    heading->setEdgeWidth(chrome::heavyRule);
    heading->setFixedHeight(chrome::actionHeight);
    auto *headingRows = new QHBoxLayout(heading);
    headingRows->setContentsMargins(0, 0, 0, chrome::heavyRule);
    headingRows->setSpacing(0);
    title = new ui::PageHeading(strings::get("text_presets.gallery_title"), heading);
    title->setObjectName("textPresetGalleryTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
    headingRows->addWidget(title, 1);
    auto *close = new ui::CellButton(ui::ControlIcon::Close, heading);
    close->setObjectName("textPresetGalleryClose");
    close->setAccessibleName(strings::get("settings.close"));
    close->setRule(Qt::LeftEdge);
    close->setFixedWidth(chrome::cellWidth);
    headingRows->addWidget(close);
    connect(close, &QPushButton::clicked, this, [this] {
        if (closed)
            closed();
    });
    rows->addWidget(heading);
    hint = new ui::ListHeader(this);
    hint->setObjectName("textPresetGalleryHint");
    hint->setShaded(true);
    hint->setCaptions(strings::get("text_presets.gallery_hint").toUpper());
    hint->setFixedHeight(metrics::list::headerHeight);
    rows->addWidget(hint);
    grid = new TextPresetGrid(this);
    rows->addWidget(grid, 1);
    pager = new ui::PagerBar(this, "textPresetGallery");
    rows->addWidget(pager);
    pager->onTurn(this, [this](int direction) { showPage(pager->turnTarget(direction)); });
}

void TextPresetGallery::setPresets(const QVector<TextPresetView> &views, const QString &current,
                                   bool save, const QString &detail)
{
    // The reader syncs the gallery on each refresh. Unchanged presets keep
    // the page and its previews: on e-ink a repaint is a screen update.
    if (views == presets && current == selected && save == canSave && detail == currentDetail)
        return;
    presets = views;
    selected = current;
    canSave = save;
    currentDetail = detail;
    showPage(canSave ? page : selectedPage());
}

int TextPresetGallery::columns() const
{
    // A phone in portrait is too narrow for two samples side by side.
    return isNarrowWidth(width(), ui::density()) ? 1 : 2;
}

int TextPresetGallery::rows() const
{
    // Measure the screen before the status bar takes its share.
    const auto screen = parentWidget() ? parentWidget()->size() : size();
    if (screen.width() <= screen.height())
        return 3;
    if (isShortHeight(screen.height(), ui::density()))
        return 1;
    // Below four inches of height, use two rows to show the line spacing.
    return screen.height() < 4 * ui::density() ? 2 : 3;
}

int TextPresetGallery::perPage() const
{
    return columns() * rows();
}

int TextPresetGallery::selectedPage() const
{
    for (int index = 0; index < presets.size(); ++index)
        if (presets[index].id == selected)
            return (index + (canSave ? 1 : 0)) / perPage();
    return page;
}

void TextPresetGallery::setHeading(const QString &text, const QString &instructions)
{
    title->setText(text);
    hint->setCaptions(instructions.toUpper());
}

void TextPresetGallery::setPreviews(const QHash<QString, QImage> &images)
{
    // Keep only the page on show. A full list has many pages, and the preview
    // store returns an earlier page quickly.
    previews = images;
    // Tests read how many previews the last handover brought.
    setProperty("previews_shown", int(images.size()));
    grid->update();
}

void TextPresetGallery::clearPreviews()
{
    previews.clear();
    grid->update();
}

QSize TextPresetGallery::previewSize() const
{
    return grid->previewSize();
}

QStringList TextPresetGallery::visibleIds() const
{
    QStringList ids;
    const int count = perPage();
    const int offset = canSave ? 1 : 0;
    for (int tile = page * count; tile < qMin(tileCount(), (page + 1) * count); ++tile)
        if (tile >= offset)
            ids.append(presets[tile - offset].id);
    return ids;
}

int TextPresetGallery::tileCount() const
{
    return presets.size() + (canSave ? 1 : 0);
}

int TextPresetGallery::pageCount() const
{
    return qMax(1, (tileCount() + perPage() - 1) / perPage());
}

void TextPresetGallery::showPage(int target)
{
    grid->cancelPress();
    page = qBound(0, target, pageCount() - 1);
    pager->setPage(page, pageCount());
    grid->update();
    if (pageChanged)
        pageChanged();
}

void TextPresetGallery::resizeEvent(QResizeEvent *event)
{
    ui::Panel::resizeEvent(event);
    // Keep All on its current page when the grid changes. The new-book
    // chooser follows the selected preset instead.
    if (perPage() != arrangedPerPage) {
        grid->cancelPress();
        arrangedPerPage = perPage();
        page = qBound(0, canSave ? page : selectedPage(), pageCount() - 1);
        pager->setPage(page, pageCount());
        grid->update();
    }
    // Showing the grid can resize it more than once. Render again only when
    // the previews would change size; each round repaints the whole grid.
    const auto size = previewSize();
    if (size == renderedSize && !previews.isEmpty())
        return;
    renderedSize = size;
    previews.clear();
    if (pageChanged)
        pageChanged();
}
} // namespace kobalt::reader
