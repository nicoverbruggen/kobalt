#include "screensaver_compatibility.h"
#include "native_lifecycle.h"
#include "support/diagnostics.h"
#include "cmake/kobo/toolchains/nickelhook-qt6/NickelHook.h"
#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>
#ifdef __APPLE__
#  include <mach-o/dyld.h>
#else
#  include <link.h>
#endif

extern "C" __attribute__((visibility("default"))) void kobalt_power_off(void *, bool);

namespace kobalt {
namespace {
constexpr auto symbol = "_ZN22N3PowerWorkflowManager8powerOffEb";
constexpr auto replacement = "hook_N3PowerWorkflowManager_powerOff";

struct Inspection
{
    bool ready;
    const char *reason;
    void **reconnect = nullptr;
};

bool matches(const nh_hook &entry, const char *target, const char *name = nullptr)
{
    return entry.sym && !std::strcmp(entry.sym, target) && entry.sym_new
            && (!name || !std::strcmp(entry.sym_new, name)) && entry.lib
            && (!std::strcmp(entry.lib, "libnickel.so.1.0.0")
                || !std::strcmp(entry.lib, "/usr/local/Kobo/libnickel.so.1.0.0"))
            && entry.out;
}

// Follow only the declared call-through of the mod that owns this exact callback.
// Never change an unrelated mod's pointer or invoke its code to test it.
void *forwardTarget(void *callback)
{
    Dl_info owner{};
    if (!dladdr(callback, &owner) || !owner.dli_fname)
        return nullptr;
    auto *handle = dlopen(owner.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
    if (!handle)
        return nullptr;
    auto *mod = static_cast<nh *>(dlsym(handle, "NickelHook"));
    Dl_info descriptor{};
    void *next = nullptr;
    if (mod && dladdr(mod, &descriptor) && descriptor.dli_fbase == owner.dli_fbase) {
        for (auto *entry = mod->hook; entry && entry->sym; ++entry) {
            if (!matches(*entry, symbol) || dlsym(handle, entry->sym_new) != callback)
                continue;
            next = *entry->out;
            break;
        }
    }
    dlclose(handle);
    return next;
}

void *chainEnd(void *next, void *stock, void *hook)
{
    std::vector<void *> visited;
    while (next && next != stock && next != hook
           && next != reinterpret_cast<void *>(kobalt_power_off)) {
        if (std::find(visited.begin(), visited.end(), next) != visited.end())
            return nullptr;
        visited.push_back(next);
        next = forwardTarget(next);
    }
    return next;
}

// Versions 1.0 and 1.1 declare only handleSleep. Version 1.2 adds showSleepView.
// Match the entire table so a broken power-off hook cannot pass as an old build.
bool sleepOnly(const nh_hook *entry)
{
    if (matches(*entry, "_ZN22N3PowerWorkflowManager13showSleepViewEv", "ns_show_sleep_view"))
        ++entry;
    return matches(*entry, "_ZN22N3PowerWorkflowManager11handleSleepEv", "ns_handle_sleep")
            && !entry[1].sym;
}

Inspection checkChain(void *handle, const void *base, const nh_hook *hooks)
{
    if (!hooks)
        return { false, "missing-table" };
    auto *stock = dlsym(RTLD_DEFAULT, symbol);
    if (!stock)
        return { false, "missing-stock" };
    auto *hook = dlsym(handle, replacement);
    auto *next = chainEnd(reinterpret_cast<void *>(nativePowerOff), stock, hook);
    if (!hook) {
        if (!sleepOnly(hooks))
            return { false, "missing-replacement" };
        if (next != stock)
            return { false, "unknown-chain" };
        return { true, "sleep-only" };
    }

    Dl_info owner{};
    if (!dladdr(hook, &owner) || owner.dli_fbase != base)
        return { false, "foreign-replacement" };
    const nh_hook *power = nullptr;
    for (auto *entry = hooks; entry->sym; ++entry) {
        if (std::strcmp(entry->sym, symbol))
            continue;
        if (power || !matches(*entry, symbol, replacement))
            return { false, "invalid-descriptor" };
        power = entry;
    }
    if (!power)
        return { false, "missing-descriptor" };

    // Loaded last, Kobalt already wraps Screensaver. In the other order,
    // reconnect the save gate only through a known call-through pointer.
    auto *ours = reinterpret_cast<void *>(kobalt_power_off);
    auto *afterScreensaver = chainEnd(*power->out, stock, hook);
    if (next == hook && afterScreensaver == stock)
        return { true, "wrapped" };
    if (next == stock && afterScreensaver == ours)
        return { true, "chained" };
    if (next == stock && *power->out == stock)
        return { true, "chained", power->out };
    return { false, "unknown-chain" };
}

void inspect(const char *path, const void *base, Inspection &result, int &found)
{
    if (!path || !*path)
        return;
    // NOLOAD is essential: this check must not initialize another plugin.
    auto *handle = dlopen(path, RTLD_LAZY | RTLD_NOLOAD);
    if (!handle)
        return;
    auto *mod = static_cast<nh *>(dlsym(handle, "NickelHook"));
    Dl_info owner{};
    if (!mod || !dladdr(mod, &owner) || owner.dli_fbase != base || !mod->info || !mod->info->name
        || std::strcmp(mod->info->name, "Nickel Screensaver")) {
        dlclose(handle);
        return;
    }
    if (++found == 1)
        result = checkChain(handle, base, mod->hook);
    else
        result = { false, "multiple-instances" };
    dlclose(handle);
}
} // namespace

bool connectScreensaverPowerOff()
{
    Inspection result{};
    int found = 0;
#ifdef __APPLE__
    for (uint32_t i = 0; i < _dyld_image_count(); ++i)
        inspect(_dyld_get_image_name(i), _dyld_get_image_header(i), result, found);
#else
    struct Library
    {
        std::string path;
        const void *base;
    };

    std::vector<Library> libraries;
    // The callback holds a loader lock. Calling dlopen here can deadlock
    // against another thread loading a library under the other loader lock.
    // Own the names before returning; the loader's pointers can then expire.
    dl_iterate_phdr(
            [](dl_phdr_info *info, size_t, void *data) {
                if (info->dlpi_name && *info->dlpi_name)
                    static_cast<std::vector<Library> *>(data)->push_back(
                            { info->dlpi_name, reinterpret_cast<void *>(info->dlpi_addr) });
                return 0;
            },
            &libraries);
    for (const auto &library : libraries)
        inspect(library.path.c_str(), library.base, result, found);
#endif
    if (!found)
        return true;
    if (result.ready && result.reconnect)
        *result.reconnect = reinterpret_cast<void *>(kobalt_power_off);
    diagnostic("screensaver-power-hook",
               { { "ready", result.ready }, { "instances", found }, { "reason", result.reason } },
               false);
    return result.ready;
}
} // namespace kobalt
