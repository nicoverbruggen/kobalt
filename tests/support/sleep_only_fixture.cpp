// Nickel Screensaver 1.0 and 1.1 hook handleSleep. 1.2 adds showSleepView.
#include "cmake/kobo/toolchains/nickelhook-qt6/NickelHook.h"

namespace {
nh_info info = { "Nickel Screensaver", nullptr, nullptr, nullptr, 0 };
void *show, *sleepNext, *power;
nh_hook hooks[] = { { "_ZN22N3PowerWorkflowManager13showSleepViewEv", "ns_show_sleep_view",
                      "libnickel.so.1.0.0", &show, nullptr, false },
                    { "_ZN22N3PowerWorkflowManager11handleSleepEv", "ns_handle_sleep",
                      "libnickel.so.1.0.0", &sleepNext, nullptr, false },
                    {},
                    {} };
} // namespace

extern "C" {
__attribute__((visibility("default"))) nh NickelHook = { nullptr, &info, hooks, nullptr, nullptr };

__attribute__((visibility("default"))) void ns_handle_sleep(void *) { }

__attribute__((visibility("default"))) void ns_show_sleep_view(void *) { }

__attribute__((visibility("default"))) void fixtureSleepHooks(bool withView, bool withPower)
{
    NickelHook.hook = hooks + (withView ? 0 : 1);
    hooks[2] = withPower ? nh_hook{ "_ZN22N3PowerWorkflowManager8powerOffEb",
                                    "hook_N3PowerWorkflowManager_powerOff",
                                    "libnickel.so.1.0.0",
                                    &power,
                                    nullptr,
                                    true }
                         : nh_hook{};
}
}
