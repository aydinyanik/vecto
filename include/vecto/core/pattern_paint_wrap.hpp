#pragma once

#include "vecto/core/document_value_types.hpp"
#include <array>
#include <cstdint>
#include <optional>

namespace vecto::core {

class Document;

// Periodic storage of a Paint Layer inside a Pattern (docs/features/patterns.md
// section 4.4). The canonical domain is one cell in layer pixels; every write is
// repeated at the lattice translations that reach the domain plus an apron, and
// reads wrap into the domain, so painting is seamless by construction.
struct PaintWrap final {
  std::int64_t x0{}, y0{}, width{1}, height{1};
  std::int64_t shift_x{};  // Brick: each row shifts right by this many pixels
  std::int64_t shift_y{};  // Half-drop: each column shifts down by this many pixels
  friend bool operator==(const PaintWrap&, const PaintWrap&) = default;
};
// Duplicated neighbour pixels around the domain feed seamless filtering.
inline constexpr std::int64_t kPaintWrapApron = 2;

[[nodiscard]] inline std::int64_t paint_wrap_floor_div(std::int64_t value, std::int64_t step) noexcept {
  const auto quotient = value / step;
  return quotient * step > value ? quotient - 1 : quotient;
}
// Pixel translation that moves (x, y) into the canonical domain.
[[nodiscard]] inline std::array<std::int64_t, 2> paint_wrap_offset(const PaintWrap& wrap, std::int64_t x,
                                                                   std::int64_t y) noexcept {
  std::int64_t nx = x, ny = y;
  if (wrap.shift_y == 0) {
    const auto row = paint_wrap_floor_div(ny - wrap.y0, wrap.height);
    ny -= row * wrap.height; nx -= row * wrap.shift_x;
    nx -= paint_wrap_floor_div(nx - wrap.x0, wrap.width) * wrap.width;
  } else {
    const auto column = paint_wrap_floor_div(nx - wrap.x0, wrap.width);
    nx -= column * wrap.width; ny -= column * wrap.shift_y;
    ny -= paint_wrap_floor_div(ny - wrap.y0, wrap.height) * wrap.height;
  }
  return {nx - x, ny - y};
}

// The wrap of a Paint Layer nested in an enabled Pattern, or none when the layer
// is outside one, rotated/scaled relative to it, or its pixel period is not whole.
[[nodiscard]] std::optional<PaintWrap> paint_layer_pattern_wrap(const Document& document, const Uuid& layer);

}  // namespace vecto::core
