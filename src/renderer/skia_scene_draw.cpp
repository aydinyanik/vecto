#include "vecto/core/particle_output.hpp"
#include "skia_working_color.hpp"
#include "skia_compositing_precision.hpp"
#include "skia_catcher_outlines.hpp"
#include "skia_scratch_surface.hpp"
#include "skia_video_retime.hpp"
#include "skia_histogram.hpp"
#include "skia_scene_draw.hpp"
#include "skia_camera_lens.hpp"
#include "skia_render_caches.hpp"
#include "skia_scope_draw.hpp"
#include "skia_seamless_artboard.hpp"
#include "skia_material_texture.hpp"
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
#include "skia_pixel_snap_draw.hpp"
#include "skia_pixel_preview.hpp"
#include "skia_artwork_antialias.hpp"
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
#include <unordered_set>
#include <vector>
namespace vecto::renderer {
namespace detail {
#include "skia_path_conversion.inc"
#include "skia_path_cache.inc"
const SkPath& recycled_transient_sk_path(
    const std::shared_ptr<const core::CanonicalPath>& source,
    ReusableSkPath& reusable, SceneDrawMetrics& metrics) {
  if (!reusable.seeded) {
    auto& cache = path_cache();
    auto largest = cache.end();
    for (auto entry = cache.begin(); entry != cache.end(); ++entry) {
      if (largest == cache.end() ||
          entry->second.value.element_count > largest->second.value.element_count) {
        largest = entry;
      }
    }
    if (largest != cache.end()) {
      metrics.retained_clip_transient_borrowed_elements =
          largest->second.value.element_count;
      const auto return_key = largest->first;
      const auto return_owner = largest->second.value.owner;
      reusable = std::move(largest->second.value);
      reusable.return_key = return_key;
      reusable.return_owner = return_owner;
      path_recency().erase(largest->second.position);
      cache.erase(largest);
      ++metrics.path_cache_pruned;
    }
  }
  metrics.retained_clip_transient_required_elements = std::max(
      metrics.retained_clip_transient_required_elements, source->elements.size());
  rebuild_path(reusable, source, false);
  return reusable.path;
}
void return_recycled_transient_sk_path(
    ReusableSkPath& reusable, SceneDrawMetrics& metrics) {
  if (!reusable.seeded || reusable.return_key == nullptr) return;
  const auto owner = reusable.return_owner.lock();
  if (!owner) {
    reusable.path = SkPath{};
    return;
  }
  const auto return_key = reusable.return_key;
  reusable.return_key = nullptr;
  reusable.return_owner.reset();
  rebuild_path(reusable, owner, false);
  reusable.owner = owner;
  auto& cache = path_cache();
  if (cache.contains(return_key)) return;
  auto& recency = path_recency();
  recency.push_front(return_key);
  cache.emplace(return_key, CachedPath{std::move(reusable), recency.begin(), path_cache_frame()});
  reusable = ReusableSkPath{};
  metrics.path_cache_entries = cache.size();
}
}  // namespace detail

std::vector<std::size_t> items_intersecting_damage(
    const core::EvaluatedScene& scene, core::Rect damage) {
  std::vector<std::size_t> result;
  for (std::size_t index = 0; index < scene.items.size(); ++index) {
    const auto& bounds = scene.items[index].visual_bounds;
    // Unknown extents (empty bounds) may cover any part of the damage.
    if (bounds.empty() || (bounds.x < damage.x + damage.width && damage.x < bounds.x + bounds.width &&
        bounds.y < damage.y + damage.height && damage.y < bounds.y + bounds.height)) {
      result.push_back(index);
    }
  }
  return result;
}
core::Rect antialias_safe_damage(
    const core::EvaluatedScene& scene, core::Rect damage,
    core::CanvasCamera camera, double logical_width, double logical_height,
    double device_scale, double device_padding) noexcept {
  if (scene.artboard_bounds.empty() || device_padding <= 0.0) return damage;
  const auto projection = core::make_canvas_projection(
      scene.artboard_bounds, logical_width, logical_height, device_scale, camera);
  const double scale = std::max(1.0e-9, projection.scale * projection.device_scale);
  const double ox = projection.offset.x * projection.device_scale;
  const double oy = projection.offset.y * projection.device_scale;
  const double left = std::floor(damage.x * scale + ox - device_padding);
  const double top = std::floor(damage.y * scale + oy - device_padding);
  const double right = std::ceil((damage.x + damage.width) * scale + ox + device_padding);
  const double bottom = std::ceil((damage.y + damage.height) * scale + oy + device_padding);
  // Publish the same outward pixel-aligned extent used by the raster clip so
  // dirty-item selection includes geometry in the newly covered edge pixels.
  return {(left - ox) / scale, (top - oy) / scale,
          (right - left) / scale, (bottom - top) / scale};
}
double text_linear_quantization_steps(core::Rect bounds) noexcept {
  const double extent = std::max({std::abs(bounds.x), std::abs(bounds.y),
      std::abs(bounds.x + bounds.width), std::abs(bounds.y + bounds.height)});
  return std::max(128.0, extent);
}
double text_quantization_error_bound_device_px(core::Rect bounds) noexcept {
  const double extent = std::max({std::abs(bounds.x), std::abs(bounds.y),
      std::abs(bounds.x + bounds.width), std::abs(bounds.y + bounds.height)});
  return extent / (2.0 * text_linear_quantization_steps(bounds));
}
namespace {
// Scene draws nested in another (filter inputs, paint scopes, Mask sources) belong to its frame.
thread_local int scene_draw_depth{};
struct SceneDrawDepth final {
  SceneDrawDepth() noexcept { ++scene_draw_depth; }
  ~SceneDrawDepth() { --scene_draw_depth; }
  SceneDrawDepth(const SceneDrawDepth&) = delete;
  SceneDrawDepth& operator=(const SceneDrawDepth&) = delete;
};
}  // namespace
SceneDrawMetrics draw_evaluated_scene(SkCanvas& canvas, const core::EvaluatedScene& scene,
                                       std::uint32_t pixel_width,
                                       std::uint32_t pixel_height,
                                       core::CanvasCamera camera, double logical_width,
                                       double logical_height, double device_scale,
                                       TextRasterCache* text_raster_cache,
                                       RetainedAppearanceCache* retained_appearance_cache,
                                       const CanvasOverlay* canvas_overlay, bool include_chrome,
                                       const core::CanvasProjection* output_projection,
                                        const SceneDrawOverrides* overrides) {
  const RenderCacheScope gpu_scope(detail::render_caches(), canvas.recordingContext());
  const SceneDrawDepth depth;
  const detail::ImageSamplingScope image_sampling(!output_projection);
  const Layer3DDrawScope layer_scope(overrides); overrides=layer_scope.overrides();
  // ICC-008: nested filter/mask scenes carry no converter and keep the outer one.
  std::optional<core::CmykConversionScope> cmyk_scope;
  if (scene.cmyk_converter || scene.ink_table) cmyk_scope.emplace(scene.cmyk_converter, scene.ink_table);
  std::optional<core::BlendModeSpaceScope> blend_space_scope;
  if (scene.blend_mode_space) blend_space_scope.emplace(*scene.blend_mode_space);
  std::optional<ScenePrecisionScope> precision_scope;
  if (scene.compositing_precision) precision_scope.emplace(scene, canvas.recordingContext());
  // Pixel-art output (OUTPUT-005). Nested filter and mask scenes carry no grid: they
  // never shift again and keep the anti-aliasing of the frame that contains them.
  const PixelSnapFrameScope pixel_snap_frame(scene.pixel_grid.get());
  std::optional<ScopedArtworkAntialias> antialias_scope;
  if (scene.pixel_grid) antialias_scope.emplace(scene.pixel_grid->antialiasing);
  const auto started = std::chrono::steady_clock::now();
  // Dirty regions/items are consulted only for partial redraws. A presenter's
  // damage plan replaces the scene's own redraw metadata.
  const auto* planned = overrides ? overrides->damage : nullptr;
  const bool full_redraw = planned ? planned->full_redraw
                                   : scene.full_redraw || (overrides && overrides->full_redraw);
  const auto& dirty_region = planned ? planned->region : scene.dirty_region;
  const auto& dirty_item_indices = planned ? planned->items : scene.dirty_item_indices;
  const bool same_frame = overrides && overrides->same_frame;
  if (!same_frame) {
    detail::begin_path_cache_frame();
    detail::prune_datamosh_checkpoints();
  }
  HistogramRenderScope histogram_scope(scene);
  SceneDrawMetrics metrics;
  if (!same_frame) {
    detail::prune_effect_cache(metrics);
    // Once per frame: the images a frame's nested scopes draw stay resident together.
    if (scene_draw_depth == 1) detail::prune_image_cache();
  }
  if(canvas_overlay && canvas_overlay->preview) {
    canvas_overlay->preview->draw(canvas,pixel_width,pixel_height,device_scale);
    metrics.draw_calls=1;
    metrics.duration_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    return metrics;
  }
  const core::DrawItem* previous_instance{};
  for (const auto& item : scene.items) {
    if (!item.generated_instance) { previous_instance = nullptr; continue; }
    ++metrics.instance_records;
    if (!previous_instance || previous_instance->path != item.path ||
        previous_instance->source != item.source ||
        previous_instance->appearance_program != item.appearance_program ||
        previous_instance->style_program != item.style_program)
      ++metrics.instance_batches;
    previous_instance = &item;
  }
  const auto workspace = canvas_overlay ? canvas_overlay->background_palette.workspace[
      canvas_overlay->light_workspace_background ? 1 : 0] : kCanvasBackground;
  if (full_redraw) canvas.clear(output_projection ? SkColors::kTransparent : sk_color(workspace));
  const auto* board_image = overrides ? overrides->board_image : nullptr;
  if (full_redraw && board_image && board_image->backdrop) canvas.drawImage(board_image->backdrop, 0, 0);
  if (scene.artboard_bounds.empty()) return metrics;
  if (logical_width <= 0.0) logical_width = static_cast<double>(pixel_width) / device_scale;
  if (logical_height <= 0.0) logical_height = static_cast<double>(pixel_height) / device_scale;
  const auto projection = output_projection ? *output_projection : core::make_canvas_projection(
      scene.artboard_bounds, logical_width, logical_height, device_scale, camera);
  canvas.save();
  if (!full_redraw && dirty_region) {
    const auto& damage = *dirty_region;
    const auto first = projection.world_to_physical({damage.x, damage.y});
    const auto last = projection.world_to_physical(
        {damage.x + damage.width, damage.y + damage.height});
    // A world-space fractional clip lets the opaque gutter clear and antialiased
    // board fill cover different edge samples, leaving a black damage-box seam.
    // Install one hard pixel clip before the document transform for both passes.
    canvas.clipIRect(SkRect::MakeLTRB(static_cast<float>(first.x), static_cast<float>(first.y),
        static_cast<float>(last.x), static_cast<float>(last.y)).roundOut());
  }
  canvas.translate(static_cast<float>(projection.offset.x * projection.device_scale),
                   static_cast<float>(projection.offset.y * projection.device_scale));
  canvas.scale(static_cast<float>(projection.scale * projection.device_scale),
               static_cast<float>(projection.scale * projection.device_scale));
  if(overrides)canvas.concat(detail::sk_matrix(overrides->artwork_from_world));
  // Device position of the document origin: anchors the transparency checker,
  // so it scrolls with the artwork and tiles stay exact.
  const auto document_origin = canvas.getTotalMatrix().mapPoint({0.0F, 0.0F});
  if (!full_redraw && dirty_region) {
    // Overlays may extend into the canvas gutter beyond every artboard. Restore the
    // retained buffer's canvas layer inside the damage clip before repainting boards;
    // otherwise old handles survive there and form trails during direct manipulation.
    // Output projections have no opaque canvas gutter; restore transparency.
    if (output_projection) canvas.drawColor(SkColors::kTransparent, SkBlendMode::kSrc);
    else canvas.drawColor(sk_color(workspace));
  }
  if (include_chrome && canvas_overlay)
    detail::draw_background_grid(canvas, projection, logical_width, logical_height,
                         canvas_overlay->snap_preferences, canvas_overlay->background_palette.grid[
                             canvas_overlay->light_workspace_background ? 1 : 0]);
  SkPaint paint;
  paint.setAntiAlias(artwork_antialias());
  std::unordered_map<const core::CanonicalPath*, std::size_t> text_path_counts;
  std::unordered_map<const core::CanonicalPath*, std::size_t> solid_path_counts;
  const auto count_shared_paths = [&](const core::DrawItem& item) {
    if (item.path) ++solid_path_counts[item.path.get()];
    if (!item.text_paint_plan || item.text_paint_plan->batches.size() != 1) return;
    const auto& batch = item.text_paint_plan->batches.front();
    if (batch.kind == core::TextBatchKind::aggregate && batch.path) {
      ++text_path_counts[batch.path.get()];
    }
  };
  bool shared_paths_counted{};
  const auto path_is_shared = [&](const core::CanonicalPath* path, bool text) {
    // Batched and retained artwork can finish without individual raster-cache
    // lookups. Count only if a draw actually needs the shared-path decision.
    if (!shared_paths_counted) {
      if (!full_redraw && !dirty_item_indices.empty()) {
        for (const auto index : dirty_item_indices) {
          if (index < scene.items.size()) count_shared_paths(scene.items[index]);
        }
      } else {
        for (const auto& item : scene.items) count_shared_paths(item);
      }
      shared_paths_counted = true;
    }
    const auto& counts = text ? text_path_counts : solid_path_counts;
    const auto found = counts.find(path);
    return found != counts.end() && found->second > 1;
  };
  bool retained_artwork_input{};
  std::function<void(SkCanvas&, const core::DrawItem&, core::AffineTransform)> draw_member;
  const auto draw_item_once = [&](SkCanvas& canvas, const core::DrawItem& item,
                                  core::AffineTransform board_inverse) {
    if (!item.paint_visible) return;  // e.g. items outside a Fill tool sample
    const PixelSnapItemShift pixel_snap_shift(canvas, item);
    if (item.particle_batch) {
      if (retained_artwork_input && !item.visual_bounds.empty()) {
        const auto bounds = core::transformed_bounds(item.visual_bounds, board_inverse);
        if (canvas.quickReject(SkRect::MakeXYWH(static_cast<float>(bounds.x), static_cast<float>(bounds.y),
            static_cast<float>(bounds.width), static_cast<float>(bounds.height)))) return;
      }
      const auto draw_batch = [&](SkCanvas& target) {
        // Stamps render template members in their own frame; the board is identity there.
        if (text_raster_cache && text_raster_cache->draw_particle_batch(target, item, board_inverse,
                [&](SkCanvas& stamp, const core::DrawItem& member) { draw_member(stamp, member, {}); }, metrics))
          return;
        std::vector<core::DrawItem> members;
        core::append_particle_instances(item, members);
        for (const auto& member : members) draw_member(target, member, board_inverse);
      };
      // Seen through a lens camera: redistorted like the camera's cards (TRACK-004; a batch composites
      // source-over, so one layer equals drawing it directly).
      if (const auto& lens = item.particle_batch->lens) {
        const auto through = core::lens_through_affine(lens->lens, board_inverse);
        if (through && std::abs(through->aspect - 1) < 1e-6 && std::abs(through->skew) < 1e-6) {
          auto local = *through; local.aspect = 1; local.skew = 0;
          if (detail::draw_through_camera_lens(canvas, core::SpatialLens{local, lens->ideal_limit},
                  core::transformed_bounds(item.visual_bounds, board_inverse), scene.quality, nullptr, draw_batch, metrics))
            return;
        }
        ++metrics.camera_lens_fallbacks;
      }
      draw_batch(canvas);
      return;
    }
    if (retained_artwork_input && !item.visual_bounds.empty()) {
      const auto bounds = core::transformed_bounds(item.visual_bounds, board_inverse);
      if (canvas.quickReject(SkRect::MakeXYWH(static_cast<float>(bounds.x), static_cast<float>(bounds.y),
          static_cast<float>(bounds.width), static_cast<float>(bounds.height)))) return;
    }
    ++metrics.items_visited;
    if (!item.path || core::path_has_only_points(*item.path)) return;
    const ItemPrecisionScope item_precision(item);
    const bool cleanup_original = canvas_overlay &&
        (std::ranges::find(canvas_overlay->pencil_cleanup_originals, item.owner) != canvas_overlay->pencil_cleanup_originals.end() ||
         std::ranges::find(canvas_overlay->pencil_cleanup_originals, item.source) != canvas_overlay->pencil_cleanup_originals.end());
    if (cleanup_original) {
      // The faded original only needs a layer over its own visual bounds.
      const auto local = core::transformed_bounds(item.visual_bounds, board_inverse);
      const auto layer = SkRect::MakeXYWH(static_cast<float>(local.x), static_cast<float>(local.y),
                                          static_cast<float>(local.width), static_cast<float>(local.height));
      canvas.saveLayerAlpha(item.visual_bounds.empty() ? nullptr : &layer, 51);
    }
    else canvas.save();
    paint.setBlender(nullptr);
    auto affine = item.world_matrix;
    if (affine == core::AffineTransform{} && item.source.text().empty() &&
        item.transform != core::TransformIntent{}) {
      affine = core::compose(core::affine_from(item.artboard_transform),
                             core::affine_from(item.transform));
    }
    if (item.text_layout) {
      // Quantize the device-space linear transform while bounding every source point's
      // displacement to at most half a device pixel. Compact multiline layouts therefore
      // share Ganesh tessellations without degrading long-line precision.
      const double device_projection = projection.scale * projection.device_scale;
      const double steps = text_linear_quantization_steps(item.local_bounds);
      const auto quantize = [device_projection, steps](double value) {
        return std::round(value * device_projection * steps) /
            (device_projection * steps);
      };
      affine.a = quantize(affine.a); affine.b = quantize(affine.b);
      affine.c = quantize(affine.c); affine.d = quantize(affine.d);
    }
    // DrawItems retain world-space matrices so evaluation bounds, hit testing, and
    // selection use one coordinate contract. The canvas is already in artboard-local
    // space here, so remove that parent transform before concatenating the item.
    affine = core::compose(board_inverse, affine);
    canvas.concat(detail::sk_matrix(affine));
    // Text clips its individual paint inputs below. Never crop the resulting
    // stroke or filtered Style composite back to the selectable layout frame.
    const bool text_entry_clip = item.text_layout && item.appearance_resolved;
    if (!text_entry_clip) detail::apply_item_clip(canvas, item, metrics);
#include "skia_cloner_instance_display.inc"
    paint.setAlphaf(item.stale ? 0.55F : 1.0F);
    const auto draw_text_stroke = [&](const core::TextPaintBatch& batch) {
      if (!batch.path || !batch.stroke || batch.stroke->width <= 0) return;
      // The working color is a shader; it replaces any shader the fill left on the paint.
      set_working_color(paint, batch.stroke->color);
      paint.setAlphaf(paint.getAlphaf() * (item.stale ? .55F : 1.0F));
      paint.setBlendMode(SkBlendMode::kSrcOver); paint.setPathEffect(nullptr);
      paint.setStyle(SkPaint::kStroke_Style); paint.setStrokeWidth(static_cast<SkScalar>(batch.stroke->width));
      paint.setStrokeJoin(SkPaint::kRound_Join); paint.setStrokeCap(SkPaint::kRound_Cap);
      canvas.drawPath(detail::cached_sk_path(batch.path, metrics), paint);
      paint.setStyle(SkPaint::kFill_Style); ++metrics.draw_calls;
    };
    bool text_strokes_painted{};
    if (detail::draw_live_effect_item(canvas, item, scene.quality, metrics)) {
      // The tight offscreen path drew the complete base/Style/effect program.
    } else if (item.composition_input && item.filter_input) {
      const core::CanvasProjection identity{1, 0, 0};
      const auto drawn = draw_evaluated_scene(canvas, *item.filter_input, pixel_width, pixel_height,
          {}, logical_width, logical_height, device_scale, text_raster_cache, retained_appearance_cache,
          nullptr, false, &identity);
      accumulate_quality_failures(metrics, drawn);
    } else if (detail::draw_paint_raster(canvas, item, metrics)) {
    } else if (detail::draw_linked_image(canvas, item, metrics) && !item.appearance_resolved) {
      // Resolved image/video appearances continue through the shared paint program below.
    } else if (!item.appearance_layers.empty()) {
      // A generator owns one canonical result path while its live source
      // appearances remain ordered disposable layers clipped to that result.
      bool cached{};
      if (retained_appearance_cache && !item.particle_paint) {
        cached = retained_appearance_cache->draw_appearance(
            canvas, item, scene.quality, device_scale, metrics);
      }
      if (cached) {
        ++metrics.draw_calls;
      } else {
        canvas.save();
        for (const auto& layer : item.appearance_layers)
          detail::draw_appearance_layer(canvas, layer, item, paint, scene.quality, metrics);
        canvas.restore();
        paint.setStyle(SkPaint::kFill_Style);
      }
    } else if (item.appearance_resolved) {
      const auto draw_appearance = [&](const core::DrawItem& paint_item) {
#include "skia_appearance_program.inc"
      };
      // A character owns its complete appearance, not just its fill. Painting
      // strokes on the aggregate word would erase the member stacking order.
      if (item.text_paint_plan && !item.text_paint_plan->batches.empty() &&
          (item.text_paint_plan->batches.size() != 1 ||
           item.text_paint_plan->batches.front().kind != core::TextBatchKind::aggregate)) {
        text_strokes_painted = true;
        auto member = item;
        auto plan = std::make_shared<core::TextPaintPlan>();
        plan->batches.resize(1);
        member.text_paint_plan = plan;
        for (const auto& batch : item.text_paint_plan->batches) {
          if (!batch.path) continue;
          member.path = batch.path;
          plan->batches.front() = batch;
          draw_appearance(member);
          draw_text_stroke(batch);
        }
      } else {
        draw_appearance(item);
      }
    } else if (item.text_paint_plan && !item.text_paint_plan->batches.empty()) {
      text_strokes_painted = true;
      for (std::size_t index = 0; index < item.text_paint_plan->batches.size(); ++index) {
        const auto& batch = item.text_paint_plan->batches[index];
        if (!batch.path) continue;
        set_working_color(paint, batch.color);
        bool cached{};
        if (text_raster_cache && item.text_paint_plan->batches.size() == 1 &&
            batch.kind == core::TextBatchKind::aggregate &&
            path_is_shared(batch.path.get(), true)) {
          const float alpha = item.stale ? 0.55F : 1.0F;
          cached = text_raster_cache->draw_solid_fill(
              canvas, batch.path, batch.color, alpha, device_scale, metrics);
        }
        if (!cached) canvas.drawPath(detail::cached_sk_path(batch.path, metrics), paint);
        ++metrics.draw_calls;
        draw_text_stroke(batch);
      }
    } else {
      set_working_color(paint, core::particle_paint_color(item, item.color));
      paint.setAlphaf(paint.getAlphaf() * static_cast<float>(core::particle_paint_opacity(item)));
      if (item.role == core::DrawRole::stroke && item.stroke) {
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(static_cast<SkScalar>(item.stroke->width));
        paint.setStrokeCap(detail::sk_stroke_cap(item.stroke->cap));
      } else {
        paint.setStyle(SkPaint::kFill_Style);
      }
      canvas.drawPath(detail::cached_sk_path(item.path, metrics), paint);
      paint.setStyle(SkPaint::kFill_Style);
      ++metrics.draw_calls;
    }
    if (!text_strokes_painted && item.text_paint_plan)
      for (const auto& batch : item.text_paint_plan->batches) draw_text_stroke(batch);
#include "skia_cloner_instance_index.inc"
    canvas.restore();
  };
  // Seamless artboards: an item reaching past a repeating edge also draws, shifted by
  // whole pages, on the opposite side, right after itself (skia_seamless_artboard.hpp).
  const auto draw_item_on = [&](SkCanvas& canvas, const core::DrawItem& item,
                                core::AffineTransform board_inverse) {
    draw_item_once(canvas, item, board_inverse);
    const auto* area = detail::active_wrap_area();
    if (!area || !area->artboard || !item.paint_visible || item.spatial_card) return;
    for (const auto offset : detail::seamless_copy_offsets(*area, item, board_inverse)) {
      canvas.save();
      canvas.translate(static_cast<float>(offset.x), static_cast<float>(offset.y));
      draw_item_once(canvas, item, board_inverse);
      canvas.restore();
    }
  };
  // Particle members draw inside their batch, which copies as a whole.
  draw_member = draw_item_once;
  // Idle refinement changes geometry quality, not the viewport paint policy.
  // Final output/probes keep canonical drawing even when supplied an overlay.
  const bool allow_halftone_batch = (!canvas_overlay || canvas_overlay->pencil_cleanup_originals.empty()) &&
      (scene.quality != core::EvaluationQuality::final || (canvas_overlay && !output_projection));
#include "skia_retained_artwork_draw.inc"
  const auto draw_board = [&](const core::EvaluatedArtboard& source_board) {
    std::optional<core::EvaluatedArtboard> recolored;
    if (overrides && overrides->artboard_color) {
      recolored = source_board;
      recolored->color = *overrides->artboard_color;
    }
    const auto& board = recolored ? *recolored : source_board;
    ++metrics.artboards_visited;
    canvas.save();
    canvas.translate(static_cast<float>(board.transform.position.x),
                      static_cast<float>(board.transform.position.y));
    canvas.rotate(static_cast<float>(board.transform.rotation));
    canvas.scale(static_cast<float>(board.transform.scale.x),
                 static_cast<float>(board.transform.scale.y));
    canvas.translate(static_cast<float>(-board.transform.origin.x),
                       static_cast<float>(-board.transform.origin.y));
    const auto board_inverse = core::inverse(core::affine_from(board.transform));
    if (!board_inverse) {
      canvas.restore();
      return;
    }
    const auto bounds = SkRect::MakeXYWH(0.0F, 0.0F, static_cast<float>(board.width),
                                         static_cast<float>(board.height));
    // Partial draws target retained swap-chain buffers. Repainting every intersecting
    // board background under the world-space damage clip erases old object pixels and
    // preserves later-board-over-earlier-board compositing.
#include "skia_transparency_background.inc"
    if (board_image && board_image->artboard == board.id) {
      const auto& r = board_image->rect;
      canvas.clipRect(bounds);
      canvas.drawImageRect(board_image->image, SkRect::MakeXYWH(static_cast<float>(r.x), static_cast<float>(r.y),
          static_cast<float>(r.width), static_cast<float>(r.height)),
          // Pixel Preview shows cached output frames with hard pixels too.
          SkSamplingOptions(canvas_overlay && canvas_overlay->pixel_preview ? SkFilterMode::kNearest : SkFilterMode::kLinear),
          nullptr);
      ++metrics.draw_calls;
      canvas.restore();
      return;
    }
    // View > Pixel Preview (OUTPUT-005): the export pipeline's frame replaces the artwork.
    const auto* pixel_preview = canvas_overlay && canvas_overlay->pixel_preview &&
        canvas_overlay->pixel_preview->artboard() == board.id && canvas_overlay->pixel_preview->valid()
        ? canvas_overlay->pixel_preview.get() : nullptr;
    const auto draw_artwork = [&](SkCanvas& canvas) {
      if (pixel_preview) {
        canvas.save();
        canvas.clipRect(bounds);
        pixel_preview->draw(canvas);
        ++metrics.draw_calls;
        canvas.restore();
        return;
      }
      canvas.save();
      const auto draw_item = [&](const core::DrawItem& item, core::AffineTransform inverse) {
        draw_item_on(canvas, item, inverse);
      };
      SkPaint background;
      background.setAntiAlias(artwork_antialias());
      set_working_color(background, board.color);
      canvas.drawRect(bounds, background);
      ++metrics.draw_calls;
      canvas.clipRect(bounds);
      ++metrics.clip_groups;
      std::vector<core::ObjectCompositeScope> active_scopes;
      // Blend spaces outside each open Linear Blend Math scope, restored as it closes.
      std::vector<core::BlendModeSpace> outer_spaces;
      // Pixel Snap shift outside each open scope, restored as it closes.
      std::vector<core::Point> outer_snaps;
      const auto close_scope = [&] {
        canvas.restore();
        pop_pixel_snap(outer_snaps.back());
        outer_snaps.pop_back();
        if (active_scopes.back().linear_blend) {
          core::detail::active_blend_mode_space = outer_spaces.back();
          outer_spaces.pop_back();
        }
        active_scopes.pop_back();
      };
      // Board-space bounds of the items that share `first`'s scopes up to `depth`,
      // so a compositing layer covers its content rather than the whole board.
      // Any item without visual bounds leaves the layer unbounded.
      const auto scope_bounds = [&](const core::DrawItem& first, std::size_t depth) -> std::optional<SkRect> {
        const auto& prefix = first.composite_scopes;
        std::optional<core::Rect> united;
        for (const auto* item = &first; item != scene.items.data() + scene.items.size(); ++item) {
          if (item->artboard_owner != board.id) continue;
          if (item->composite_scopes.size() <= depth ||
              !std::equal(prefix.begin(), prefix.begin() + static_cast<std::ptrdiff_t>(depth) + 1,
                          item->composite_scopes.begin())) break;
          if (item->visual_bounds.empty()) return std::nullopt;
          const auto local = core::transformed_bounds(item->visual_bounds, *board_inverse);
          united = united ? core::united(*united, local) : local;
        }
        if (!united) return std::nullopt;
        return SkRect::MakeXYWH(static_cast<float>(united->x), static_cast<float>(united->y),
                                static_cast<float>(united->width), static_cast<float>(united->height));
      };
      // Items [first, end) sharing `first`'s scopes up to `depth`.
      const auto scope_end = [&](const core::DrawItem& first, std::size_t depth) {
        const auto& prefix = first.composite_scopes;
        auto index = static_cast<std::size_t>(&first - scene.items.data());
        for (; index < scene.items.size(); ++index) {
          const auto& item = scene.items[index];
          if (item.composite_scopes.size() <= depth ||
              !std::equal(prefix.begin(), prefix.begin() + static_cast<std::ptrdiff_t>(depth) + 1,
                          item.composite_scopes.begin())) break;
        }
        return index;
      };
      const auto transition_scopes = [&](const core::DrawItem& first) {
        const auto& scopes = first.composite_scopes;
        std::size_t common = 0;
        while (common < active_scopes.size() && common < scopes.size() &&
               active_scopes[common] == scopes[common]) ++common;
        while (active_scopes.size() > common) close_scope();
        for (std::size_t index = common; index < scopes.size(); ++index) {
          const auto& scope = scopes[index];
          // A scope whose items share one Pixel Snap offset moves whole, clip included.
          std::optional<core::Point> snap;
          if (pixel_snap_active()) {
            const auto begin = static_cast<std::size_t>(&first - scene.items.data());
            snap = uniform_pixel_snap_offset(scene, begin, scope_end(first, index));
          }
          const auto applied = detail::pixel_snap_state.applied;
          if (scope.opacity == 1.0 &&
              scope.blend_mode == core::BlendMode::pass_through) {
            canvas.save();
          } else {
            SkPaint composite;
            composite.setAlphaf(static_cast<float>(scope.opacity));
            detail::apply_blend_mode(composite,
                scope.blend_mode == core::BlendMode::pass_through
                    ? core::BlendMode::normal : scope.blend_mode);
            auto layer_bounds = scope_bounds(first, index);
            if (layer_bounds && snap) {
              layer_bounds->offset(static_cast<float>(snap->x - applied.x), static_cast<float>(snap->y - applied.y));
            }
            canvas.saveLayer(layer_bounds ? &*layer_bounds : nullptr, &composite);
          }
          outer_snaps.push_back(snap ? push_pixel_snap(canvas, *snap) : applied);
          active_scopes.push_back(scope);
          // The scope's own composite above blends in the outer space; its contents in linear.
          if (scope.linear_blend) {
            outer_spaces.push_back(core::active_blend_mode_space());
            core::detail::active_blend_mode_space = core::BlendModeSpace::linear;
          }
          detail::apply_shape_clip(canvas, scope.shape_clip,
              core::compose(*board_inverse, scope.clip_to_world), metrics);
          if (scope.clip) {
            const auto r = *scope.clip;
            const auto m = core::compose(*board_inverse, scope.clip_to_world);
            SkPathBuilder clip;
            bool first = true;
            for (const auto p : {core::Point{r.x,r.y}, core::Point{r.x+r.width,r.y},
                                 core::Point{r.x+r.width,r.y+r.height}, core::Point{r.x,r.y+r.height}}) {
              const auto q = core::transform_point(m, p);
              if (first) clip.moveTo(q.x,q.y); else clip.lineTo(q.x,q.y);
              first = false;
            }
            clip.close(); canvas.clipPath(clip.detach(), artwork_antialias());
          }
        }
      };
#include "skia_onion_draw.inc"
      if (!scene.paint_scopes.empty() || !scene.spatial_runs.empty()) {
        draw_ordered_scopes(canvas,scene,board,*board_inverse,projection,device_scale,metrics,
                            overrides,allow_halftone_batch,draw_item_on);
      } else {
#include "skia_smooth_blend_group_draw.inc"
      }
      while (!active_scopes.empty()) close_scope();
      canvas.restore();
    };
    // A seamless board's page is the wrap area of everything it draws.
    std::optional<detail::WrapAreaScope> wrap_area;
    if (auto scope = detail::board_wrap_scope(board)) wrap_area.emplace(std::move(*scope));
    // A Material board's Material draws from its Output Size texture on the canvas (MAT-013).
    const detail::MaterialTextureScope material_texture(board, !output_projection && scene_draw_depth == 1);
    // With Show Tile Repeats the page image draws the board as well as its tiles.
    const bool tiled = canvas_overlay && canvas_overlay->show_tile_repeats && !output_projection &&
                       scene_draw_depth == 1 &&
                       detail::draw_tile_repeats(canvas, board, bounds, [&](SkCanvas& target) {
                         if (!draw_retained_artwork(target, board, draw_artwork)) draw_artwork(target);
                       });
    canvas.clipRect(bounds);
    if (!tiled) {
#include "skia_chromatic_artwork_draw.inc"
    }
    if (include_chrome && board.active) {
      // Artwork may leave a material shader on the shared paint. Chrome must
      // not change color when an FX stage switches between filtered/direct draw.
      SkPaint marker;
      marker.setAntiAlias(artwork_antialias());
      marker.setStyle(SkPaint::kStroke_Style);
      marker.setStrokeWidth(static_cast<float>(2.0 / projection.scale));
      marker.setColor(SkColorSetARGB(255, 232, 139, 58));
      if (!canvas_overlay || !canvas_overlay->hide_artboard_bounds) {
        canvas.drawRect(bounds, marker);
        ++metrics.draw_calls;
      }
      marker.setStyle(SkPaint::kFill_Style);
      SkFont font(nullptr, static_cast<float>(16.0 / projection.scale));
      canvas.drawString("ACTIVE", static_cast<float>(8.0 / projection.scale),
                        static_cast<float>(22.0 / projection.scale), font, marker);
      ++metrics.draw_calls;
      ++metrics.active_markers;
    }
    canvas.restore();
  };
  if (scene.artboards.empty()) {
    core::EvaluatedArtboard compatibility;
    compatibility.width = scene.artboard_width;
    compatibility.height = scene.artboard_height;
    compatibility.transform = scene.artboard_transform;
    compatibility.color = overrides && overrides->artboard_color ? *overrides->artboard_color
                                                                 : scene.artboard_color;
    draw_board(compatibility);
  } else {
    for (const auto& board : scene.artboards)
      if (!board_image || !board_image->backdrop || board.id == board_image->artboard) draw_board(board);
  }
  canvas.restore();
  metrics.duration_ms = std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - started).count();
  return metrics;
}
} // namespace vecto::renderer
