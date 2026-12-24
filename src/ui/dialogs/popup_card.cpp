#include "popup_card.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/rows/control_row.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/paging.h"
#include <QMouseEvent>
#include <algorithm>
#include "modal_overlay.h"
#include "modal_action.h"

namespace kobalt::ui {
PopupCard::PopupCard(QWidget *parent)
    : Panel(parent, Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge)
{
    setEdgeWidth(metrics::notice::cardBorder);
    setChildLooks(this, looks::popup());
    contentRows = new QVBoxLayout(this);
    contentRows->setContentsMargins(metrics::notice::cardMargins);
    contentRows->setSpacing(metrics::notice::cardGap);
}

PopupCard::Heading PopupCard::heading(const QString &text, const QString &description,
                                      const QString &titleName, const QString &descriptionName)
{
    contentRows->setContentsMargins(metrics::notice::cardBorder, metrics::notice::cardBorder,
                                    metrics::notice::cardBorder, metrics::notice::cardBorder);
    contentRows->setSpacing(0);
    auto *header = new QWidget(this);
    header->setObjectName("modalHeading");
    auto *rows = new QVBoxLayout(header);
    rows->setContentsMargins(metrics::chrome::inset, metrics::notice::cardMargins.top(),
                             metrics::chrome::inset, metrics::notice::cardMargins.bottom());
    rows->setSpacing(metrics::notice::headingGap);
    const auto label = [header, rows](const QString &value, const QString &name, bool bold) {
        auto *result = new InterfaceLabel(value, header);
        result->setObjectName(name);
        result->setTextFormat(Qt::PlainText);
        result->setWordWrap(true);
        result->setBalancedWrapping(true);
        result->setAlignment(Qt::AlignCenter);
        setTreeLook(result,
                    looks::font(bold ? int(metrics::notice::titleText)
                                     : int(metrics::notice::descriptionText),
                                bold));
        rows->addWidget(result);
        return result;
    };
    Heading result{ label(text, titleName, true), nullptr };
    if (!description.isEmpty())
        result.description = label(description, descriptionName, false);
    contentRows->addWidget(header);
    return result;
}

void PopupCard::mousePressEvent(QMouseEvent *event)
{
    event->accept();
}

void PopupCard::mouseReleaseEvent(QMouseEvent *event)
{
    event->accept();
}

QLabel *PopupCard::message(const QString &text, const QString &name)
{
    auto *label = new ui::InterfaceLabel(text, this);
    label->setObjectName(name);
    label->setWordWrap(true);
    label->setBalancedWrapping(true);
    label->setAlignment(Qt::AlignCenter);
    contentRows->addWidget(label);
    return label;
}

QLabel *PopupCard::title(const QString &text, const QString &name)
{
    auto *label = message(text, name);
    setTreeLook(label, looks::font(metrics::chrome::labelText, true));
    return label;
}

QHBoxLayout *PopupCard::actions()
{
    auto *row = horizontalRow();
    row->setSpacing(metrics::notice::cardGap);
    contentRows->addLayout(row);
    return row;
}

void PopupCard::image(const QImage &image)
{
    artworkImage = image;
    if (!artwork) {
        artwork = new ui::InterfaceLabel(this);
        artwork->setAlignment(Qt::AlignCenter);
        contentRows->insertWidget(0, artwork);
    }
    artwork->setVisible(!image.isNull());
}

void PopupCard::adaptiveActions(const QVector<ActionButton *> &buttons)
{
    Q_ASSERT(!actionRows && !buttons.isEmpty() && buttons.size() <= 2);
    actionButtons = buttons;
    actionRows = new QBoxLayout(QBoxLayout::LeftToRight);
    actionRows->setSpacing(0);
    for (auto *button : buttons)
        actionRows->addWidget(button, 1);
    contentRows->addLayout(actionRows);
}

void PopupCard::updateListDividers()
{
    // Lists own their bottom rule. The card supplies a top rule only when
    // the preceding visible content does not already close that boundary.
    const auto visit = [](auto &&visit, QBoxLayout *layout, bool preceded,
                          bool previousBottom) -> bool {
        for (int i = 0; i < layout->count(); ++i) {
            auto *widget = layout->itemAt(i)->widget();
            if (!widget || widget->isHidden())
                continue;
            const bool top = preceded && (!previousBottom || layout->spacing() > 0);
            if (auto *row = dynamic_cast<ListRow *>(widget)) {
                row->setTopDivider(top);
                previousBottom = true;
            } else if (auto *option = dynamic_cast<DescribedOption *>(widget);
                       option && (option->presentation().dividers & Qt::BottomEdge)) {
                auto presentation = option->presentation();
                if (bool(presentation.dividers & Qt::TopEdge) != top) {
                    if (top)
                        presentation.dividers |= Qt::TopEdge;
                    else
                        presentation.dividers &= ~Edges(Qt::TopEdge);
                    option->setPresentation(presentation);
                }
                previousBottom = true;
            } else if (auto *button = dynamic_cast<CaptionButton *>(widget);
                       button && (button->rules() & Qt::BottomEdge)) {
                auto rules = button->rules();
                if (top)
                    rules |= Qt::TopEdge;
                else
                    rules &= ~Edges(Qt::TopEdge);
                button->setRule(rules);
                previousBottom = true;
            } else if (auto *list = dynamic_cast<RadioList *>(widget)) {
                list->setTopDivider(top);
                previousBottom = !list->options().isEmpty()
                        && list->heightForWidth(list->width()) == list->height();
            } else if (auto *header = dynamic_cast<ListHeader *>(widget)) {
                header->setTopDivider(top);
                previousBottom = true;
            } else if (auto *pager = dynamic_cast<PagerBar *>(widget)) {
                pager->setTopDivider(top);
                previousBottom = false;
            } else if (auto *nested = dynamic_cast<QBoxLayout *>(widget->layout());
                       nested && nested->direction() == QBoxLayout::TopToBottom) {
                previousBottom = visit(visit, nested, preceded,
                                       previousBottom && layout->spacing() == 0
                                               && nested->contentsMargins().top() == 0);
                if (nested->contentsMargins().bottom() > 0)
                    previousBottom = false;
            } else {
                previousBottom = false;
            }
            preceded = true;
        }
        return previousBottom;
    };
    const bool bottom = visit(visit, contentRows, false, false);
    if (actionRows) {
        int visible = 0;
        for (int i = 0; i < actionRows->count(); ++i) {
            const bool stacked = actionRows->direction() == QBoxLayout::TopToBottom;
            if (updateModalDivider(actionRows->itemAt(i)->widget(),
                                   !bottom || contentRows->spacing() > 0
                                           || (stacked && visible > 0)))
                ++visible;
        }
    }
}

void PopupCard::fitToWidth(int width)
{
    setFixedWidth(width);
    const int textWidth =
            width - contentRows->contentsMargins().left() - contentRows->contentsMargins().right();
    if (artwork && !artworkImage.isNull()) {
        const auto size = artworkImage.size().scaled(textWidth, ui::px(180), Qt::KeepAspectRatio);
        artwork->setPixmap(QPixmap::fromImage(
                artworkImage.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        artwork->setFixedHeight(size.height());
    }
    if (actionRows) {
        QVector<ActionButton *> visible;
        int longest = 0;
        for (auto *button : actionButtons) {
            if (button->isHidden())
                continue;
            visible.append(button);
            button->ensurePolished();
            longest = qMax(longest,
                           button->fontMetrics().boundingRect(button->text()).width()
                                   + 2
                                           * int(metrics::control::outlinedHorizontalPadding
                                                 + metrics::control::border));
        }
        bool stacked = visible.size() == 2 && 2 * longest + actionRows->spacing() > textWidth;
        if (visible.size() == 2 && !stacked) {
            const int labelWidth = (textWidth - actionRows->spacing()) / 2
                    - 2
                            * int(metrics::control::outlinedHorizontalPadding
                                  + metrics::control::border);
            for (auto *button : visible) {
                const auto bounds = button->fontMetrics().boundingRect(
                        QRect(0, 0, qMax(1, labelWidth), 10000), Qt::TextWordWrap, button->text());
                if (bounds.height() > button->fontMetrics().height())
                    stacked = true;
            }
        }
        while (auto *item = actionRows->takeAt(0))
            delete item;
        actionRows->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        if (stacked)
            std::reverse(visible.begin(), visible.end());
        for (int index = 0; index < visible.size(); ++index) {
            auto *button = visible[index];
            button->setModalLeftRule(!stacked && index > 0);
            actionRows->addWidget(button, 1);
        }
        const int buttonWidth = visible.isEmpty() ? textWidth
                : stacked
                ? textWidth
                : (textWidth - (visible.size() - 1) * actionRows->spacing()) / visible.size();
        for (auto *button : visible) {
            const int horizontal =
                    metrics::control::outlinedHorizontalPadding + metrics::control::border;
            const int vertical =
                    metrics::control::outlinedVerticalPadding + metrics::control::border;
            const auto bounds = button->fontMetrics().boundingRect(
                    QRect(0, 0, qMax(1, buttonWidth - 2 * horizontal), 10000), Qt::TextWordWrap,
                    button->text());
            button->setFixedHeight(
                    qMax<int>(metrics::chrome::actionHeight, bounds.height() + 2 * vertical));
        }
    }
    for (auto *label : findChildren<QLabel *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (label == artwork)
            continue;
        label->ensurePolished();
        // Clear the previous height before measuring. heightForWidth respects
        // that minimum and otherwise keeps old wrapping after a resize.
        label->setMinimumHeight(0);
        label->setMaximumHeight(QWIDGETSIZE_MAX);
        label->setFixedHeight(qMax(0, label->heightForWidth(textWidth)));
    }
    // Lay the rows out once at this width before measuring. A row such as
    // ControlRow arranges its caption for its width when its layout runs, and
    // its height depends on that arrangement. A card that is not shown yet
    // gets no resize events, so the nested layouts run here, parents before
    // children.
    contentRows->setGeometry(rect());
    for (auto *widget : findChildren<QWidget *>())
        if (auto *layout = widget->layout(); layout && !widget->isHidden())
            layout->setGeometry(widget->rect());
    // A changed label or row invalidates only its own layout and its parent's.
    // The layouts above them keep the heights they measured before, so clear
    // every measurement in the card before asking for its height.
    for (auto *widget : findChildren<QWidget *>())
        widget->updateGeometry();
    for (auto *layout : findChildren<QLayout *>())
        layout->invalidate();
    // Measure nested wrapped content at the fixed width. adjustSize() uses
    // the layout's natural width and can leave too little height for a footer.
    const int height = contentRows->hasHeightForWidth() ? contentRows->totalHeightForWidth(width)
                                                        : contentRows->totalSizeHint().height();
    resize(width, height);
    contentRows->activate();
    updateListDividers();
}

void PopupCard::fitToHeight(int height, int fallbackWidth)
{
    const auto &previousRows = pagedRows;
    for (const auto &row : previousRows)
        if (row)
            row->show();
    pagedRows.clear();
    rowPages.clear();
    if (rowPager)
        rowPager->hide();
    const auto measure = [this] {
        return contentRows->hasHeightForWidth() ? contentRows->totalHeightForWidth(width())
                                                : contentRows->totalSizeHint().height();
    };
    const int natural = measure();
    if (natural <= height) {
        resize(width(), natural);
        contentRows->activate();
        updateListDividers();
        return;
    }
    if (!rowPager) {
        const auto owner = parentWidget() ? parentWidget()->objectName() : QString();
        rowPager = new PagerBar(this, owner.isEmpty() ? QStringLiteral("card") : owner);
        // Paging can first become necessary on show or rotation, after the
        // caller has prepared the dialog's existing widgets for e-ink.
        platform::textRefresh(rowPager);
        for (auto *widget : rowPager->findChildren<QWidget *>())
            platform::textRefresh(widget);
        const auto turn = [this](int direction) {
            showRowPage(rowPager->turnTarget(direction));
            if (auto *overlay = dynamic_cast<ModalOverlay *>(parentWidget()))
                overlay->centerCard();
        };
        rowPager->onTurn(this, [turn](int direction) { turn(direction); });
    }
    // The pager sits above the actions, or last when the card has none.
    contentRows->removeWidget(rowPager);
    int actionsAt = -1;
    for (int index = 0; actionRows && index < contentRows->count(); ++index)
        if (contentRows->itemAt(index) == actionRows) {
            actionsAt = index;
            break;
        }
    contentRows->insertWidget(actionsAt < 0 ? contentRows->count() : actionsAt, rowPager);
    const int textWidth = width() - contentRows->contentsMargins().left()
            - contentRows->contentsMargins().right();
    // Ask the layout, as measure() does, so both use the same heights. Qt 6.5
    // on Kobo reports no height for width for a row with a fixed height, and
    // the row's own size hint ignores that height.
    const auto rowHeight = [this, textWidth](QWidget *row) {
        auto *item = contentRows->itemAt(contentRows->indexOf(row));
        return item->hasHeightForWidth() ? item->heightForWidth(textWidth)
                                         : item->sizeHint().height();
    };
    QVector<QWidget *> rows;
    int pagedHeight = 0, tallest = 0;
    for (int index = 1; index < contentRows->count(); ++index) {
        auto *row = contentRows->itemAt(index)->widget();
        if (!row || row == rowPager || row->isHidden())
            continue;
        rows.append(row);
        const int needed = rowHeight(row) + contentRows->spacing();
        pagedHeight += needed;
        tallest = qMax(tallest, needed);
    }
    const int room = qMax(1,
                          height - (natural - pagedHeight) - int(metrics::chrome::actionHeight)
                                  - contentRows->spacing());
    if (fallbackWidth > width() && (rows.isEmpty() || tallest > room)) {
        rowPager->hide();
        fitToWidth(fallbackWidth);
        fitToHeight(height);
        return;
    }
    int used = 0;
    for (int index = 0; index < rows.size(); ++index) {
        auto *row = rows[index];
        const int needed = rowHeight(row) + contentRows->spacing();
        int together = needed;
        if (row->property("keepWithNext").toBool() && index + 1 < rows.size()) {
            const int pair = needed + rowHeight(rows[index + 1]) + contentRows->spacing();
            if (pair <= room)
                together = pair;
        }
        if (rowPages.isEmpty() || (used && used + together > room)) {
            rowPages.append(QVector<QWidget *>());
            used = 0;
        }
        rowPages.last().append(row);
        used += needed;
        pagedRows.append(row);
    }
    rowPager->show();
    showRowPage(rowPage);
}

void PopupCard::showRowPage(int page)
{
    if (rowPages.isEmpty())
        return;
    rowPage = qBound(0, page, int(rowPages.size()) - 1);
    for (int index = 0; index < rowPages.size(); ++index) {
        const auto &rows = rowPages[index];
        for (auto *row : rows)
            row->setVisible(index == rowPage);
    }
    rowPager->setPage(rowPage, rowPages.size());
    const int height = contentRows->hasHeightForWidth() ? contentRows->totalHeightForWidth(width())
                                                        : contentRows->totalSizeHint().height();
    resize(width(), height);
    // Place the page's rows now, so they take touches where they are drawn.
    contentRows->activate();
    updateListDividers();
}
} // namespace kobalt::ui
