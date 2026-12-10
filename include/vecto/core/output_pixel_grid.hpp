#pragma once

#include "vecto/core/evaluator.hpp"

#include <cstdint>
#include <unordered_map>

namespace vecto::core {

// Pixel-art output adjustments of one evaluated output frame (OUTPUT-005). Disposable:
// computed from the evaluated scene for one render setting, never stored in the document.
struct OutputPixelGrid final {
  bool antialiasing{true};
  // Whole-pixel nearest enlargement; the renderer draws the grid divided by it first.
  std::uint32_t upscale{1};
  // Pixel Snap: a world-space translation per snap key. Items whose key is absent
  // do not move. Every item of one snap unit shares the same translation.
  std::unordered_map<Uuid, Point> offsets;
};

// Generator output (Cloner, Repeat, ...) moves with its outermost generator; any
// other item moves with the object that owns it.
[[nodiscard]] inline Uuid pixel_snap_key(const DrawItem& item) noexcept {
  return item.clone_occurrences.empty() ? item.owner : item.clone_occurrences.back().cloner;
}

// The translation Pixel Snap applies to `item` (zero when it does not move).
[[nodiscard]] inline Point pixel_snap_offset(const OutputPixelGrid* grid, const DrawItem& item) noexcept {
  if (!grid || grid->offsets.empty()) return {};
  const auto found = grid->offsets.find(pixel_snap_key(item));
  return found == grid->offsets.end() ? Point{} : found->second;
}

}  // namespace vecto::core
