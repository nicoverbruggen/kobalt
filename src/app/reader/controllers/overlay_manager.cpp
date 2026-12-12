#include "overlay_manager.h"
#include "ui/dialogs/modals.h"
#include <QWidget>
#include <algorithm>

namespace kobalt::reader {

int OverlayManager::builtPieces() const
{
    Stack stack;
    order(stack);
    return stack.built;
}

void OverlayManager::attachPanels()
{
    Stack stack;
    stack.attaching = true;
    order(stack);
}

void OverlayManager::stackPiece(QWidget &window, QWidget &piece) const
{
    Stack stack;
    order(stack);
    bool after = false;
    for (auto *widget : stack.widgets) {
        if (widget == &piece) {
            after = true;
        } else if (after && widget->parentWidget() == &window) {
            // Restacking repaints the window where the panel lies, even
            // while the panel is hidden. With no size it lies nowhere.
            const auto geometry = piece.geometry();
            piece.setGeometry(QRect());
            piece.stackUnder(widget);
            piece.setGeometry(geometry);
            return;
        }
    }
}

bool OverlayManager::popupVisible() const
{
    for (const auto &entry : widgets())
        if (entry.popup() && entry.widget && entry.widget->isVisible())
            return true;
    return false;
}

bool OverlayManager::inVisiblePopup(const QWidget *target) const
{
    for (const auto &entry : widgets()) {
        auto *widget = entry.widget;
        if (entry.popup() && widget && widget->isVisible()
            && (widget == target || widget->isAncestorOf(target)))
            return true;
    }
    return false;
}

bool OverlayManager::inputBarrier() const
{
    for (const auto &entry : widgets()) {
        if (!entry.popup())
            continue;
        auto *overlay = dynamic_cast<ui::ModalOverlay *>(entry.widget);
        if (overlay && overlay->isVisible() && overlay->inputBarrier())
            return true;
    }
    return false;
}

bool OverlayManager::blocksRebuild(const QWidget &window) const
{
    const QWidget *busy = nullptr;
    for (const auto &entry : widgets()) {
        if (!entry.widget)
            continue;
        switch (entry.role) {
        case Role::BookPrompt:
            // These dialogs keep book state even while hidden.
            return true;
        case Role::BusyNotice:
            busy = entry.widget;
            break;
        case Role::PassiveNotice:
        case Role::Control:
            break;
        case Role::Panel:
        case Role::Popup:
            if (entry.widget->isVisible())
                return true;
            break;
        }
    }
    // Include dialogs without a slot. The busy notice is a passive modal.
    for (const auto *child : window.findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (child != busy && child->isVisible() && dynamic_cast<const ui::ModalOverlay *>(child))
            return true;
    return false;
}

void OverlayManager::raisePopups(const QObject *raisedChild)
{
    if (raising)
        return;
    const auto inventory = widgets();
    if (raisedChild) {
        for (const auto &entry : inventory)
            if (entry.popup() && entry.widget == raisedChild)
                return;
    }
    raising = true;
    for (const auto &entry : inventory)
        if (entry.popup() && entry.widget && entry.widget->isVisible())
            entry.widget->raise();
    raising = false;
}

OverlayManager::Teardown::Teardown(Inventory inventory)
{
    std::stable_sort(inventory.begin(), inventory.end(),
                     [](const Entry &a, const Entry &b) { return a.removal < b.removal; });
    for (const auto &entry : inventory)
        if (entry.widget && entry.removal != Removal::Retained)
            widgets.append(entry.widget);
}

void OverlayManager::Teardown::hideAndDisconnect(QObject *receiver)
{
    for (const auto &widget : widgets)
        if (widget)
            widget->hide();
    // Deleting a widget may emit signals, for example a stack's page change.
    for (const auto &widget : widgets) {
        if (!widget)
            continue;
        QObject::disconnect(widget, nullptr, receiver, nullptr);
        for (auto *child : widget->findChildren<QObject *>())
            QObject::disconnect(child, nullptr, receiver, nullptr);
    }
}

void OverlayManager::Teardown::destroy()
{
    // A parent may already have deleted another widget in this list.
    for (const auto &widget : widgets)
        delete widget.data();
}

} // namespace kobalt::reader
