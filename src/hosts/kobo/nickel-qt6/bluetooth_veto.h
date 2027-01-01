#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace kobalt::nickel_qt6 {
// The anonymous PermissionRequest callback follows BluetoothManager's stopScan.
// Match exact call encodings too. Unknown layouts disable attribution.
inline std::uintptr_t bluetoothVetoCaller(std::uintptr_t anchor, std::uintptr_t segment,
                                          std::size_t bytes)
{
    constexpr std::size_t offset = 0x150;
    if (anchor < segment || anchor - segment > bytes || bytes - (anchor - segment) < offset + 96)
        return 0;
    const auto start = anchor + offset;
    const auto *code = reinterpret_cast<const unsigned char *>(start);
    // 5.18, 6.0 and 6.1. up() branches to a logging helper followed
    // by the denial store. The helper hides the original category caller.
    static constexpr std::uint16_t calls[][3] = {
        { 0xf5e7, 0xefe4, 0xfe6e }, { 0xf5e7, 0xeebe, 0xfe6e }, { 0xf5d6, 0xef24, 0xfe6e },
        { 0xf5d6, 0xefd2, 0xfe6e }, { 0xf5d0, 0xed18, 0xfdb8 },
    };
    for (const auto &call : calls) {
        const std::uint16_t query[] = { 0x685b, 0x6890, 0x681d, call[0], call[1], 0xb9f0 };
        // cbnz r0 jumps over the return and slot destruction paths.
        const std::uint16_t deny[] = { 0x4b1b, 0xa802, 0x58e1, 0xf7fe, call[2], 0xf89d,
                                       0x300c, 0xb913, 0x2300, 0x702b, 0xe7d5 };
        if (std::memcmp(code, query, sizeof(query)) == 0
            && std::memcmp(code + 74, deny, sizeof(deny)) == 0)
            return start + 0x0a;
    }
    return 0;
}
} // namespace kobalt::nickel_qt6
