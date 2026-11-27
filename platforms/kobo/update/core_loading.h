#pragma once
#include <QLibrary>

namespace kobalt::update {
// How the bootstrap loads the reader core. Keep the core's symbols out of the
// global scope, as Qt does for plugins. Every NickelHook mod exports
// `NickelHook`. A global core would make each mod loaded after it run Kobalt's
// descriptor, which clears Kobalt's original pointers and crashes Nickel.
inline QLibrary::LoadHints coreLoadHints()
{
    return QLibrary::ResolveAllSymbolsHint;
}
} // namespace kobalt::update
