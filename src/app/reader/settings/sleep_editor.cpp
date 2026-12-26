#include "ui/controls/panel.h"
#include "sleep_editor.h"
#include "settings_panel.h"
#include "sleep_gallery.h"

#include "app/reader/sleep/sleep_screen.h"
#include "platform/api/display_refresh.h"
#include "support/strings.h"
#include "ui/controls/buttons/step_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/rows/segmented_row.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"

#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
namespace metrics = ui::metrics;

namespace {
constexpr int previewMargin = 28;
constexpr int previewFrameGap = 8;

QString backdropLabel(sleep::Mode mode)
{
    switch (mode) {
    case sleep::Mode::Cover:
        return strings::get("sleep.backdrop_cover");
    case sleep::Mode::Page:
        return strings::get("sleep.backdrop_page");
    case sleep::Mode::Overlay:
        return strings::get("sleep.backdrop_overlay");
    case sleep::Mode::Wallpaper:
        return strings::get("sleep.backdrop_wallpaper");
    default:
        return strings::get("sleep.backdrop_plain");
    }
}

QString statusLabel(sleep::Design status)
{
    if (status == sleep::Design::Random)
        return strings::get("sleep.status_random");
    return status == sleep::Design::Cover ? strings::get("sleep.status_none")
                                          : SleepGallery::label(status);
}

QString placeLabel(sleep::Place place)
{
    return strings::get(QStringLiteral("sleep.place_%1")
                                .arg(sleep::value(place))
                                .replace('-', '_')
                                .toLatin1()
                                .constData());
}
} // namespace

class SleepStepLabel final : public ui::InterfaceLabel
{
public:
    explicit SleepStepLabel(QWidget *parent) : InterfaceLabel(parent)
    {
        setTextFormat(Qt::PlainText);
        setAlignment(Qt::AlignCenter);
        setCentering(Centering::Line);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(metrics::control::stepSize);
        const int border = metrics::control::border;
        ui::setLook(this,
                    ui::looks::font(metrics::text::secondary)
                            .padded(0, metrics::control::segmentHorizontalPadding)
                            .edged(QMargins(0, border, 0, border), ui::Tone::Ink));
    }

    void setChoice(const QString &name, int index, int count)
    {
        choice = name;
        position = QString::number(index + 1);
        total = QString::number(count);
        fitText();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        InterfaceLabel::resizeEvent(event);
        fitText();
    }

private:
    void fitText()
    {
        // Keep the position visible even for long wallpaper filenames.
        const auto format = strings::get("sleep.step_count");
        const int room = contentsRect().width()
                - ui::interfaceTextWidth(format.arg(QString(), position, total), font());
        setText(format.arg(ui::elideInterfaceText(choice, font(), room), position, total));
    }

    QString choice, position, total;
};

// The large preview. It draws the screen as it will look and, over it, a
// dashed area for every other place the status can move to.
class SleepEditorPreview final : public QWidget
{
public:
    explicit SleepEditorPreview(SleepEditor *editor) : QWidget(editor), editor(editor)
    {
        setObjectName("sleepEditorPreview");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    // The screen's place in the widget, keeping the screen's shape.
    QRect screenArea() const
    {
        const int margin = ui::px(previewMargin);
        const QSize screen = editor->setup_.screen;
        const QSize room(qMax(1, width() - 2 * margin), qMax(1, height() - 2 * margin));
        const QSize fitted = screen.isEmpty() ? QSize() : screen.scaled(room, Qt::KeepAspectRatio);
        const bool split = !editor->setup_.arrange && !editor->setup_.custom.same;
        const int top = split ? margin : (height() - fitted.height()) / 2;
        return { (width() - fitted.width()) / 2, top, fitted.width(), fitted.height() };
    }

    // The area each other place covers, in widget coordinates.
    QVector<QPair<sleep::Place, QRect>> targets() const
    {
        QVector<QPair<sleep::Place, QRect>> result;
        const auto area = screenArea();
        const QSize screen = editor->setup_.screen;
        if (area.isEmpty() || screen.isEmpty()
            || (!editor->arranging() && editor->layer().status == sleep::Design::Random))
            return result;
        const auto look = editor->look();
        const auto status = sleep::statusDesign(look);
        const auto current = editor->place();
        const qreal scaleX = qreal(area.width()) / screen.width();
        const qreal scaleY = qreal(area.height()) / screen.height();
        for (const auto option : sleep::places(status)) {
            if (option == current)
                continue;
            QRect bounds;
            if (status == sleep::Design::Caption) {
                // The caption's repaint area is only its state line; offer
                // the whole half of the screen it fades over.
                const int half = qRound(screen.height() * 0.46);
                bounds = option == sleep::Place::Top
                        ? QRect(0, 0, screen.width(), half)
                        : QRect(0, screen.height() - half, screen.width(), half);
            } else {
                auto shot = editor->setup_.sample;
                shot.design = look.design;
                shot.mode = look.mode;
                shot.tile = look.tile;
                shot.place = option;
                for (const auto &part : sleepStatusAreas(screen, shot))
                    bounds |= part;
            }
            if (bounds.isEmpty())
                continue;
            result.append({ option,
                            QRectF(area.left() + bounds.left() * scaleX,
                                   area.top() + bounds.top() * scaleY, bounds.width() * scaleX,
                                   bounds.height() * scaleY)
                                    .toAlignedRect()
                                    .intersected(area) });
        }
        return result;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto colors = ui::themeColors(this);
        painter.fillRect(rect(), colors.paper);
        const auto area = screenArea();
        if (area.isEmpty())
            return;
        auto shot = editor->setup_.sample;
        const auto look = editor->look();
        shot.design = look.design;
        shot.mode = look.mode;
        shot.tile = look.tile;
        shot.place = editor->place();
        const bool off = editor->powerOff_ && !editor->setup_.arrange;
        if (off)
            shot.dark = true;
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSize pixels = painter.deviceTransform().mapRect(QRectF(area)).size().toSize();
        painter.save();
        platform::prepareImagePaint(this, painter, platform::ImageSurface::Preview);
        paintSleepPreview(painter, QRectF(area), editor->setup_.screen, editor->cover_,
                          editor->page_, editor->overlay_, shot, editor->wallpaper(pixels),
                          off ? SleepStatus::PoweredOff : SleepStatus::Sleeping);
        painter.restore();
        // The same thin frame as an unselected gallery preview.
        const int gap = ui::px(previewFrameGap);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setPen(QPen(ui::dividerColor(this), int(metrics::control::border)));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(area.adjusted(-gap, -gap, gap - 1, gap - 1));
        // Dashed areas: ink dashes over a light wash, with the place's name.
        const QFont font = ui::interfaceFont(metrics::text::secondary);
        for (const auto &target : targets()) {
            const QRect box = target.second.adjusted(ui::px(4), ui::px(4), -ui::px(4), -ui::px(4));
            QColor wash = colors.paper;
            wash.setAlpha(110);
            painter.fillRect(box, wash);
            QPen dash(colors.ink, ui::px(4));
            dash.setStyle(Qt::DashLine);
            painter.setPen(dash);
            painter.drawRect(box);
            const QString label = placeLabel(target.first);
            const int padding = ui::px(12);
            const int room = box.width() - 2 * padding;
            const int lineHeight = ui::interfaceLineHeight(font);
            // A small area, such as a corner in landscape, takes the name on two lines.
            QStringList lines{ label };
            if (ui::interfaceTextWidth(label, font) > room - padding
                && 2 * lineHeight + padding <= box.height())
                lines = label.split(' ');
            int textWidth = 0;
            for (const auto &line : lines)
                textWidth = qMax(textWidth, ui::interfaceTextWidth(line, font));
            const int labelWidth = qMin(room, textWidth + 2 * padding);
            const int labelHeight = int(lines.size()) * lineHeight + padding;
            if (labelWidth <= 0 || labelHeight > box.height())
                continue;
            // Corner areas can overlap, such as the card's. Each label keeps to
            // its own outer side so none covers another.
            const auto place = target.first;
            const bool left = place == sleep::Place::TopLeft || place == sleep::Place::BottomLeft
                    || place == sleep::Place::Left;
            const bool right = place == sleep::Place::TopRight || place == sleep::Place::BottomRight
                    || place == sleep::Place::Right;
            const int x = left ? box.left() + padding
                    : right    ? box.right() - padding - labelWidth
                               : box.center().x() - labelWidth / 2;
            const QRect tag(x, box.center().y() - labelHeight / 2, labelWidth, labelHeight);
            painter.fillRect(tag, colors.paper);
            painter.setPen(QPen(colors.ink, int(metrics::control::border)));
            painter.drawRect(tag.adjusted(0, 0, -1, -1));
            painter.setFont(font);
            for (int index = 0; index < lines.size(); ++index) {
                const QRect line = lines.size() == 1
                        ? tag
                        : QRect(tag.left(), tag.top() + padding / 2 + index * lineHeight,
                                tag.width(), lineHeight);
                ui::drawSegmentPrivateText(
                        painter, line,
                        ui::elideInterfaceText(lines[index], font, tag.width() - padding),
                        Qt::AlignCenter);
            }
        }
    }

    void mousePressEvent(QMouseEvent *event) override { event->accept(); }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        for (const auto &target : targets())
            if (target.second.contains(event->pos())) {
                editor->move(target.first);
                return;
            }
    }

private:
    SleepEditor *editor;
};

SleepEditor::SleepEditor(QWidget *parent, Setup setup) : ui::Panel(parent), setup_(std::move(setup))
{
    setObjectName(setup_.arrange ? "sleepArrange" : "sleepEditor");
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    // The same header as the gallery: a title in the brand face and a cell
    // on the right, here Done.
    auto *heading = new ui::Panel(this, Qt::BottomEdge);
    heading->setObjectName("sleepEditorHeader");
    heading->setEdgeWidth(chrome::heavyRule);
    heading->setFixedHeight(chrome::actionHeight);
    auto *headingRows = new QHBoxLayout(heading);
    headingRows->setContentsMargins(0, 0, 0, chrome::heavyRule);
    headingRows->setSpacing(0);
    const auto status = sleep::statusDesign(setup_.preset);
    auto *title = new ui::PageHeading(
            setup_.arrange ? strings::get("sleep.arrange_title").arg(SleepGallery::label(status))
                           : strings::get("sleep.custom_title"),
            heading);
    title->setObjectName("sleepEditorTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::brand(chrome::titleText).transparent());
    headingRows->addWidget(title, 1);
    if (!setup_.arrange && setup_.wallpaperHelp) {
        // Where wallpapers come from, explained on request rather than in a
        // line that crowds the controls.
        help_ = new ui::CellButton(ui::ControlIcon::Question, heading);
        help_->setObjectName("sleepEditorHelp");
        help_->setAccessibleName(strings::get("sleep.wallpaper_help_title"));
        help_->setRule(Qt::LeftEdge);
        help_->setFixedWidth(chrome::cellWidth);
        headingRows->addWidget(help_);
        connect(help_, &QPushButton::clicked, this, [this] {
            if (help)
                help();
        });
    }
    done_ = new ui::CellButton(ui::ControlIcon::Check, heading);
    done_->setObjectName("sleepEditorDone");
    done_->setAccessibleName(strings::get("common.done"));
    done_->setRule(Qt::LeftEdge);
    done_->setFixedWidth(chrome::cellWidth);
    headingRows->addWidget(done_);
    connect(done_, &QPushButton::clicked, this, [this] {
        if (done)
            done();
    });
    rows->addWidget(heading);

    if (!setup_.arrange) {
        same_ = checklistOption(this, "sleepEditorSame", strings::get("sleep.custom_same"),
                                strings::get("sleep.custom_same_description"), false);
        same_->setChecked(setup_.custom.same);
        connect(same_, &QCheckBox::toggled, this, [this](bool checked) {
            setup_.custom.same = checked;
            // Turning it off starts power off from the sleeping screen.
            if (!checked)
                setup_.custom.off = setup_.custom.sleep;
            powerOff_ = !checked;
            refresh();
        });
        rows->addWidget(same_);

        stateRow_ = new QWidget(this);
        auto *topRows = new QVBoxLayout(stateRow_);
        // The preview frame's centered stroke takes up half its width outside the frame.
        const int frameInset =
                ui::px(previewMargin) - ui::px(previewFrameGap) - int(metrics::control::border) / 2;
        topRows->setContentsMargins(chrome::inset, frameInset, chrome::inset, 0);
        topRows->setSpacing(0);
        rows->addWidget(stateRow_);
        // Which screen the controls change, shown only when the two differ.
        stateRow_->setAccessibleName(strings::get("sleep.custom_editing"));
        ui::SegmentedRow state(stateRow_, topRows, "sleepEditorState", {});
        sleepingTab_ = state.add("sleepEditorSleeping", strings::get("sleep.sleeping"));
        poweredOffTab_ = state.add("sleepEditorPoweredOff", strings::get("sleep.powered_off"));
        for (auto *tab : { sleepingTab_, poweredOffTab_ })
            tab->setProperty("segment_line_centered", true);
        sleepingTab_->setChecked(true);
        connect(sleepingTab_, &QPushButton::clicked, this, [this] {
            powerOff_ = false;
            refresh();
        });
        connect(poweredOffTab_, &QPushButton::clicked, this, [this] {
            powerOff_ = true;
            refresh();
        });
    }

    preview_ = new SleepEditorPreview(this);
    rows->addWidget(preview_, 1);

    auto *controls = new QWidget(this);
    auto *controlRows = new QVBoxLayout(controls);
    controlRows->setContentsMargins(chrome::inset, 0, chrome::inset, ui::px(12));
    controlRows->setSpacing(0);
    rows->addWidget(controls);
    const auto stepper = [&](const char *name, const QString &label,
                             std::function<void(int)> step) {
        auto *line = ui::labeledRow(controls, controlRows, label);
        line->setSpacing(0);
        auto *previous =
                new ui::StepButton(ui::ControlIcon::Previous, controls, ui::StepButton::Joined);
        auto *next = new ui::StepButton(ui::ControlIcon::Next, controls, ui::StepButton::Joined);
        previous->setObjectName(QString(name) + "Previous");
        next->setObjectName(QString(name) + "Next");
        previous->setAccessibleName(strings::get("controls.decrease").arg(label.toLower()));
        next->setAccessibleName(strings::get("controls.increase").arg(label.toLower()));
        auto *value = new SleepStepLabel(controls);
        value->setObjectName(name);
        line->addWidget(previous, 0, Qt::AlignVCenter);
        line->addWidget(value, 1, Qt::AlignVCenter);
        line->addWidget(next, 0, Qt::AlignVCenter);
        connect(previous, &QPushButton::clicked, this, [step] { step(-1); });
        connect(next, &QPushButton::clicked, this, [step] { step(1); });
        return value;
    };
    if (setup_.arrange) {
        auto *hint = new ui::InterfaceLabel(
                strings::get("sleep.arrange_hint").arg(SleepGallery::label(status).toLower()),
                controls);
        hint->setObjectName("sleepArrangeHint");
        hint->setAlignment(Qt::AlignCenter);
        hint->setWordWrap(true);
        hint->setSecondaryInk(true);
        ui::setTreeLook(hint, ui::looks::font(metrics::control::captionValueText));
        controlRows->addWidget(hint);
        controlRows->addSpacing(ui::px(16));
        bookOnly_ = checklistOption(this, "sleepArrangeBookOnly",
                                    strings::get("sleep.arrange_book_only"),
                                    strings::get("sleep.arrange_book_only_description"), true);
        bookOnly_->setEnabled(setup_.bookAvailable);
        bookOnly_->setChecked(setup_.bookOnly);
        connect(bookOnly_, &QCheckBox::toggled, this,
                [this](bool checked) { setup_.bookOnly = checked; });
        rows->addWidget(bookOnly_);
    } else {
        backdropValue_ = stepper("sleepEditorBackdrop", strings::get("sleep.custom_background"),
                                 [this](int direction) { stepBackdrop(direction); });
        controlRows->addSpacing(ui::px(12));
        statusValue_ = stepper("sleepEditorStatus", strings::get("sleep.custom_status"),
                               [this](int direction) { stepStatus(direction); });
    }
    refresh();
}

SleepEditor::~SleepEditor() = default;

sleep::Layer &SleepEditor::layer()
{
    return powerOff_ && !setup_.custom.same ? setup_.custom.off : setup_.custom.sleep;
}

const sleep::Layer &SleepEditor::layer() const
{
    return powerOff_ && !setup_.custom.same ? setup_.custom.off : setup_.custom.sleep;
}

sleep::Look SleepEditor::look() const
{
    if (setup_.arrange)
        return setup_.preset;
    return sleep::look(layer());
}

sleep::Place SleepEditor::place() const
{
    const auto status = sleep::statusDesign(look());
    const auto saved = setup_.places.value(int(status), sleep::Place::Default);
    return saved == sleep::Place::Default ? sleep::defaultPlace(status) : saved;
}

void SleepEditor::move(sleep::Place place)
{
    const auto status = sleep::statusDesign(look());
    setup_.places[int(status)] = place;
    moved_[int(status)] = place;
    preview_->update();
}

void SleepEditor::stepBackdrop(int direction)
{
    // Every wallpaper file is its own stop, after a random one.
    struct Stop
    {
        sleep::Mode mode;
        QString wallpaper;
    };

    QVector<Stop> stops;
    for (const auto mode : sleep::customBackdrops) {
        if (mode != sleep::Mode::Wallpaper) {
            stops.append({ mode, {} });
            continue;
        }
        stops.append({ mode, {} });
        for (const auto &name : wallpapers_)
            stops.append({ mode, name });
    }
    auto &current = layer();
    int index = 0;
    for (int i = 0; i < stops.size(); ++i)
        if (stops[i].mode == current.backdrop
            && (current.backdrop != sleep::Mode::Wallpaper
                || stops[i].wallpaper == current.wallpaper))
            index = i;
    const auto &next = stops[(index + direction + stops.size()) % stops.size()];
    current.backdrop = next.mode;
    current.wallpaper = next.wallpaper;
    refresh();
}

void SleepEditor::stepStatus(int direction)
{
    const int count = int(sizeof(sleep::customStatuses) / sizeof(sleep::customStatuses[0]));
    auto &current = layer();
    int index = 0;
    for (int i = 0; i < count; ++i)
        if (sleep::customStatuses[i] == current.status)
            index = i;
    current.status = sleep::customStatuses[(index + direction + count) % count];
    refresh();
}

QImage SleepEditor::wallpaper(QSize bound)
{
    const auto &current = layer();
    if (current.backdrop != sleep::Mode::Wallpaper || setup_.arrange)
        return {};
    if (wallpaperBound_ != bound) {
        wallpaperImages_.clear();
        wallpaperRequests_.clear();
        wallpaperBound_ = bound;
    }
    if (const auto *image = wallpaperImages_.object(current.wallpaper))
        return *image;
    if (!wallpaperRequests_.contains(current.wallpaper) && wallpaperWanted) {
        wallpaperRequests_.insert(current.wallpaper);
        wallpaperWanted(current.wallpaper, bound);
    }
    return {};
}

void SleepEditor::refresh()
{
    if (!setup_.arrange) {
        stateRow_->setVisible(!setup_.custom.same);
        sleepingTab_->setChecked(!powerOff_);
        poweredOffTab_->setChecked(powerOff_);
        const auto &current = layer();
        // Count the stops as stepBackdrop() lays them out.
        int stops = 0, index = 0;
        for (const auto mode : sleep::customBackdrops) {
            if (mode == current.backdrop && mode != sleep::Mode::Wallpaper)
                index = stops;
            ++stops;
            if (mode != sleep::Mode::Wallpaper)
                continue;
            if (current.backdrop == mode && current.wallpaper.isEmpty())
                index = stops - 1;
            for (const auto &name : wallpapers_) {
                if (current.backdrop == mode && current.wallpaper == name)
                    index = stops;
                ++stops;
            }
        }
        QString backdrop = backdropLabel(current.backdrop);
        if (current.backdrop == sleep::Mode::Wallpaper)
            backdrop = current.wallpaper.isEmpty() ? strings::get("sleep.wallpaper_random")
                                                   : current.wallpaper;
        backdropValue_->setChoice(backdrop, index, stops);
        const int statuses = int(sizeof(sleep::customStatuses) / sizeof(sleep::customStatuses[0]));
        int status = 0;
        for (int i = 0; i < statuses; ++i)
            if (sleep::customStatuses[i] == current.status)
                status = i;
        statusValue_->setChoice(statusLabel(current.status), status, statuses);
    }
    preview_->update();
}

void SleepEditor::setImages(const QImage &cover, const QImage &page, const QImage &overlay)
{
    cover_ = cover;
    page_ = page;
    overlay_ = overlay;
    preview_->update();
}

void SleepEditor::setCover(const QImage &cover)
{
    cover_ = cover;
    preview_->update();
}

void SleepEditor::setOverlay(const QImage &overlay)
{
    overlay_ = overlay;
    preview_->update();
}

void SleepEditor::setWallpapers(const QStringList &names)
{
    if (names == wallpapers_)
        return;
    wallpapers_ = names;
    refresh();
}

void SleepEditor::setWallpaper(const QString &name, QSize bound, const QImage &image)
{
    if (bound != wallpaperBound_)
        return;
    wallpaperRequests_.remove(name);
    wallpaperImages_.insert(name, new QImage(image));
    preview_->update();
}
} // namespace kobalt::reader
