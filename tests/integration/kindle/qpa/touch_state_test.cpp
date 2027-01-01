#include "touch_state.h"

#include <cstdlib>
#include <iostream>
#include <limits>

static void check(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

int main()
{
    check(kindle::oasisProfile("zelda300"), "Oasis 2 and 3 must probe for page buttons");
    for (const auto *profile : { "wario212", "wario300", "rex167", "rex300", "mtk300",
                                 "colorsoft300", "scribe300", "scribecolor300", "unknown", "" })
        check(!kindle::oasisProfile(profile), "Only Oasis models should probe for page buttons");

    bool oppositeGrip = false;
    check(kindle::oasisPageKey(104, oppositeGrip, true) == Qt::Key_F23
                  && kindle::oasisPageKey(109, oppositeGrip, true) == Qt::Key_F24
                  && kindle::oasisPageKey(104, oppositeGrip, false) == Qt::Key_PageDown
                  && kindle::oasisPageKey(109, oppositeGrip, false) == Qt::Key_PageUp,
          "The top Oasis button should advance in the upright grip");
    check(kindle::oasisPortraitGrip(16, oppositeGrip) && oppositeGrip,
          "The opposite portrait grip was ignored");
    check(kindle::oasisPageKey(109, oppositeGrip, true) == Qt::Key_F23
                  && kindle::oasisPageKey(104, oppositeGrip, true) == Qt::Key_F24
                  && kindle::oasisPageKey(109, oppositeGrip, false) == Qt::Key_PageDown
                  && kindle::oasisPageKey(104, oppositeGrip, false) == Qt::Key_PageUp
                  && kindle::oasisPageKey(116, oppositeGrip, true) == Qt::Key_unknown,
          "The opposite grip must swap only the two page keys");
    check(!kindle::oasisPortraitGrip(17, oppositeGrip) && oppositeGrip
                  && kindle::oasisPortraitGrip(15, oppositeGrip) && !oppositeGrip,
          "A landscape event changed the portrait grip or upright was ignored");

    kindle::TouchState legacy;
    legacy.forgetPositions();
    legacy.tracking(1);
    legacy.position(true, 12);
    legacy.frameSent();
    check(!legacy.sentDown, "A partial slot snapshot caused a press");
    legacy.position(false, 37);
    legacy.frameSent();
    check(legacy.sentDown && legacy.x == 12 && legacy.y == 37, "A complete slot was ignored");
    legacy.forgetPositions();
    check(!legacy.hasPosition(), "A dropped frame retained stale coordinates");

    kindle::TouchState cypress;
    cypress.slot = 255;
    cypress.position(true, 314);
    cypress.tracking(1);
    check(cypress.down && cypress.primarySlot == 255 && cypress.x == 314,
          "The highest advertised Oasis slot was rejected");
    cypress.slot = 256;
    cypress.position(true, 999);
    cypress.tracking(-1);
    check(cypress.down && cypress.x == 314, "An out-of-range slot disturbed the primary contact");

    kindle::TouchState touch;
    touch.slot = 3;
    touch.tracking(100);
    touch.position(true, 41);
    touch.position(false, 67);
    check(touch.down && touch.primarySlot == 3, "first contact owns the pointer");
    touch.frameSent();
    check(touch.slot == 3, "protocol B slot persists across SYN_REPORT");
    touch.slot = 4;
    touch.tracking(101);
    touch.position(true, 103);
    touch.position(false, 209);
    check(touch.x == 41 && touch.y == 67, "second contact cannot move the primary pointer");
    touch.tracking(-1);
    check(touch.down, "second contact release cannot end the drag");
    touch.slot = 3;
    touch.tracking(-1);
    check(!touch.down && touch.sentDown && touch.primarySlot == 3,
          "primary release retains ownership until dispatched");
    touch.slot = 4;
    touch.tracking(102);
    check(!touch.down, "second contact cannot replace an undelivered release");
    touch.frameSent();
    touch.tracking(103);
    check(touch.down && touch.primarySlot == 4, "new contact can start after release");
    check(touch.x == 103 && touch.y == 209, "new owner lost its slot coordinates");
    touch.contact(false);
    check(!touch.down, "BTN_TOUCH release works without tracking-id lift");
    touch.frameSent();
    touch.slot = 4;
    touch.contact(true, true);
    check(touch.primarySlot == -1, "protocol B BTN_TOUCH cannot claim a stale slot");
    touch.slot = 7;
    touch.position(true, 123);
    touch.position(false, 456);
    touch.tracking(104);
    check(touch.x == 123 && touch.y == 456, "coordinates before tracking id belong to their slot");
    touch.frameSent();
    touch.slot = 8;
    touch.position(true, 900);
    touch.position(false, 800);
    touch.tracking(105);
    check(touch.x == 123 && touch.y == 456, "secondary coordinates cannot move a drag");
    touch.slot = 7;
    touch.tracking(-1);
    touch.frameSent();
    touch.slot = 8;
    touch.tracking(-1);
    touch.tracking(106);
    touch.position(false, 801);
    check(touch.x == 900 && touch.y == 801, "new contact keeps its slot's omitted unchanged axis");
    touch.slot = kindle::TouchState::maximumSlots;
    touch.position(true, 10);
    check(touch.x == 900, "invalid slot cannot index outside the coordinate cache");
    check(kindle::axisPosition(10, 10, 110) == 0, "minimum maps to first pixel");
    check(kindle::axisPosition(110, 10, 110) == 1, "maximum maps to last pixel");
    check(kindle::axisPosition(-1, 10, 110) == 0, "low outlier is clamped");
    check(kindle::axisPosition(999, 10, 110) == 1, "high outlier is clamped");
    check(kindle::axisPosition(50, 10, 10) == 0, "degenerate axis cannot divide by zero");
    check(kindle::axisPosition(0, std::numeric_limits<int>::min(), std::numeric_limits<int>::max())
                  > 0.49,
          "wide axis range cannot overflow");
    kindle::ContactGate gate;
    check(gate.deliver(true), "Awake contact was blocked");
    gate.setBlocked(true, true);
    check(!gate.deliver(true), "Sleep contact was delivered");
    gate.setBlocked(false, true);
    check(!gate.deliver(true) && !gate.deliver(false), "Held contact survived wake as a gesture");
    check(gate.deliver(true), "Fresh wake contact was not accepted");
    gate.setBlocked(true, false);
    check(!gate.deliver(true) && !gate.deliver(false), "Sleeping tap was delivered");
    gate.setBlocked(false, false);
    check(gate.deliver(true), "Completed sleeping tap blocked the next awake contact");

    // Protocol A resets down after every packet. Sleep between two packets
    // must not turn a finger still on the panel into a fresh press on wake.
    kindle::ContactGate packetGate;
    kindle::TouchState packet;
    packet.contact(true);
    packet.position(true, 12);
    packet.position(false, 37);
    check(packetGate.deliver(packet.down), "Initial packet was blocked");
    packet.frameSent();
    packet.down = false;
    packetGate.setBlocked(true, packet.down);
    packet.frameSent();
    packetGate.setBlocked(false, packet.down);
    packet.contact(true);
    check(!packetGate.deliver(packet.down), "Held packet contact became a fresh wake press");
    check(!packetGate.deliver(false), "A suppressed packet produced a release");
    check(packetGate.deliver(true), "A fresh packet was blocked after lift");
    return 0;
}
