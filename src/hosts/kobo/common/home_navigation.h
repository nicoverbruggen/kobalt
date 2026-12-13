#pragma once
#include <QKeyEvent>
#include <utility>

namespace kobalt::nickel {
// Nickel sends both edges of the Home key. Delay navigation until Kobalt
// releases the book, and forget it if the reader stays open.
class HomeNavigation
{
public:
    bool pending() const { return destination != nullptr; }

    bool request(const QKeyEvent &event, void (*goHome)())
    {
        if (event.type() != QEvent::KeyPress || event.isAutoRepeat() || pending() || !goHome)
            return false;
        destination = goHome;
        return true;
    }

    void cancel() { destination = nullptr; }

    void finish(bool blocked)
    {
        const auto goHome = std::exchange(destination, nullptr);
        if (goHome && !blocked)
            goHome();
    }

private:
    void (*destination)() = nullptr;
};
} // namespace kobalt::nickel
