#pragma once
#include "skia_scene_draw.hpp"

#include "vecto/core/paint_layer.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkRect.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

class SkPaint;

namespace vecto::renderer::detail {
// Draws one patch of a deformer's raster warp. `paint` carries the source
// texture as a shader in the patch's rest local units.
void draw_raster_warp_patch(SkCanvas&, const core::RasterWarpPatch&, const SkPaint&, SceneDrawMetrics&);
[[nodiscard]] SkRect sk_rect(core::Rect) noexcept;

// Paint tile images drawn through a warp, in the warp's patch order (a tile may have
// several patches when a Mesh Rig Binding stacks it by depth). Each patch samples its tile's
// haloed texture, so filtering stays continuous across tile edges.
void draw_warped_tiles(SkCanvas&, const std::vector<SkCanvas::ImageSetEntry>& entries,
                       const std::vector<core::PaintTileKey>& keys, const core::RasterWarpMesh&,
                       core::PaintPixelFormat, bool stale, bool nearest, SceneDrawMetrics&);
// Per paint tile: the deformed bounds of its warp patches; empty without a warp.
using WarpTileIndex = std::unordered_map<std::uint64_t, SkRect>;
[[nodiscard]] WarpTileIndex warp_tiles(const core::RasterWarpMesh*);
[[nodiscard]] const SkRect* warp_tile(const WarpTileIndex&, core::PaintTileKey) noexcept;
// Drops entries without an image, keeping each tile's key beside it.
void compact_entries(std::vector<SkCanvas::ImageSetEntry>&, std::vector<core::PaintTileKey>&);
}  // namespace vecto::renderer::detail
