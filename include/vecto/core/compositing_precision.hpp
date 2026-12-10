#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// Floating-point format of compositing and effect surfaces: Half is RGBA F16,
// Full is RGBA F32 where the GPU renders and blends it (otherwise renderers fall
// back to Half). The document's value sets the output target; the interactive
// canvas and its retained tiles stay Half (interactive quality may differ from
// Final). Objects override it for their own offscreen work, inherited down the
// hierarchy. A structural setting, not an animated property.
enum class CompositingPrecision : std::uint8_t { half, full };
inline constexpr std::array<CompositingPrecision, 2> kCompositingPrecisions{
    CompositingPrecision::half, CompositingPrecision::full};
[[nodiscard]] constexpr std::string_view compositing_precision_name(CompositingPrecision value) noexcept {
  return value == CompositingPrecision::full ? "float" : "half";
}
[[nodiscard]] constexpr std::string_view compositing_precision_label(CompositingPrecision value) noexcept {
  return value == CompositingPrecision::full ? "32-bit Float" : "16-bit Half Float";
}
[[nodiscard]] constexpr std::optional<CompositingPrecision> parse_compositing_precision(std::string_view name) noexcept {
  for (const auto value : kCompositingPrecisions)
    if (compositing_precision_name(value) == name) return value;
  return std::nullopt;
}

}  // namespace vecto::core
