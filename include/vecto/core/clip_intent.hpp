#pragma once
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class IgnoreClip : std::uint8_t { off, immediate_parent, all_ancestors };
inline constexpr std::string_view ignore_clip_name(IgnoreClip value) noexcept {
  switch (value) {
    case IgnoreClip::off: return "off";
    case IgnoreClip::immediate_parent: return "immediate-parent";
    case IgnoreClip::all_ancestors: return "all-ancestors";
  }
  return {};
}
inline constexpr std::optional<IgnoreClip> parse_ignore_clip(std::string_view value) noexcept {
  for (auto mode : {IgnoreClip::off, IgnoreClip::immediate_parent, IgnoreClip::all_ancestors})
    if (ignore_clip_name(mode) == value) return mode;
  return std::nullopt;
}
} // namespace vecto::core
