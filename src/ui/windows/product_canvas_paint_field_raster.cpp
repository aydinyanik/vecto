// Paint Brush strokes on a Paint Field (docs/features/fields-effectors.md): the
// stroke paints a raster of the Field's values, and every streamed tile that
// changed is written back into the Field's grid, so the overlay follows live.
#include "product_canvas.hpp"

#include "vecto/core/editor_services.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {

core::PaintTileMap ProductCanvas::paint_field_raster_source(const core::FieldIntent& field, std::int32_t level,
                                                           const core::AffineTransform& inverse_world) const {
  // The stroke can only reach what is on screen, within a brush radius: the
  // view's corners in raster pixels, widened by the brush and one tile.
  const auto projection = current_projection();
  const double cell = core::paint_field_cell_size(level);
  double x0 = std::numeric_limits<double>::max(), y0 = x0, x1 = -x0, y1 = -x0;
  for (const auto& corner : {QPointF(0, 0), QPointF(width(), 0), QPointF(width(), height()), QPointF(0, height())}) {
    const auto local = core::transform_point(inverse_world, projection.view_to_world({corner.x(), corner.y()}));
    x0 = std::min(x0, local.x / cell); y0 = std::min(y0, local.y / cell);
    x1 = std::max(x1, local.x / cell); y1 = std::max(y1, local.y / cell);
  }
  const double margin = 2 * paint_field_brush().radius * projection.scale + core::kPaintTileSize;
  core::PixelRect rect;
  try {
    rect = core::pixel_rect({x0 - margin, y0 - margin, x1 - x0 + 2 * margin, y1 - y0 + 2 * margin});
    return core::paint_field_raster_tiles(field.paint_grid, level, rect);
  } catch (const std::exception&) {
    return {};
  }
}

core::ActionResult ProductCanvas::stream_paint_field_raster(core::PaintTileMap tiles) {
  auto& gesture = *paint_field_gesture_;
  bool complete = true;
  const auto write = [&](const core::PaintTileKey& key) {
    complete = core::write_paint_field_raster(gesture.field_grid, gesture.field_level, gesture.field_before, tiles, key,
                                              gesture.field_written) && complete;
  };
  // Only tiles that changed since the last stream are written back.
  for (const auto& [key, tile] : tiles) {
    const auto previous = gesture.field_streamed.find(key);
    if (previous == gesture.field_streamed.end() || previous->second != tile) write(key);
  }
  for (const auto& [key, tile] : gesture.field_streamed)
    if (!tiles.contains(key)) write(key);
  gesture.field_streamed = std::move(tiles);
  if (!complete) status_changed_(QStringLiteral("Paint Field detail budget reached; paint zoomed out or clear unused paint"));
  return editor_.fields.stream_paint_field_grid(gesture.field, gesture.field_grid);
}

core::ActionResult ProductCanvas::finish_paint_field_raster(core::PaintTileMap tiles) {
  auto result = stream_paint_field_raster(std::move(tiles));
  if (result.ok) {
    auto& gesture = *paint_field_gesture_;
    core::simplify_paint_field(gesture.field_grid, std::move(gesture.field_written));
    result = editor_.fields.stream_paint_field_grid(gesture.field, gesture.field_grid);
  }
  if (result.ok) result = editor_.session.commit_transaction();
  else (void)editor_.session.cancel_transaction();
  return result;
}

}  // namespace vecto::ui::windows
