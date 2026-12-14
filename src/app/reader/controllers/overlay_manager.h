#pragma once
#include <QPointer>
#include <QVarLengthArray>
#include <QVector>
#include <functional>
#include <initializer_list>
#include <utility>

class QWidget;

namespace kobalt::reader {

// During overlay construction a panel attaches before its book callbacks are wired.
// Visibility and identity checks can also run while the overlay is being rebuilt.
template <class T>
class OverlayPiece
{
public:
    OverlayPiece() = default;
    OverlayPiece(const OverlayPiece &) = delete;
    OverlayPiece &operator=(const OverlayPiece &) = delete;

    T *operator->() const
    {
        Q_ASSERT(widget);
        return widget;
    }

    // Null until the panel is built.
    T *built() const { return widget; }

    bool shown() const { return widget && widget->isVisible(); }

    bool hidden() const { return !widget || widget->isHidden(); }

    void hideIfBuilt()
    {
        if (widget)
            widget->hide();
    }

    bool is(const QObject *object) const { return widget && widget == object; }

    void adopt(T *made) { widget = made; }

    // The overlay teardown deletes the widget.
    void reset() { widget = nullptr; }

private:
    T *widget = nullptr;
};

// Query the window each time. A rebuild replaces the overlay widgets.
class OverlayManager final
{
public:
    enum class Role { Popup, PassiveNotice, BusyNotice, BookPrompt, Panel, Control };

    // Within a group, hide and delete widgets in inventory order. Retained
    // widgets belong to the book or to another widget's own teardown.
    enum class Removal {
        Sheet,
        Dialogs,
        Interactions,
        Actions,
        Warnings,
        Editors,
        Panels,
        Fields,
        Controls,
        Reading,
        Selection,
        Retained
    };

    struct Entry
    {
        QWidget *widget;
        Role role;
        Removal removal;

        bool popup() const { return role != Role::Panel && role != Role::Control; }
    };

    // Each feature contributes its current widgets in place, in raising order.
    // Keep the common case inline so input checks need no heap allocation.
    struct Inventory
    {
        void add(std::initializer_list<Entry> group)
        {
            for (const auto &entry : group)
                if (entry.widget)
                    entries.append(entry);
        }

    private:
        friend class OverlayManager;
        QVarLengthArray<Entry, 64> entries;
    };

    explicit OverlayManager(std::function<Inventory()> widgets) : widgets(std::move(widgets)) { }

    bool popupVisible() const;
    bool inVisiblePopup(const QWidget *target) const;
    bool inputBarrier() const;
    bool blocksRebuild(const QWidget &window) const;
    // A popup raising itself must keep its place above the others.
    void raisePopups(const QObject *raisedChild = nullptr);

    // Snapshot before detaching the controllers. Hide and disconnect before
    // clearing the window's pointers, then destroy what is still alive.
    class Teardown
    {
    public:
        explicit Teardown(Inventory inventory);
        void hideAndDisconnect(QObject *receiver);
        void destroy();

    private:
        QVector<QPointer<QWidget>> widgets;
    };

    Teardown teardown() const { return Teardown(widgets()); }

private:
    std::function<Inventory()> widgets;
    bool raising = false;
};

} // namespace kobalt::reader
