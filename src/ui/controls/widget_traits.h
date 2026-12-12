#pragma once
#include <QCoreApplication>
#include <QEvent>
#include <QWidget>

namespace kobalt::ui {
// Controls with their own gestures inherit WidgetTraits alongside their widget
// base. The pager can query any receiver without searching its children.
class WidgetTraits
{
public:
    static bool ownsSwipes(const QWidget *widget)
    {
        const auto *traits = dynamic_cast<const WidgetTraits *>(widget);
        return traits && traits->swipeOwner == Flag::On;
    }

    static bool preservesHold(const QWidget *widget)
    {
        const auto *traits = dynamic_cast<const WidgetTraits *>(widget);
        return traits && traits->holdAction == Flag::On;
    }

    void setOwnsSwipes(bool enabled) { set(swipeOwner, enabled); }

    void setPreservesHold(bool enabled) { set(holdAction, enabled); }

    static QEvent::Type changeEventType()
    {
        static const auto type = static_cast<QEvent::Type>(QEvent::registerEventType());
        return type;
    }

protected:
    explicit WidgetTraits(QWidget *widget) : widget(widget) { }

    ~WidgetTraits() = default;
    WidgetTraits(const WidgetTraits &) = delete;

private:
    // Assigning false for the first time still notifies the row. Assigning
    // the same value again must not resynchronize its labels.
    enum class Flag : unsigned char { Unset, Off, On };

    void set(Flag &flag, bool enabled)
    {
        const auto next = enabled ? Flag::On : Flag::Off;
        if (flag == next)
            return;
        flag = next;
        QEvent event(changeEventType());
        QCoreApplication::sendEvent(widget, &event);
    }

    QWidget *const widget;
    Flag swipeOwner = Flag::Unset;
    Flag holdAction = Flag::Unset;
};
} // namespace kobalt::ui
