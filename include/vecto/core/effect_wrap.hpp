#pragma once

#include "vecto/core/effect_types.hpp"

#include <array>
#include <optional>
#include <string_view>

// FX Wrap Edges: inside a Pattern, a filter that wraps reads the tile as a periodic
// image, so what leaves one edge comes back in on the opposite edge and the tile
// stays seamless. Outside a Pattern the setting has no effect.
namespace vecto::core {

enum class EffectWrapEdges : std::uint8_t { both, horizontal, vertical, off };

inline constexpr std::array<std::string_view, 4> kEffectWrapEdgesNames{"both", "horizontal", "vertical", "off"};

[[nodiscard]] constexpr std::string_view effect_wrap_edges_name(EffectWrapEdges value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kEffectWrapEdgesNames.size() ? kEffectWrapEdgesNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<EffectWrapEdges> parse_effect_wrap_edges(std::string_view value) noexcept {
  for (std::size_t index = 0; index < kEffectWrapEdgesNames.size(); ++index) {
    if (kEffectWrapEdgesNames[index] == value) return static_cast<EffectWrapEdges>(index);
  }
  return std::nullopt;
}

// Filters whose result at a pixel depends only on nearby pixels of their input, within
// the reach their bounds already declare. Only these can wrap: pointwise colour
// filters have nothing to wrap, and filters placed by a center, the view, time, a
// whole-image analysis, a simulation or their own random pattern would still leave
// a seam even with a wrapped input. Noise Deform wraps because its noise is Seamless
// inside a Pattern by default.
[[nodiscard]] constexpr bool effect_wraps_tile_edges(EffectType type) noexcept {
  switch (type) {
    case EffectType::gaussian_blur:
    case EffectType::high_pass:
    case EffectType::lens_blur:
    case EffectType::directional_blur:
    case EffectType::drop_shadow:
    case EffectType::inner_shadow:
    case EffectType::outer_glow:
    case EffectType::inner_glow:
    case EffectType::exponential_glow:
    case EffectType::bloom:
    case EffectType::halation:
    case EffectType::streaks:
    case EffectType::pixelate:
    case EffectType::erode_dilate:
    case EffectType::neighborhood_filter:
    case EffectType::bevel_emboss:
    case EffectType::contour_lines:
    case EffectType::sharpen:
    case EffectType::kuwahara:
    case EffectType::edge_smoothing:
    case EffectType::normal_map:
    case EffectType::stroke:
    case EffectType::round_corners:
    case EffectType::distance:
    case EffectType::curvature:
    case EffectType::ambient_occlusion:
    case EffectType::noise_deform:
    // Flood Fill has no bounded reach: it labels the tile as a torus instead
    // (texture-maps.md section 6.5, EffectWrap::cell).
    case EffectType::flood_fill:
      return true;
    default:
      return false;
  }
}

// The authored setting as it applies: Off for filters that cannot wrap.
[[nodiscard]] constexpr EffectWrapEdges effective_wrap_edges(EffectType type, EffectWrapEdges value) noexcept {
  return effect_wraps_tile_edges(type) ? value : EffectWrapEdges::off;
}

} // namespace vecto::core
