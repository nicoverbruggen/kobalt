#include "modal_action.h"
#include "ui/controls/text.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include <QPainter>
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/action_button.h"
#include "ui/controls/paging.h"

namespace kobalt::ui {
namespace {
class ModalButton final : public ActionButton
{
public:
    ModalButton(const ModalAction &action, bool primary, QWidget *parent)
        : ActionButton(action.text, parent)
    {
        setObjectName(action.name);
        setFocusPolicy(Qt::StrongFocus);
        setModalActionPrimary(this, primary);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }

    void setTopDivider(bool shown)
    {
        if (topDivider == shown)
            return;
        topDivider = shown;
        update();
    }

    QSize sizeHint() const override
    {
        auto size = Button::sizeHint();
        const int vertical = metrics::control::outlinedVerticalPadding + metrics::control::border;
        size.setHeight(
                qMax<int>(metrics::chrome::actionHeight, fontMetrics().height() + 2 * vertical));
        return size;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto paper = palette().color(QPalette::Window);
        const auto ink = labelInk(this);
        painter.fillRect(rect(), isEnabled() && isDown() ? sectionColor(this) : paper);
        auto edges = topDivider ? Edges(Qt::TopEdge) : Edges{};
        if (hasModalLeftRule(this))
            edges |= Qt::LeftEdge;
        paintEdges(painter, rect(), edges, dividerColor(this), metrics::control::border);
        painter.setFont(font());
        const int inset = metrics::control::outlinedHorizontalPadding + metrics::control::border;
        painter.setPen(ink);
        drawWrappedInterfaceText(painter,
                                 rect().adjusted(inset, metrics::control::outlinedVerticalPadding,
                                                 -inset,
                                                 -metrics::control::outlinedVerticalPadding),
                                 text(), Qt::AlignCenter);
    }

private:
    bool topDivider = true;
};

} // namespace

bool updateModalDivider(QWidget *widget, bool divider)
{
    auto *button = dynamic_cast<ModalButton *>(widget);
    if (!button || button->isHidden())
        return false;
    button->setTopDivider(divider);
    return true;
}

void setModalActionPrimary(ActionButton *button, bool primary)
{
    button->setPrimaryAction(primary);
    setLook(button, looks::font(metrics::chrome::labelText, primary).bare());
}

ActionButton *makeModalButton(QWidget *parent, const ModalAction &action, bool primary)
{
    return new ModalButton(action, primary, parent);
}
} // namespace kobalt::ui
