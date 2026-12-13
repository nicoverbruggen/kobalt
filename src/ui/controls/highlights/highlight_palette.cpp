#include <QBoxLayout>
#include "ui/controls/labels/interface_label.h"
#include "highlight_palette.h"

namespace kobalt::ui {
HighlightPalette::HighlightPalette(const QString &selected, std::function<void(QString)> changed,
                                   QWidget *parent)
    : QWidget(parent), selectedColor(selected)

{
    setObjectName("annotationPalette");
    parent->installEventFilter(this);
    setFixedHeight(compactHeight());
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(px(28), px(4), px(28), px(4));
    layout->setSpacing(px(4));
    auto *row = new QHBoxLayout;
    row->setSpacing(px(12));
    layout->addLayout(row);
    for (const auto &key : { "yellow", "green", "blue", "pink", "gray" }) {
        auto *swatch = new HighlightSwatch(
                key,
                (QString(key) == "yellow"          ? strings::get("annotations.color_yellow")
                         : QString(key) == "green" ? strings::get("annotations.color_green")
                         : QString(key) == "blue"  ? strings::get("annotations.color_blue")
                         : QString(key) == "pink"  ? strings::get("annotations.color_pink")
                                                   : strings::get("annotations.color_gray")),
                this);
        swatch->setChecked(selected == key);
        row->addWidget(swatch);
        connect(swatch, &QAbstractButton::clicked, this, [this, key, changed] {
            setSelectedColor(QString::fromLatin1(key));
            changed(QString::fromLatin1(key));
        });
    }
    error = new kobalt::ui::InterfaceLabel(this);
    error->setObjectName("annotationPaletteError");
    error->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    error->setWordWrap(true);
    error->setFont(chromeFont(px(23)));
    setTreeLook(error, looks::font(px(23)).typeface(Face::Chrome));
    layout->addWidget(error);
    error->hide();
}

int HighlightPalette::compactHeight()
{
    return px(84);
}

void HighlightPalette::setError(const QString &message)
{
    error->setText(message);
    error->setVisible(!message.isEmpty());
    error->ensurePolished();
    measureError();
}

void HighlightPalette::setSelectedColor(const QString &selected)
{
    selectedColor = selected;
    for (auto *button : findChildren<QAbstractButton *>()) {
        button->setChecked(button->objectName() == "annotationColor_" + selected);
    }
}

void HighlightPalette::measureError()
{
    int extra = 0;
    if (error && !error->isHidden()) {
        const int room = qMax(1, width() - px(56));
        extra = qMax(error->sizeHint().height(), error->heightForWidth(room)) + px(4);
    }
    const int wanted = compactHeight() + extra;
    if (height() != wanted) {
        setFixedHeight(wanted);
    }
}

void HighlightPalette::retireRepairBounds()
{
    platform::setPaletteRegions(platform::readerRoot(this), {});
}

void HighlightPalette::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
    QPainter painter(this);
    paintEdges(painter, rect(), Edges(Qt::BottomEdge), dividerColor(this));
}

bool HighlightPalette::eventFilter(QObject *object, QEvent *event)
{
    if (isVisible() && (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        syncRepairBounds();
    }
    return QWidget::eventFilter(object, event);
}

void HighlightPalette::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    measureError();
    if (isVisible()) {
        syncRepairBounds();
    }
}

void HighlightPalette::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    syncRepairBounds();
}

void HighlightPalette::hideEvent(QHideEvent *event)
{
    retireRepairBounds();
    QWidget::hideEvent(event);
}

void HighlightPalette::syncRepairBounds()
{
    const QRegion region(QRect(mapTo(window(), QPoint()), size()));
    platform::setPaletteRegions(platform::readerRoot(this), region);
}
} // namespace kobalt::ui
