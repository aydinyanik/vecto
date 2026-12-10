#include "product_canvas.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <numbers>

namespace vecto::ui::windows {
bool ProductCanvas::pixel_move_active() const {
  if (pixel_selection_tool_active_ || fill_tool_active_ || node_tool_active_ || corner_tool_active_ || pen_tool_active_ || pencil_tool_active_ ||
      gradient_tool_active_ || stroke_width_tool_active_ || shape_builder_tool_active_ || text_tool_active_ || artistic_text_tool_active_ ||
      blend_tool_active_ || knife_tool_active_ || blob_brush_tool_active_ || point_cloud_tool_active_ || paint_field_tool_active_ || primitive_tool_kind_) return false;
  const auto target=editor_.paint_layers.pixel_selection_target();
  return target && editor_.paint_layers.pixel_selection_for(*target);
}

void ProductCanvas::begin_pixel_transform(bool pixels, bool duplicate) {
  finish_pixel_edit(false);
  if (!pixel_selection_tool_active_ && !pixel_move_active()) activate_pixel_selection_tool();
  if (!prepare_pixel_edit()) return;
  if (const auto* layer = pixels ? editor_.session.document().raster.find_paint_layer(pixel_edit_->source.id) : nullptr;
      layer && layer->indexed) {
    finish_pixel_edit(false);
    status_changed_(QStringLiteral("Indexed Color pixels cannot be transformed; Flatten Indexed Color first"));
    return;
  }
  if (pixels && editor_.session.document().paint_alpha_protected(pixel_edit_->source.id)) {
    finish_pixel_edit(false);
    status_changed_(QStringLiteral("Protect Alpha is on: moving pixels would change this layer's transparency. Press / to turn it off"));
    return;
  }
  if (pixel_edit_->original.empty()) {
    finish_pixel_edit(false); status_changed_(QStringLiteral("Select pixels first")); return;
  }
  const auto result = editor_.session.begin_transaction(pixels ? (duplicate ? "Duplicate Selected Pixels" : "Transform Selected Pixels") : "Transform Selection Boundary");
  if (!result.ok) { finish_pixel_edit(false); failed_(QString::fromStdString(result.message)); return; }
  pixel_edit_->transform = true;
  pixel_edit_->pixels = pixels;
  pixel_edit_->duplicate = duplicate;
  if (auto& edit = *pixel_edit_; pixels && pixel_float_ && pixel_float_->source.id == edit.source.id &&
      pixel_float_->document_session == edit.document_session && pixel_float_->frame == edit.frame &&
      core::same_paint_tiles(pixel_float_->tiles, edit.source.tiles) && pixel_float_->mask == edit.original) {
    // Duplicating stamps the floating pixels where they are and floats a new copy.
    if (duplicate) edit.base = edit.source.tiles;
    else { edit.duplicate = pixel_float_->duplicate; edit.base = pixel_float_->base; }
    edit.source = pixel_float_->source;
    edit.original = pixel_float_->original;
    edit.matrix = pixel_float_->matrix;
  } else pixel_float_.reset();
  pixel_edit_->start_matrix = pixel_edit_->matrix;
  if (pixels) {
    // Lift once; dragging then only moves the floating pixels' matrix.
    pixel_job_.request([source = pixel_edit_->source, mask = pixel_edit_->original, base = pixel_edit_->base,
                        duplicate = pixel_edit_->duplicate](std::stop_token stop) {
      application::PixelSelectionResult result{mask, {}, {}, core::lift_selected_pixels(source, mask, stop)};
      // A continued duplicate's base is its pre-duplicate tiles, not the committed copy.
      result.tiles = base ? *base : duplicate ? source.tiles : core::erase_selected_pixels(source, mask, stop);
      return result;
    });
  }
  status_changed_(QStringLiteral("Drag inside to move, handles to scale, top circle to rotate. Shift constrains; Alt scales around center. Enter applies; Escape cancels."));
  update_overlays(); changed_();
}

void ProductCanvas::request_pixel_transform() {
  if (!pixel_edit_) return;
  const auto* layer = editor_.session.document().raster.find_paint_layer(pixel_edit_->source.id);
  if (!layer) return;
  const auto edit = *pixel_edit_;
  const auto resampling = pixel_options_.resampling;
  const auto& m = edit.matrix;
  // Whole-pixel moves resample nothing: the mask and outline are offset and
  // the selected pixels copied exactly.
  const bool whole = m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1 && m.tx == std::round(m.tx) &&
                     m.ty == std::round(m.ty) && std::abs(m.tx) < 1e8 && std::abs(m.ty) < 1e8;
  // Pixels land on the tiles the lift left: the hole, the source when
  // duplicating, or a stamp's base.
  pixel_job_.request([edit, base = layer->tiles, resampling, whole](std::stop_token stop) {
    const int dx = whole ? int(edit.matrix.tx) : 0, dy = whole ? int(edit.matrix.ty) : 0;
    auto mask = whole ? edit.original.translated(dx, dy)
                      : core::transform_pixel_mask(edit.original, edit.matrix, resampling == core::PaintResampling::nearest, stop);
    std::optional<core::PaintTileMap> tiles;
    if (edit.pixels && whole) tiles = core::move_selected_pixels(base, edit.source, edit.original, dx, dy, stop);
    else if (edit.pixels) tiles = core::composite_selected_pixels(edit.source, edit.original, edit.matrix, resampling, base, stop);
    return application::PixelSelectionResult{std::move(mask), std::move(tiles), {}, {}};
  });
}

void ProductCanvas::preview_pixel_transform() {
  if (!pixel_edit_ || !pixel_edit_->floating) return;  // the selection overlay follows the matrix itself
  const auto& edit = *pixel_edit_;
  const auto action = editor_.paint_layers.stream_floating_pixels(edit.source.id, std::nullopt,
      std::make_shared<const core::PaintFloatingPixels>(core::PaintFloatingPixels{*edit.floating, edit.matrix}));
  if (!action.ok) { finish_pixel_edit(false); failed_(QString::fromStdString(action.message)); }
}

std::array<core::Point, 9> ProductCanvas::pixel_transform_handles() const {
  core::PixelRect r;
  core::AffineTransform matrix;
  if (pixel_edit_) { r=pixel_edit_->original.bounds(); matrix=core::compose(pixel_edit_->to_world,pixel_edit_->matrix); }
  else {
    const auto target=editor_.paint_layers.pixel_selection_target();
    const auto* mask=target ? editor_.paint_layers.pixel_selection_for(*target) : nullptr;
    const auto* layer=target ? editor_.session.document().raster.find_paint_layer(*target) : nullptr;
    const auto world=target ? editor_.session.displayed_document().world_matrix(*target) : std::nullopt;
    if (!mask || !layer || !world) return {};
    r=mask->bounds(); matrix=core::compose(*world,{1/layer->density,0,0,1/layer->density,0,0});
  }
  const double x = r.x, y = r.y, w = r.width, h = r.height;
  std::array<core::Point, 9> points{{{x,y}, {x+w/2,y}, {x+w,y}, {x+w,y+h/2}, {x+w,y+h}, {x+w/2,y+h}, {x,y+h}, {x,y+h/2}, {x+w/2,y}}};
  for (auto& point : points) point = core::transform_point(matrix, point);
  const auto projection = current_projection();
  const auto top = projection.world_to_view(points[1]);
  const auto bottom = projection.world_to_view(points[5]);
  const double length = std::max(1.0, std::hypot(top.x-bottom.x, top.y-bottom.y));
  points[8] = projection.view_to_world({top.x + 28*(top.x-bottom.x)/length, top.y + 28*(top.y-bottom.y)/length});
  return points;
}

void ProductCanvas::move_pixel_transform(core::Point pointer, Qt::KeyboardModifiers mods) {
  if (!pixel_edit_) return;
  auto& edit = *pixel_edit_;
  const auto r = edit.original.bounds();
  const core::Point center{r.x + r.width*.5, r.y + r.height*.5};
  auto matrix = edit.press_matrix;
  if (edit.handle < 0) {
    double dx = pointer.x - edit.press.x, dy = pointer.y - edit.press.y;
    if (mods.testFlag(Qt::ShiftModifier)) { if (std::abs(dx) > std::abs(dy)) dy = 0; else dx = 0; }
    matrix.tx += std::round(dx); matrix.ty += std::round(dy);
  } else if (edit.handle == 8) {
    const auto pivot = core::transform_point(edit.press_matrix, center);
    auto angle = std::atan2(pointer.y-pivot.y, pointer.x-pivot.x) - std::atan2(edit.press.y-pivot.y, edit.press.x-pivot.x);
    if (mods.testFlag(Qt::ShiftModifier)) angle = std::round(angle / (std::numbers::pi/12)) * (std::numbers::pi/12);
    const auto c = std::cos(angle), s = std::sin(angle);
    matrix = core::compose({c,s,-s,c,pivot.x-c*pivot.x+s*pivot.y,pivot.y-s*pivot.x-c*pivot.y}, matrix);
  } else {
    const auto inv = core::inverse(edit.press_matrix);
    if (!inv) return;
    const auto current = core::transform_point(*inv, pointer);
    const auto start = core::transform_point(*inv, edit.press);
    constexpr std::array<core::Point, 8> directions{{{-1,-1},{0,-1},{1,-1},{1,0},{1,1},{0,1},{-1,1},{-1,0}}};
    const auto direction = directions[static_cast<std::size_t>(edit.handle)];
    const auto pivot = mods.testFlag(Qt::AltModifier) ? center : core::Point{center.x-direction.x*r.width*.5, center.y-direction.y*r.height*.5};
    double sx = direction.x && std::abs(start.x-pivot.x) > .001 ? (current.x-pivot.x)/(start.x-pivot.x) : 1;
    double sy = direction.y && std::abs(start.y-pivot.y) > .001 ? (current.y-pivot.y)/(start.y-pivot.y) : 1;
    if (mods.testFlag(Qt::ShiftModifier)) {
      const auto scale = !direction.x ? sy : !direction.y ? sx : std::abs(sx-1) > std::abs(sy-1) ? sx : sy;
      sx = sy = scale;
    }
    if (std::abs(sx) < .001) sx = std::copysign(.001, sx);
    if (std::abs(sy) < .001) sy = std::copysign(.001, sy);
    matrix = core::compose(matrix, {sx,0,0,sy,pivot.x*(1-sx),pivot.y*(1-sy)});
  }
  if (matrix == edit.matrix) return;
  edit.matrix = matrix;
  edit.preview_pending = true;
}
} // namespace vecto::ui::windows
