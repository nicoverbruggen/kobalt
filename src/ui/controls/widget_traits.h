#pragma once
#include <QCoreApplication>
#include <QEvent>
#include <QWidget>

namespace kobalt::ui {
// Controls opt in alongside their widget base. Callers can query a receiver
// without searching its children or knowing its concrete type.
class WidgetTraits
{
public:
    static bool isNavigationBar(const QWidget *widget)
    {
        const auto *traits = dynamic_cast<const WidgetTraits *>(widget);
        return traits && traits->navigationBar == Flag::On;
    }

    void setNavigationBar(bool enabled) { set(navigationBar, enabled); }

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

    static bool isPrimaryAction(const QWidget *widget)
    {
        const auto *traits = dynamic_cast<const WidgetTraits *>(widget);
        return traits && traits->primary == Flag::On;
    }

    static bool invertsOnPress(const QWidget *widget)
    {
        const auto *traits = dynamic_cast<const WidgetTraits *>(widget);
        return traits && traits->invertPressed == Flag::On;
    }

    static bool hasModalLeftRule(const QWidget *widget)
    {
        const auto *traits = dynamic_cast<const WidgetTraits *>(widget);
        return traits && traits->modalLeftRule == Flag::On;
    }

    void setPrimaryAction(bool enabled) { set(primary, enabled); }

    void setInvertsOnPress(bool enabled) { set(invertPressed, enabled); }

    void setModalLeftRule(bool enabled) { set(modalLeftRule, enabled); }

    bool isStandardModal() const { return standardModal == Flag::On; }

    void setStandardModal(bool enabled) { set(standardModal, enabled); }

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
    Flag navigationBar = Flag::Unset;
    Flag swipeOwner = Flag::Unset;
    Flag holdAction = Flag::Unset;
    Flag primary = Flag::Unset;
    Flag invertPressed = Flag::Unset;
    Flag modalLeftRule = Flag::Unset;
    Flag standardModal = Flag::Unset;
};
} // namespace kobalt::ui
