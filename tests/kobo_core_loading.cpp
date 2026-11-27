#include "platforms/kobo/update/core_loading.h"
#include <QCoreApplication>
#include <QLibrary>
#include <cstdio>
#include <dlfcn.h>

// The bootstrap loads the reader core before Qt loads later mods. Each library
// must keep reading its own `NickelHook`; see core_loading.h.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 3) {
        std::fprintf(stderr, "Usage: %s CORE MOD\n", argv[0]);
        return 2;
    }
    QLibrary core{ QString::fromLocal8Bit(argv[1]) };
    core.setLoadHints(kobalt::update::coreLoadHints());
    if (!core.load()) {
        std::fprintf(stderr, "FAIL: core: %s\n", qPrintable(core.errorString()));
        return 1;
    }
    // Qt loads image format plugins, and so NickelHook mods, without RTLD_GLOBAL.
    void *mod = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    if (!mod) {
        std::fprintf(stderr, "FAIL: mod: %s\n", dlerror());
        return 1;
    }
    using Descriptor = int (*)();
    const auto coreDescriptor = reinterpret_cast<Descriptor>(core.resolve("moduleDescriptor"));
    const auto modDescriptor = reinterpret_cast<Descriptor>(dlsym(mod, "moduleDescriptor"));
    if (!coreDescriptor || !modDescriptor) {
        std::fprintf(stderr, "FAIL: missing moduleDescriptor\n");
        return 1;
    }
    if (coreDescriptor() != 1 || modDescriptor() != 2) {
        std::fprintf(stderr, "FAIL: core reads descriptor %d, mod reads %d; expected 1 and 2\n",
                     coreDescriptor(), modDescriptor());
        return 1;
    }
    std::puts("PASS: a later mod reads its own NickelHook descriptor");
    return 0;
}
