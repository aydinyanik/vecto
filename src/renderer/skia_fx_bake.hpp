#pragma once
#include "vecto/core/evaluator.hpp"
#include "include/core/SkRefCnt.h"
#include <memory>
#include <optional>
#include <stop_token>

class SkSurface;
class GrDirectContext;

namespace vecto::renderer { struct SceneDrawMetrics; }
namespace vecto::renderer::detail {
// The FX Baker stage: replaces the stack's current raster (`bounds` at `raster_scale`)
// with the stored frame. The frame uploads once per displayed frame, mipmapped so
// zoomed-out views sample it cleanly. False when its pixels are gone.
[[nodiscard]] bool draw_fx_bake_stage(SkSurface& current, const core::FxBakeHandle&, core::Rect bounds,
                                      double raster_scale, SceneDrawMetrics&);
}  // namespace vecto::renderer::detail

namespace vecto::renderer {
// Background bake path, on its own GPU context and render caches. Thread-affine:
// construct, capture and destroy on one bake thread.
class FxBakeRenderer final {
 public:
  FxBakeRenderer();
  ~FxBakeRenderer();
  FxBakeRenderer(const FxBakeRenderer&) = delete;
  FxBakeRenderer& operator=(const FxBakeRenderer&) = delete;
  // Renders `item`'s stack above `baker` in owner space at `scale` pixels per unit
  // and reads it back. The item comes from a Final evaluation of the frame; the
  // owner's output masks, applied after the whole stack, are left out. Nullopt when
  // the Baker is not a root entry, the raster is empty or oversized, or the GPU fails.
  [[nodiscard]] std::optional<core::FxBakedFrame> capture(const core::DrawItem& item, const core::Uuid& baker,
                                                         double scale, std::stop_token = {});
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
// Pixels per owner unit of the source: an image or video's own pixels, else `fallback`.
[[nodiscard]] double fx_bake_source_scale(const core::DrawItem&, double fallback) noexcept;
}  // namespace vecto::renderer
