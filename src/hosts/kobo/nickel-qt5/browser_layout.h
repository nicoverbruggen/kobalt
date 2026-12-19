#pragma once
#include "hosts/kobo/nickel-fixes/wifi-idle/nickelfix/sync/code_signature.h"

namespace kobalt::nickel_qt5 {
// WebSearchMixin::openUrl allocates 20 bytes. The constructor places the QUrl
// at +8, the modal flag at +12 and the QString at +16. Check the instructions
// and field offsets exactly, but allow the linker to move the verified targets.
inline const nfx::CodeSignature &browserConstructor()
{
    static const nfx::CodeReference calls[] = { { 8, "_ZN7QObjectC2EPS_" },
                                                { 26, "_ZN4QUrlC1Ev" },
                                                { 46, "_ZN7QObjectD2Ev" },
                                                { 50, "__cxa_end_cleanup" } };
    static const nfx::CodeReference data[] = { { 60, "_ZTV22BrowserWorkflowManager" },
                                               { 64, "_ZN10QArrayData11shared_nullE" } };
    static const nfx::CodeSignature signature = {
        68,    56,
        18,    "a36a59b80fbb9665bab1e06bbd6d7ccd1b51ab925044080025ac0aeaf208dfa6",
        calls, sizeof(calls) / sizeof(*calls),
        data,  sizeof(data) / sizeof(*data)
    };
    return signature;
}
} // namespace kobalt::nickel_qt5
