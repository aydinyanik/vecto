#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Paint order of a generator's members (Cloner clones, Text characters, Blend steps).
// Default keeps the generator's own stacking; Random shuffles it by the Draw Order
// Seed. The other modes compare evaluated member bounds after Effectors: their
// centers against the population bounds (Center, the center lines, the corners), or
// their size. Effector Draw Order offsets then move members by that many places.
// Member identity (Index Fields, gradients) never changes with the paint order.
enum class GeneratedDrawOrder : std::uint8_t {
  automatic, reverse, lower_on_top, higher_on_top, right_on_top, left_on_top, larger_on_top, smaller_on_top,
  random, center_on_top, edges_on_top, vertical_center_on_top, horizontal_center_on_top, top_left_on_top,
  top_right_on_top, bottom_left_on_top, bottom_right_on_top, wider_on_top, narrower_on_top, taller_on_top,
  shorter_on_top
};
inline constexpr std::array<std::string_view, 21> kGeneratedDrawOrders{
    "default", "reverse", "lower-on-top", "higher-on-top", "right-on-top", "left-on-top", "larger-on-top",
    "smaller-on-top", "random", "center-on-top", "edges-on-top", "vertical-center-on-top",
    "horizontal-center-on-top", "top-left-on-top", "top-right-on-top", "bottom-left-on-top", "bottom-right-on-top",
    "wider-on-top", "narrower-on-top", "taller-on-top", "shorter-on-top"};
inline constexpr std::array<std::string_view, 21> kGeneratedDrawOrderLabels{
    "Default", "Reverse", "Lower on Top", "Higher on Top", "Right on Top", "Left on Top", "Larger on Top",
    "Smaller on Top", "Random", "Center on Top", "Edges on Top", "Vertical Center on Top",
    "Horizontal Center on Top", "Top Left on Top", "Top Right on Top", "Bottom Left on Top", "Bottom Right on Top",
    "Wider on Top", "Narrower on Top", "Taller on Top", "Shorter on Top"};
// Upper bound of the Draw Order Seed (generators, Blend and Text).
inline constexpr std::int64_t kGeneratedDrawOrderSeedMaximum = 2147483647;

inline std::string_view generated_draw_order_name(GeneratedDrawOrder value) {
  const auto index = static_cast<std::size_t>(value);
  return index < kGeneratedDrawOrders.size() ? kGeneratedDrawOrders[index] : std::string_view{};
}
inline std::optional<GeneratedDrawOrder> parse_generated_draw_order(std::string_view name) {
  const auto found = std::ranges::find(kGeneratedDrawOrders, name);
  if (found == kGeneratedDrawOrders.end()) return std::nullopt;
  return static_cast<GeneratedDrawOrder>(found - kGeneratedDrawOrders.begin());
}
}  // namespace vecto::core
