#pragma once

#include "skia_render_caches.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "include/core/SkSurfaceProps.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace vecto::renderer::detail {

// Fixed call sites that each keep their last disposable offscreen surface per cache owner.
// Only sites that release every snapshot of the surface before returning may use
// one: a retained snapshot forces Skia's copy-on-write, which stays correct but
// then saves nothing. Sites whose snapshots are returned or cached must not.
enum class ScratchSurfaceSite : std::size_t {
  video_encoded,
  motion_blur_layers,
  motion_blur_snapshot,
  dither_error_first,
  dither_error_last = dither_error_first + 4,
  count
};

struct ScratchSurfaceEntry final {
  sk_sp<SkSurface> surface;
  std::uintptr_t backend{};
  SkImageInfo info;
  SkSurfaceProps props;
};

using ScratchSurfaceEntries = std::array<ScratchSurfaceEntry, static_cast<std::size_t>(ScratchSurfaceSite::count)>;
[[nodiscard]] inline ScratchSurfaceEntries& scratch_surface_entries() {
  return render_caches().get<ScratchSurfaceEntries>();
}

// Releases retained surfaces (and their recording-context references) with the
// other output draw caches.
inline void clear_scratch_surfaces() noexcept {
  for (auto& entry : scratch_surface_entries()) entry = {};
}

// Equivalent to target.makeSurface(info): a reused surface is returned cleared
// to transparent with a reset matrix. Only raster canvases and GPU recording
// contexts are reused (like ReusableSurfacePool); anything else allocates.
[[nodiscard]] inline sk_sp<SkSurface> scratch_surface(SkCanvas& target, const SkImageInfo& info,
                                                     ScratchSurfaceSite site,
                                                     std::size_t offset = 0) {
  // Bounded: at most one working-precision 1080p frame retained per site.
  constexpr std::size_t kMaximumRetainedBytes = 16U * 1024U * 1024U;
  SkPixmap pixels;
  std::uintptr_t backend{};
  if (!target.peekPixels(&pixels)) {
    auto* context = target.recordingContext();
    if (!context) return target.makeSurface(info);
    backend = reinterpret_cast<std::uintptr_t>(context);
  }
  const auto props = target.getBaseProps(); // what makeSurface() inherits
  auto& entry = scratch_surface_entries()[static_cast<std::size_t>(site) + offset];
  if (entry.surface && entry.backend == backend && entry.info == info && entry.props == props) {
    auto* canvas = entry.surface->getCanvas();
    canvas->restoreToCount(1);
    canvas->resetMatrix();
    canvas->clear(SK_ColorTRANSPARENT);
    return entry.surface;
  }
  auto surface = target.makeSurface(info);
  if (surface && info.computeMinByteSize() <= kMaximumRetainedBytes)
    entry = {surface, backend, info, props};
  else
    entry = {};
  return surface;
}

}  // namespace vecto::renderer::detail
