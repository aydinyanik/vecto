#pragma once

#include "skia_working_color.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <vector>

namespace vecto::renderer::detail {
// An effect raster or stage surface: the parent's properties without Dynamic MSAA.
// FX rasters are sized by the effect's bounds, which change every frame for a
// growing Ink Bleed trail, so each frame needed new 4x MSAA colour and stencil
// attachments (about 4x the surface, ~330 MB at 4K): gigabytes per frame and GPU
// out-of-memory failures. Vector drawing into the source raster uses coverage
// antialiasing instead; edges may differ slightly from the canvas (owner-accepted).
[[nodiscard]] inline sk_sp<SkSurface> effect_surface(SkCanvas& parent, const SkImageInfo& info) {
  const auto base = parent.getBaseProps();
  const SkSurfaceProps props(base.flags() & ~SkSurfaceProps::kDynamicMSAA_Flag, base.pixelGeometry(),
                             base.textContrast(), base.textGamma());
  return parent.makeSurface(info, &props);
}
// Stage outputs of one effect raster. A stage's replaced output becomes a later stage's
// target instead of a new allocation: Ganesh keeps every surface of a frame instantiated
// until its work is flushed, so 64 repeated passes otherwise held hundreds of full-size
// surfaces at once (8.7 GB) and the GPU ran out of memory. Reuse is safe once a stage has
// finished reading its input; a snapshot still alive elsewhere would be copied on write.
// Surfaces whose snapshot outlives a stage (a repeat loop's and its pass's input) are held
// back until released: handing a pass its own input copied a full-size texture per pass.
class StageSurfaces final {
public:
  // `allocations` counts the surfaces actually allocated.
  StageSurfaces(SkCanvas& target, std::uint64_t& allocations) noexcept : target_(target), allocations_(allocations) {}
  [[nodiscard]] sk_sp<SkSurface> acquire(int width, int height) {
    std::erase_if(spare_, [&](const auto& surface) { return surface->width() != width || surface->height() != height; });
    const auto free = std::ranges::find_if(spare_, [&](const auto& surface) {
      return std::ranges::find(held_, surface.get()) == held_.end();
    });
    if (free != spare_.end()) {
      auto surface = std::move(*free);
      spare_.erase(free);
      return surface;
    }
    auto surface = effect_surface(target_, working_surface_info(width, height));
    if (surface) ++allocations_;
    return surface;
  }
  // Holds `surface` back from reuse while the returned guard lives (holds nest).
  class Hold final {
  public:
    Hold(StageSurfaces& owner, const sk_sp<SkSurface>& surface) : owner_(owner) { owner_.held_.push_back(surface.get()); }
    ~Hold() { owner_.held_.pop_back(); }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;
  private:
    StageSurfaces& owner_;
  };
  [[nodiscard]] Hold hold(const sk_sp<SkSurface>& surface) { return {*this, surface}; }
  // `current` becomes `next`; the replaced surface is kept for reuse.
  void replace(sk_sp<SkSurface>& current, sk_sp<SkSurface> next) {
    if (current && spare_.size() < kMaximumSpare) spare_.push_back(std::move(current));
    current = std::move(next);
  }

private:
  static constexpr std::size_t kMaximumSpare = 4;
  SkCanvas& target_;
  std::uint64_t& allocations_;
  std::deque<sk_sp<SkSurface>> spare_;
  std::vector<const SkSurface*> held_;
};
} // namespace vecto::renderer::detail
