#pragma once

namespace kobalt::tapZones {
enum class Layout { LeftRight, Reversed, TopBottom, OneHanded };
enum class MenuTap { Enabled, Disabled };
inline constexpr Layout layouts[] = { Layout::LeftRight, Layout::Reversed, Layout::TopBottom,
                                      Layout::OneHanded };
} // namespace kobalt::tapZones
