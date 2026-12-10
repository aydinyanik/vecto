#pragma once

#include "vecto/core/output_pixel_grid.hpp"

#include "include/core/SkCanvas.h"

#include <cstddef>
#include <optional>

namespace vecto::renderer {

// Pixel Snap drawing (OUTPUT-005). Each snap unit draws shifted by its offset.
// A compositing scope whose items all share one offset shifts as a whole, so its
// clip and layer move with its contents; the items inside then add nothing.
namespace detail {
struct PixelSnapDrawState final {
  const core::OutputPixelGrid* grid{};
  core::Point applied{};  // Shift already on the canvas.
  int item_depth{};       // Members drawn inside a shifted item never shift again.
};
inline thread_local PixelSnapDrawState pixel_snap_state{};
}  // namespace detail

// Installs one scene's grid for its draw. Nested filter and mask scenes install
// none: they draw inside an item that has already moved.
class PixelSnapFrameScope final {
 public:
  explicit PixelSnapFrameScope(const core::OutputPixelGrid* grid) noexcept
      : previous_(detail::pixel_snap_state) {
    detail::pixel_snap_state = {grid, {}, 0};
  }
  ~PixelSnapFrameScope() { detail::pixel_snap_state = previous_; }
  PixelSnapFrameScope(const PixelSnapFrameScope&) = delete;
  PixelSnapFrameScope& operator=(const PixelSnapFrameScope&) = delete;

 private:
  detail::PixelSnapDrawState previous_;
};

[[nodiscard]] inline bool pixel_snap_active() noexcept {
  const auto* grid = detail::pixel_snap_state.grid;
  return grid && !grid->offsets.empty();
}

// The offset every item in [begin, end) shares, if they all share one.
[[nodiscard]] inline std::optional<core::Point> uniform_pixel_snap_offset(
    const core::EvaluatedScene& scene, std::size_t begin, std::size_t end) {
  const auto* grid = detail::pixel_snap_state.grid;
  std::optional<core::Point> shared;
  for (auto index = begin; index < end && index < scene.items.size(); ++index) {
    const auto offset = core::pixel_snap_offset(grid, scene.items[index]);
    if (!shared) {
      shared = offset;
    } else if (shared->x != offset.x || shared->y != offset.y) {
      return std::nullopt;
    }
  }
  return shared;
}

// Translates the canvas from the applied shift to `offset`; returns the previous
// applied shift for pop_pixel_snap. The caller's matching restore() undoes the
// translation itself.
[[nodiscard]] inline core::Point push_pixel_snap(SkCanvas& canvas, core::Point offset) {
  auto& state = detail::pixel_snap_state;
  const auto previous = state.applied;
  const float dx = static_cast<float>(offset.x - previous.x);
  const float dy = static_cast<float>(offset.y - previous.y);
  if (dx != 0.0F || dy != 0.0F) canvas.translate(dx, dy);
  state.applied = offset;
  return previous;
}

inline void pop_pixel_snap(core::Point previous) noexcept {
  detail::pixel_snap_state.applied = previous;
}

// Shifts the canvas for one item's draw. No-op without Pixel Snap, for members of
// an item that already moved, or when the item's offset is already applied.
class PixelSnapItemShift final {
 public:
  PixelSnapItemShift(SkCanvas& canvas, const core::DrawItem& item) {
    auto& state = detail::pixel_snap_state;
    if (!pixel_snap_active() || state.item_depth > 0) return;
    const auto offset = core::pixel_snap_offset(state.grid, item);
    ++state.item_depth;
    entered_ = true;
    if (offset.x == state.applied.x && offset.y == state.applied.y) return;
    canvas_ = &canvas;
    canvas.save();
    previous_ = push_pixel_snap(canvas, offset);
  }
  ~PixelSnapItemShift() {
    if (canvas_) {
      canvas_->restore();
      pop_pixel_snap(previous_);
    }
    if (entered_) --detail::pixel_snap_state.item_depth;
  }
  PixelSnapItemShift(const PixelSnapItemShift&) = delete;
  PixelSnapItemShift& operator=(const PixelSnapItemShift&) = delete;

 private:
  SkCanvas* canvas_{};
  core::Point previous_{};
  bool entered_{};
};

// Shifts a whole scope over [begin, end) when its items share one offset.
class PixelSnapScopeShift final {
 public:
  PixelSnapScopeShift(SkCanvas& canvas, const core::EvaluatedScene& scene, std::size_t begin, std::size_t end) {
    if (!pixel_snap_active() || detail::pixel_snap_state.item_depth > 0) return;
    const auto offset = uniform_pixel_snap_offset(scene, begin, end);
    if (!offset) return;
    const auto& applied = detail::pixel_snap_state.applied;
    if (offset->x == applied.x && offset->y == applied.y) return;
    canvas_ = &canvas;
    canvas.save();
    previous_ = push_pixel_snap(canvas, *offset);
  }
  ~PixelSnapScopeShift() {
    if (!canvas_) return;
    canvas_->restore();
    pop_pixel_snap(previous_);
  }
  PixelSnapScopeShift(const PixelSnapScopeShift&) = delete;
  PixelSnapScopeShift& operator=(const PixelSnapScopeShift&) = delete;

 private:
  SkCanvas* canvas_{};
  core::Point previous_{};
};

}  // namespace vecto::renderer
