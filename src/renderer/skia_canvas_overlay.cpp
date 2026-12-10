#include "vecto/core/particle_output.hpp"
#include "skia_working_color.hpp"
#include "skia_catcher_outlines.hpp"
#include "skia_rig_mesh_overlay.hpp"
#include "skia_clone_stamp_overlay.hpp"
#include "skia_rig_weight_overlay.hpp"
#include "skia_scratch_surface.hpp"
#include "skia_video_retime.hpp"
#include "skia_histogram.hpp"
#include "skia_scene_draw.hpp"
#include "skia_tracking_overlay.hpp"
#include "skia_pixel_selection_coverage.hpp"
#include "skia_scope_draw.hpp"
#include "skia_layer_3d_draw.hpp"
#include "scene_damage_planner.hpp"
#include "retained_scope_identities.hpp"
#include "../evaluation/field_heat_map.hpp"
#include "vecto/core/work_pool.hpp"
#include "render_stage_timings.hpp"
#include "motion_line_reduction.hpp"
#include "skia_motion_line_cache.hpp"
#include "skia_parameter_handle.hpp"
#include "include/utils/SkParsePath.h"
#include "skia_scene_draw_internal.hpp"
#include "skia_depth_of_field.hpp"
#include "skia_blend_mode.hpp"
#include "skia_item_clip.hpp"
#include "skia_appearance_layer.hpp"
#include "skia_adapter_conversions.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "skia_shape_clip.hpp"
#include "include/core/SkRect.h"
#include "include/core/SkShader.h"
#include "include/core/SkVertices.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkDashPathEffect.h"
#include <algorithm>
#include <array>
#include <list>
#include <chrono>
#include <cmath>
#include <map>
#include <numbers>
#include <span>
#include <unordered_map>
#include <tuple>
#include <unordered_set>
#include <vector>
#include "skia_canvas_overlay.hpp"
#include "skia_audio_waveform_overlay.hpp"
namespace vecto::renderer {
namespace {
// Flow inspection for every retimed video item, mapped image pixels -> device.
void draw_video_flow_debug(SkCanvas& canvas, std::uint8_t mode, const core::EvaluatedScene& scene,
                           const core::CanvasProjection& projection) {
  SceneDrawMetrics metrics;
  for (const auto& item : scene.items) {
    if (!item.video_retime || !item.image_pixels) continue;
    const auto& r = item.local_bounds;
    std::array<SkPoint, 4> device{};
    const std::array<core::Point, 4> corners{{{r.x, r.y}, {r.x + r.width, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
      const auto point = projection.world_to_physical(core::transform_point(item.world_matrix, corners[i]));
      device[i] = SkPoint::Make(float(point.x), float(point.y));
    }
    const float w = float(item.image_pixels->width), h = float(item.image_pixels->height);
    const std::array<SkPoint, 4> source{{{0, 0}, {w, 0}, {w, h}, {0, h}}};
    SkMatrix mapping;
    if (mapping.setPolyToPoly(source, device))
      (void)detail::draw_retime_flow_debug(canvas, item, mode, mapping, metrics);
  }
}
// Null rig shapes: authored colors at a constant screen width; a selected shape
// gets the selection orange underneath.
void draw_null_shapes(SkCanvas& canvas, const CanvasOverlay& overlay, const core::CanvasProjection& projection,
                      double device_scale) {
  SkPaint stroke;
  stroke.setAntiAlias(true);
  stroke.setStyle(SkPaint::kStroke_Style);
  stroke.setStrokeJoin(SkPaint::kRound_Join);
  stroke.setStrokeCap(SkPaint::kRound_Cap);
  SkPaint fill;
  fill.setAntiAlias(true);
  for (const auto& shape : overlay.null_shapes) {
    const float width = static_cast<float>(shape.line_width * device_scale);
    for (const auto& contour : shape.contours) {
      if (contour.points.size() < 2) continue;
      SkPathBuilder builder;
      for (std::size_t index = 0; index < contour.points.size(); ++index) {
        const auto p = projection.world_to_physical(contour.points[index]);
        if (index == 0) builder.moveTo(float(p.x), float(p.y));
        else builder.lineTo(float(p.x), float(p.y));
      }
      if (contour.closed) builder.close();
      const auto path = builder.detach();
      if (contour.filled) {
        // Fill shows the shape at a quarter of its alpha; solid parts are opaque.
        const auto alpha = SkColorGetA(shape.color);
        fill.setColor(SkColorSetA(shape.color, contour.solid ? alpha : alpha / 4));
        canvas.drawPath(path, fill);
      }
      if (shape.selected) {
        stroke.setColor(SkColorSetARGB(255, 212, 134, 67));
        stroke.setStrokeWidth(width + static_cast<float>(3.0 * device_scale));
        canvas.drawPath(path, stroke);
      }
      stroke.setColor(shape.color);
      stroke.setStrokeWidth(width);
      canvas.drawPath(path, stroke);
    }
  }
}
// Screen-space 3D view chrome: the transform gizmo, the orientation axes and the view buttons.
void draw_spatial_viewport_chrome(SkCanvas& canvas, const CanvasOverlay& overlay, double device_scale) {
#include "skia_spatial_viewport_overlay.inc"
}
} // namespace
void draw_canvas_overlay(SkCanvas& canvas, const CanvasOverlay& overlay,
                         const core::EvaluatedScene& scene,
                         std::uint32_t pixel_width, std::uint32_t pixel_height,
                         core::CanvasCamera camera, double logical_width,
                         double logical_height, double device_scale, RenderStageTimings* timings,
                         MotionLineCache* motion_line_cache, bool* refine_pending) {
  if (overlay.preview || scene.artboard_bounds.empty()) return;
  if (!overlay.show_overlays) {
    // A view without editing overlays (the 3D Preview) still draws its axis-free view buttons.
    if (overlay.view_orientation && !overlay.view_orientation->show_axes)
      draw_spatial_viewport_chrome(canvas, overlay, device_scale);
    return;
  }
  std::optional<core::CmykConversionScope> cmyk_scope;
  if (scene.cmyk_converter || scene.ink_table) cmyk_scope.emplace(scene.cmyk_converter, scene.ink_table);
  std::optional<core::BlendModeSpaceScope> blend_space_scope;
  if (scene.blend_mode_space) blend_space_scope.emplace(*scene.blend_mode_space);
  if (logical_width <= 0.0) logical_width = static_cast<double>(pixel_width) / device_scale;
  if (logical_height <= 0.0) logical_height = static_cast<double>(pixel_height) / device_scale;
  const auto projection = core::make_canvas_projection(
      scene.artboard_bounds, logical_width, logical_height, device_scale, camera);
  if (motion_line_cache) motion_line_cache->begin_frame(projection);
  std::array<SkPoint, 4> quad{};
  for (std::size_t index = 0; index < quad.size(); ++index) {
    const auto point = projection.world_to_physical(overlay.world_quad[index]);
    quad[index] = SkPoint::Make(static_cast<float>(point.x), static_cast<float>(point.y));
  }
  const auto midpoint = [](SkPoint first, SkPoint second) {
    return SkPoint::Make((first.x() + second.x()) * 0.5F,
                         (first.y() + second.y()) * 0.5F);
  };
  const SkPoint top = midpoint(quad[0], quad[1]);
  const SkPoint right = midpoint(quad[1], quad[2]);
  const SkPoint bottom = midpoint(quad[2], quad[3]);
  const SkPoint left = midpoint(quad[3], quad[0]);
  const SkPoint center = midpoint(quad[0], quad[2]);
  float outward_x = top.x() - center.x();
  float outward_y = top.y() - center.y();
  const float outward_length = std::hypot(outward_x, outward_y);
  if (outward_length > 1.0e-6F) {
    outward_x /= outward_length;
    outward_y /= outward_length;
  } else {
    outward_x = 0.0F;
    outward_y = -1.0F;
  }
  // Overlay geometry is in physical pixels of the (unrotated) working view. A
  // rotated view's presenter has already concatenated the display turn; keep it.
  const SkMatrix working_to_device = canvas.getTotalMatrix();
  canvas.save();
  canvas.setMatrix(working_to_device);
  draw_tracking_overlay(canvas, overlay.tracking, projection, overlay.background_palette, device_scale);
  draw_audio_waveforms(canvas, overlay.audio_waveforms, projection, overlay.background_palette, device_scale);
  if (overlay.field_heat_map) {
    const bool refining = overlay.field_heat_map->draw(canvas, projection, overlay.field_heat_map_color);
    if (refine_pending) *refine_pending = refining;
  }
  draw_pixel_selection_coverage(canvas, projection, overlay);
  if (overlay.vignette) draw_vignette_overlay(canvas, *overlay.vignette, projection, overlay.background_palette, device_scale);
  if (overlay.video_flow_debug) draw_video_flow_debug(canvas, overlay.video_flow_debug, scene, projection);
  if (!overlay.show_marquee && !overlay.show_shape_builder) {
    SkPaint paint;
    paint.setAntiAlias(true);
#include "skia_layout_overlay_draw.inc"
  }
  SkPaint paint;
  paint.setAntiAlias(true);
  detail::draw_pointer_grid(canvas, projection, overlay, pixel_width, pixel_height, device_scale);
#include "skia_artboard_print_guides.inc"
#include "skia_perspective_overlay.inc"
  {
    SkPaint match;
    match.setAntiAlias(true);
    match.setStrokeWidth(static_cast<float>(device_scale));
    for (const auto& line : overlay.tween_match_lines) {
      const auto a = projection.world_to_physical(line.first), b = projection.world_to_physical(line.second);
      match.setColor4f(sk_color(line.color));
      canvas.drawLine(static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(b.x), static_cast<float>(b.y), match);
    }
  }
  draw_catcher_outlines(canvas, projection, overlay, device_scale);
  draw_camera_gizmos(canvas, projection, overlay, device_scale);
  draw_selected_splat_points(canvas, projection, overlay, device_scale);
  detail::draw_snapping_feedback(canvas, projection, overlay, pixel_width, pixel_height, device_scale);
  draw_null_shapes(canvas, overlay, projection, device_scale);
#include "skia_physics_overlay.inc"
#include "skia_rig_overlay.inc"
  draw_rig_mesh_overlay(canvas, projection, overlay, device_scale);
#include "skia_command_search_overlay.inc"
#include "skia_pixel_selection_overlay.inc"
  draw_clone_stamp_overlay(canvas, projection, overlay, device_scale);
#include "skia_point_cloud_overlay.inc"
#include "skia_parent_markers.inc"
#include "skia_motion_paths.inc"
#include "skia_recording_path.inc"
  draw_spatial_viewport_chrome(canvas, overlay, device_scale);
  if (overlay.show_shape_builder) {
    draw_shape_builder_overlay(canvas, projection, overlay);
    canvas.restore();
    return;
  }
  if (overlay.show_marquee) {
    SkPathBuilder fill;
    fill.moveTo(quad[0]);
    for (std::size_t index = 1; index < quad.size(); ++index) fill.lineTo(quad[index]);
    fill.close();
    paint.setStyle(SkPaint::kFill_Style);
    // Match the translucent orange selection paint used by the in-place text editor.
    paint.setColor(SkColorSetARGB(105, 240, 167, 102));
    canvas.drawPath(fill.detach(), paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
    paint.setStrokeCap(SkPaint::kSquare_Cap);
    paint.setColor(SkColorSetARGB(255, 212, 134, 67));
    for (std::size_t index = 0; index < quad.size(); ++index) {
      const SkPoint first = quad[index], last = quad[(index + 1) % quad.size()];
      if (!overlay.marquee_dashed) {
        canvas.drawLine(first, last, paint);
        continue;
      }
      const float dx = last.x() - first.x(), dy = last.y() - first.y();
      const float length = std::hypot(dx, dy);
      const float dash = static_cast<float>(5.0 * device_scale);
      for (float offset = 0.0F; offset < length; offset += dash * 2.0F) {
        const float end = std::min(length, offset + dash);
        canvas.drawLine(
            SkPoint::Make(first.x() + dx * offset / std::max(length, 1.0e-6F),
                          first.y() + dy * offset / std::max(length, 1.0e-6F)),
            SkPoint::Make(first.x() + dx * end / std::max(length, 1.0e-6F),
                          first.y() + dy * end / std::max(length, 1.0e-6F)), paint);
      }
    }
  }
#include "skia_path_gradient_overlay.inc"
#include "skia_pencil_path_overlay.inc"
#include "skia_stroke_width_overlay.inc"
  if (overlay.show_marquee) { canvas.restore(); return; }
#include "skia_artistic_text_overlay.inc"
#include "skia_field_overlay_draw.inc"
#include "skia_origin_circle_overlay.inc"
  paint.setColor(SkColorSetARGB(255, 212, 134, 67));
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(static_cast<float>(1.25 * device_scale));
  paint.setStrokeCap(SkPaint::kSquare_Cap);
  paint.setStrokeJoin(SkPaint::kMiter_Join);
  for (std::size_t index = 0; index < quad.size(); ++index) {
    const auto first = quad[index], last = quad[(index + 1) % quad.size()];
    // An unset selection quad collapses to the origin. Square caps would
    // otherwise paint a stray pixel even though there is no outline edge.
    if (first != last) canvas.drawLine(first, last, paint);
  }
  if (overlay.show_handles) {
    constexpr SkColor accent = SkColorSetARGB(255, 212, 134, 67);
    constexpr SkColor disabled = SkColorSetARGB(255, 235, 92, 103);
    constexpr SkColor white = SK_ColorWHITE;
    const SkPoint rotation = SkPoint::Make(
        top.x() + outward_x * static_cast<float>(24.0 * device_scale),
        top.y() + outward_y * static_cast<float>(24.0 * device_scale));
    const auto pivot_physical = projection.world_to_physical(overlay.world_pivot);
    const SkPoint pivot = SkPoint::Make(static_cast<float>(pivot_physical.x),
                                        static_cast<float>(pivot_physical.y));
    const SkPoint stem_end = SkPoint::Make(
        top.x() + outward_x * static_cast<float>(19.0 * device_scale),
        top.y() + outward_y * static_cast<float>(19.0 * device_scale));
    canvas.drawLine(top, stem_end, paint);
    const std::array<SkPoint, 8> handles{{
        quad[0], top, quad[1], right, quad[2], bottom, quad[3], left}};
    const float half = static_cast<float>(4.5 * device_scale);
    for (std::size_t index = 0; index < handles.size(); ++index) {
      const SkRect bounds = SkRect::MakeLTRB(
          handles[index].x() - half, handles[index].y() - half,
          handles[index].x() + half, handles[index].y() + half);
      paint.setStyle(SkPaint::kFill_Style);
      paint.setColor(overlay.resize_handles_disabled ? disabled :
          overlay.hovered_handle == static_cast<std::int16_t>(index) ? accent : white);
      canvas.drawRect(bounds, paint);
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
      paint.setColor(overlay.resize_handles_disabled ? disabled : accent);
      canvas.drawRect(bounds, paint);
    }
    const float rotation_radius = static_cast<float>(5.5 * device_scale);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(overlay.hovered_handle == 8 ? accent : white);
    canvas.drawCircle(rotation.x(), rotation.y(), rotation_radius, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(accent);
    canvas.drawCircle(rotation.x(), rotation.y(), rotation_radius, paint);
    const float pivot_radius = static_cast<float>(5.0 * device_scale);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(overlay.hovered_handle == 9 ? accent : white);
    canvas.drawCircle(pivot.x(), pivot.y(), pivot_radius, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(accent);
    canvas.drawCircle(pivot.x(), pivot.y(), pivot_radius, paint);
    const float cross = static_cast<float>(8.0 * device_scale);
    canvas.drawLine(SkPoint::Make(pivot.x() - cross, pivot.y()),
                    SkPoint::Make(pivot.x() + cross, pivot.y()), paint);
    canvas.drawLine(SkPoint::Make(pivot.x(), pivot.y() - cross),
                    SkPoint::Make(pivot.x(), pivot.y() + cross), paint);
  }
#include "skia_primitive_overlay_draw.inc"
#include "skia_cloner_overlay_draw.inc"
#include "skia_extrude_overlay_draw.inc"
  if (overlay.show_maze_handles) detail::draw_maze_handles(canvas, projection, overlay, device_scale);
  if (!overlay.graph_node_handles.empty()) detail::draw_graph_node_handles(canvas, projection, overlay, device_scale);
#include "skia_effect_overlay_draw.inc"
  if (overlay.show_bend_handle) {
    const auto interpolate = [](SkPoint first, SkPoint second, double amount) {
      return SkPoint::Make(
          static_cast<float>(first.x() + (second.x() - first.x()) * amount),
          static_cast<float>(first.y() + (second.y() - first.y()) * amount));
    };
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(1.5 * device_scale));
    paint.setColor(SkColorSetARGB(255, 212, 134, 67));
    const auto draw_limit = [&](double amount) {
      const SkPoint first = overlay.bend_vertical
          ? interpolate(quad[0], quad[3], amount)
          : interpolate(quad[0], quad[1], amount);
      const SkPoint second = overlay.bend_vertical
          ? interpolate(quad[1], quad[2], amount)
          : interpolate(quad[3], quad[2], amount);
      canvas.drawLine(first, second, paint);
    };
    if (overlay.bend_limited) {
      draw_limit(overlay.bend_start);
      draw_limit(overlay.bend_end);
    }
  }
#include "skia_deformer_overlay_draw.inc"
  canvas.restore();
}
}  // namespace vecto::renderer
