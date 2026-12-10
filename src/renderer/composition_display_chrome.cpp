#include "composition_display_chrome.hpp"
#include "skia_scene_draw_internal.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

namespace vecto::renderer {

void draw_display_chrome(SkCanvas& canvas, const core::EvaluatedScene& scene,
                         const core::CanvasCamera& camera, const CanvasOverlay* overlay,
                         double logical_width, double logical_height, double device_scale,
                         application::PhysicalSize pixels) {
  if (overlay && overlay->preview) return;
  const double scale = device_scale > 0 ? device_scale : 1.0;
  const double width = logical_width > 0 ? logical_width : pixels.width / scale;
  const double height = logical_height > 0 ? logical_height : pixels.height / scale;
  const auto projection = core::make_canvas_projection(
      scene.artboard_bounds, width, height, scale, camera);
  auto boards = scene.artboards;
  if (boards.empty()) {
    core::EvaluatedArtboard board;
    board.width = scene.artboard_width; board.height = scene.artboard_height;
    board.transform = scene.artboard_transform;
    boards.push_back(board);
  }
  canvas.save();
  canvas.translate(static_cast<float>(projection.offset.x * scale),
                   static_cast<float>(projection.offset.y * scale));
  const float zoom = static_cast<float>(projection.scale * scale);
  canvas.scale(zoom, zoom);
  canvas.save();
  // Restore display-referred chrome outside the union of transformed boards.
  // Sequential difference clips also handle reflected and overlapping boards.
  for (const auto& board : boards) {
    const auto matrix = core::affine_from(board.transform);
    SkPathBuilder outline;
    // View > Show Tile Repeats draws a seamless board's tiles around it.
    const bool ghosts = overlay && overlay->show_tile_repeats;
    const double reach_x = ghosts && core::artboard_repeats_horizontally(board.seamless) ? board.width : 0.0;
    const double reach_y = ghosts && core::artboard_repeats_vertically(board.seamless) ? board.height : 0.0;
    const double left = -reach_x, top = -reach_y;
    const double right = board.width + reach_x, bottom = board.height + reach_y;
    const core::Point corners[] = {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
    for (int i = 0; i < 4; ++i) {
      const auto p = core::transform_point(matrix, corners[i]);
      if (i == 0) outline.moveTo(static_cast<float>(p.x), static_cast<float>(p.y));
      else outline.lineTo(static_cast<float>(p.x), static_cast<float>(p.y));
    }
    outline.close();
    canvas.clipPath(outline.detach(), SkClipOp::kDifference, false);
  }
  const auto background = overlay ? overlay->background_palette.workspace[
      overlay->light_workspace_background ? 1 : 0] : kCanvasBackground;
  canvas.drawColor(SkColorSetARGB(255, core::sdr_byte(background.red),
                            core::sdr_byte(background.green),
                           core::sdr_byte(background.blue)), SkBlendMode::kSrc);
  if (overlay) detail::draw_background_grid(
      canvas, projection, width, height, overlay->snap_preferences,
      overlay->background_palette.grid[overlay->light_workspace_background ? 1 : 0]);
  canvas.restore();
  for (const auto& board : boards) {
    if (!board.active) continue;
    canvas.save();
    canvas.translate(static_cast<float>(board.transform.position.x),
                     static_cast<float>(board.transform.position.y));
    canvas.rotate(static_cast<float>(board.transform.rotation));
    canvas.scale(static_cast<float>(board.transform.scale.x), static_cast<float>(board.transform.scale.y));
    canvas.translate(static_cast<float>(-board.transform.origin.x), static_cast<float>(-board.transform.origin.y));
    const auto rect = SkRect::MakeWH(static_cast<float>(board.width), static_cast<float>(board.height));
    canvas.clipRect(rect);
    SkPaint paint; paint.setAntiAlias(true); paint.setColor(SkColorSetARGB(255,232,139,58));
    paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(static_cast<float>(2.0 / projection.scale));
    if (!overlay || !overlay->hide_artboard_bounds) canvas.drawRect(rect, paint);
    paint.setStyle(SkPaint::kFill_Style);
    SkFont font(nullptr, static_cast<float>(16.0 / projection.scale));
    canvas.drawString("ACTIVE", static_cast<float>(8.0 / projection.scale),
                      static_cast<float>(22.0 / projection.scale), font, paint);
    canvas.restore();
  }
  canvas.restore();
}

}  // namespace vecto::renderer
