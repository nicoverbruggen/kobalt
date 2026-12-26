#pragma once

#include <QByteArray>
#include <Qt>
#include <algorithm>
#include <array>

namespace kindle {

inline bool oasisProfile(const QByteArray &profile)
{
    return profile == "zelda300";
}

// The Oasis sends fixed codes. Give the reader the held position once, and
// keep the Library's ordinary page keys.
inline Qt::Key oasisPageKey(unsigned code, bool oppositeGrip, bool reader)
{
    if (code != 104 && code != 109)
        return Qt::Key_unknown;
    const bool upper = (code == 104) != oppositeGrip;
    if (reader)
        return upper ? Qt::Key_F23 : Qt::Key_F24;
    return upper ? Qt::Key_PageDown : Qt::Key_PageUp;
}

// The bma2x2 driver reports portrait orientations on bma_interrupt (ABS_PRESSURE).
inline bool oasisPortraitGrip(int value, bool &oppositeGrip)
{
    if (value != 15 && value != 16)
        return false;
    oppositeGrip = value == 16;
    return true;
}

struct ContactGate
{
    bool blocked = false, waitingForLift = false;
    // Protocol A clears down between packets. Only an empty report proves lift.
    bool lastContact = false;

    void setBlocked(bool value, bool contactDown)
    {
        if (value && !blocked)
            waitingForLift = waitingForLift || contactDown || lastContact;
        blocked = value;
    }

    bool deliver(bool contactDown)
    {
        lastContact = contactDown;
        const bool allowed = !blocked && !waitingForLift;
        if (blocked && contactDown)
            waitingForLift = true;
        if (!contactDown)
            waitingForLift = false;
        return allowed;
    }
};

// The prototype exposes one finger as a pointer. Other slots cannot steal a drag.
struct TouchState
{
    // Oasis 3's Cypress driver advertises slots 0 through 255.
    static constexpr int maximumSlots = 256;

    struct Position
    {
        int x = 0, y = 0;
        bool knownX = true, knownY = true;
    };

    std::array<Position, maximumSlots> positions{};
    int slot = 0;
    int primarySlot = -1;
    int x = 0;
    int y = 0;
    bool down = false;
    bool sentDown = false;
    bool dropped = false;
    bool skipPacket = false;

    void tracking(int id)
    {
        if (slot < 0 || slot >= maximumSlots)
            return;
        if (id >= 0 && primarySlot < 0) {
            primarySlot = slot;
            down = true;
            x = positions[slot].x;
            y = positions[slot].y;
        } else if (id < 0 && primarySlot == slot) {
            down = false;
            // Keep ownership until the release frame has been delivered.
        }
    }

    void contact(bool value, bool slotted = false)
    {
        if (!value)
            down = false;
        // BTN_TOUCH precedes ABS_MT_SLOT. Only TRACKING_ID can choose the
        // owning slot in protocol B; the current slot may be an old contact.
        else if (!slotted && primarySlot < 0) {
            primarySlot = slot;
            down = true;
        } else if (!slotted && primarySlot == slot) {
            down = true;
        }
    }

    void position(bool horizontal, int value)
    {
        if (skipPacket || slot < 0 || slot >= maximumSlots)
            return;
        auto &position = positions[slot];
        (horizontal ? position.x : position.y) = value;
        (horizontal ? position.knownX : position.knownY) = true;
        if (primarySlot == slot) {
            x = position.x;
            y = position.y;
        }
    }

    bool acceptsPosition() const { return !skipPacket && (primarySlot < 0 || slot == primarySlot); }

    void forgetPositions() { positions.fill({ 0, 0, false, false }); }

    bool hasPosition() const
    {
        return primarySlot >= 0 && positions[primarySlot].knownX && positions[primarySlot].knownY;
    }

    void frameSent()
    {
        sentDown = down && hasPosition();
        if (!down)
            primarySlot = -1;
        skipPacket = false;
    }
};

inline double axisPosition(int value, int minimum, int maximum)
{
    if (maximum <= minimum)
        return 0;
    return std::clamp((double(value) - minimum) / (double(maximum) - minimum), 0.0, 1.0);
}

} // namespace kindle
