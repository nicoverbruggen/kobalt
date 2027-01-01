#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace kobalt::nickel_qt5 {
// The anonymous PermissionRequest callback follows BluetoothManager's deleting destructor.
// Match exact call encodings too. Unknown layouts disable attribution.
inline std::uintptr_t bluetoothVetoCaller(std::uintptr_t anchor, std::uintptr_t segment,
                                          std::size_t bytes)
{
    constexpr std::size_t offset = 0x48;
    if (anchor < segment || anchor - segment > bytes || bytes - (anchor - segment) < offset + 32)
        return 0;
    const auto start = anchor + offset;
    const auto *code = reinterpret_cast<const unsigned char *>(start);
    // 4.38, 4.42, 4.45 and 4.46. Each row encodes up() and both
    // powermanager() calls. Only the first category lookup is unconditional
    // on the veto branch.
    static constexpr std::uint16_t calls[][6] = {
        { 0xf763, 0xeb9a, 0xf72b, 0xefa6, 0xf72b, 0xef9e },
        { 0xf763, 0xea5a, 0xf72b, 0xed2a, 0xf72b, 0xed22 },
        { 0xf761, 0xe8a0, 0xf729, 0xe910, 0xf729, 0xe908 },
        { 0xf75f, 0xee22, 0xf727, 0xeba8, 0xf727, 0xeba0 },
        { 0xf75f, 0xec9e, 0xf727, 0xe804, 0xf726, 0xeffc },
    };
    for (const auto &call : calls) {
        const std::uint16_t decision[] = {
            0x685b,  0x6888, 0x681d, call[0], call[1], 0x2800, 0xd0e7,  call[2],
            call[3], 0x7a03, 0xb913, 0x2300,  0x702b,  0xe7e0, call[4], call[5],
        };
        if (std::memcmp(code, decision, sizeof(decision)) == 0)
            return start + 0x12;
    }
    return 0;
}
} // namespace kobalt::nickel_qt5
