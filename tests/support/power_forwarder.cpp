// An unrelated mod that preserves the previous power-off callback.
#include "cmake/kobo/toolchains/nickelhook-qt6/NickelHook.h"

namespace {
using PowerOff = void (*)(void *, bool);
PowerOff next;
int calls;
nh_info info = { "Power forwarder", nullptr, nullptr, nullptr, 0 };
nh_hook hooks[] = { { "_ZN22N3PowerWorkflowManager8powerOffEb", "forwardPowerOff",
                      "libnickel.so.1.0.0", nh_symoutptr(next), nullptr, false },
                    {} };
} // namespace

extern "C" {
__attribute__((visibility("default"))) nh NickelHook = { nullptr, &info, hooks, nullptr, nullptr };

__attribute__((visibility("default"))) void forwardPowerOff(void *manager, bool low)
{
    ++calls;
    next(manager, low);
}

__attribute__((visibility("default"))) int *setForwardTarget(PowerOff target)
{
    next = target;
    calls = 0;
    return &calls;
}
}
