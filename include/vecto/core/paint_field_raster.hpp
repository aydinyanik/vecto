#pragma once
// Paint Brush strokes on a Paint Field (docs/features/fields-effectors.md): the
// Field's values become a raster with one pixel per grid cell of a level, the
// Paint Brush paints it like a Paint Layer (its alpha is the value; color is
// ignored), and the changed area is written back into the adaptive grid.
#include "vecto/core/paint_field.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/pixel_selection.hpp"

#include <set>
#include <stop_token>

namespace vecto::core {

// The grid level whose cells are about one screen pixel when one local unit
// spans `pixels_per_local_unit` screen pixels. The raster's density is
// 1 / paint_field_cell_size(level), so its tiles align with grid tiles.
[[nodiscard]] std::int32_t paint_field_raster_level(double pixels_per_local_unit) noexcept;

// The Field's values over `rect` (raster pixels at `level`) as premultiplied
// white rgba16f tiles whose alpha is the value; tiles without paint are left out.
[[nodiscard]] PaintTileMap paint_field_raster_tiles(const PaintFieldGrid&, std::int32_t level, PixelRect rect,
                                                    std::stop_token = {});

// Writes into `grid` the level-`level` tiles under raster tile `changed` whose
// corner samples differ between the `before` and `after` rasters; finer tiles
// there are removed, since the raster replaces them. Adds the written keys to
// `written`. False when the grid's tile budget is reached.
bool write_paint_field_raster(PaintFieldGrid& grid, std::int32_t level, const PaintTileMap& before, const PaintTileMap& after,
                              PaintTileKey changed, std::set<PaintFieldTileKey>& written);

// Merges written tiles back into coarser ones where they reproduce them.
void simplify_paint_field(PaintFieldGrid& grid, std::set<PaintFieldTileKey> written);

}  // namespace vecto::core
