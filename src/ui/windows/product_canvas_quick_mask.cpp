#include "product_canvas.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"

namespace vecto::ui::windows {
void ProductCanvas::set_quick_mask(bool enabled) {
  if (enabled && !editor_.paint_layers.pixel_selection_target()) {
    status_changed_(QStringLiteral("Quick Mask: select one unlocked, visible Paint Layer first"));
    enabled = false;
  }
  if (paint_field_gesture_ && paint_field_gesture_->quick_mask) cancel_paint_field_stroke();
  if (quick_mask_ != enabled) {
    quick_mask_ = enabled;
    quick_mask_tiles_.reset();
    quick_mask_source_ = {};
    status_changed_(enabled ? QStringLiteral("Quick Mask: paint white to select, black to deselect · Ctrl paints the opposite · Q leaves")
                            : QStringLiteral("Quick Mask off"));
  }
  update_overlays(); changed_();
}

bool ProductCanvas::quick_mask_painting() const {
  return quick_mask_ && editor_.paint_layers.pixel_selection_target().has_value();
}

const core::PaintTileMap& ProductCanvas::quick_mask_tiles(const core::Uuid& layer) {
  const auto* mask = editor_.paint_layers.pixel_selection_for(layer);
  const auto current = mask ? *mask : core::PixelMask{};
  if (!quick_mask_tiles_ || quick_mask_layer_ != layer || quick_mask_source_.identity() != current.identity()) {
    quick_mask_tiles_ = std::make_shared<const core::PaintTileMap>(core::pixel_mask_tiles(current));
    quick_mask_layer_ = layer;
    quick_mask_source_ = current;
  }
  return *quick_mask_tiles_;
}

core::ActionResult ProductCanvas::stream_stroke_tiles(const core::Uuid& layer, core::PaintTileMap tiles, bool quick_mask) {
  if (paint_field_gesture_ && paint_field_gesture_->field_raster && layer == paint_field_gesture_->field)
    return stream_paint_field_raster(std::move(tiles));
  if (!quick_mask) return editor_.paint_layers.stream_paint_layer_tiles(layer, std::move(tiles));
  quick_mask_tiles_ = std::make_shared<const core::PaintTileMap>(std::move(tiles));
  return {true, {}};
}

// One stroke, one undo step: the painted tiles become the layer's selection.
core::ActionResult ProductCanvas::commit_quick_mask(const core::Uuid& layer, core::PaintTileMap tiles) {
  core::PixelMask mask;
  try { mask = core::tiles_pixel_mask(tiles); }
  catch (const std::exception& error) { quick_mask_tiles_.reset(); return {false, error.what()}; }
  const auto result = editor_.paint_layers.set_pixel_selection(layer, mask, "Quick Mask Paint");
  if (!result.ok) { quick_mask_tiles_.reset(); return result; }
  quick_mask_tiles_ = std::make_shared<const core::PaintTileMap>(std::move(tiles));
  quick_mask_layer_ = layer;
  if (const auto* selected = editor_.paint_layers.pixel_selection_for(layer)) quick_mask_source_ = *selected;
  else quick_mask_source_ = {};
  return result;
}
}  // namespace vecto::ui::windows
