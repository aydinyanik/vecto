#include "skia_artwork_tiles.hpp"
#include "skia_effect_demand.hpp"
#include "skia_layer_3d_draw.hpp"

#include "skia_playback_cache.hpp"
#include "skia_seamless_artboard.hpp"
#include "vecto/core/effect_backdrop.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/gpu/GpuTypes.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <vector>

namespace vecto::renderer {
namespace {

constexpr std::size_t kTileBytes =
    std::size_t{ArtworkTileCache::kTileSize} * ArtworkTileCache::kTileSize * 8U;  // F16 RGBA

// A GPU tile matches the working surface's samples and properties (Dynamic
// MSAA on Linux, MSAA on Windows), so it draws exactly what a direct draw does.
sk_sp<SkSurface> make_tile(SkCanvas& working, int sample_count) {
  const auto info = SkImageInfo::Make(ArtworkTileCache::kTileSize, ArtworkTileCache::kTileSize,
                                      kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto* context = working.recordingContext();
  if (!context) return working.makeSurface(info);
  SkSurfaceProps props;
  (void)working.getProps(&props);
  return SkSurfaces::RenderTarget(context, skgpu::Budgeted::kNo, info, sample_count,
                                  kTopLeft_GrSurfaceOrigin, &props);
}

std::int64_t floor_div(double value, double step) {
  return static_cast<std::int64_t>(std::floor(value / step));
}

// Effects that keep history between draws must be drawn once per frame, but a
// tiled frame draws an item once for each tile it overlaps.
bool stateful_effects(const auto& styles) {
  return std::ranges::any_of(styles, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect.enabled && (effect.type == core::EffectType::datamosh ||
                                effect.type == core::EffectType::temporal_shift);
    });
  });
}

// An effect raster larger than the effect size limit is cropped to the canvas it is
// drawn on (skia_effect_draw.cpp). Every tile is its own canvas, so tiles cannot share
// that raster: each renders its own crop. Where the stack's sampling is modeled
// (effect_demand_bounds) the crop is the tile plus the effect's reach on every side, and
// with a far reach one frame of new tiles needs many times the GPU memory and time of a
// direct draw, which renders the crop for the view once. Where it is not modeled the
// crop is a window of the effect size limit around each tile: the 24 tiles of a 4K view
// rendered 16 rasters of 8-13 megapixels for one FX layer, and the first pan of the view
// stood still for half a second.
bool effects_render_per_tile(const core::EvaluatedScene& scene, double scale) {
  constexpr double effect_size_limit = 4096.0;  // kMaximumEffectDimension in skia_effect_draw.cpp
  constexpr double far_reach = ArtworkTileCache::kTileSize / 2.0;
  const auto costly = [scale](const auto& styles, const core::Rect& source, const core::Rect& visual) {
    const bool has_effects = std::ranges::any_of(styles, [](const auto& style) { return !style.effects.empty(); });
    if (!has_effects || std::max(visual.width, visual.height) * scale <= effect_size_limit) return false;
    if (!detail::effect_demand_modeled(styles)) return true;
    const double reach = std::max({source.x - visual.x, source.y - visual.y,
        visual.x + visual.width - source.x - source.width,
        visual.y + visual.height - source.y - source.height});
    return reach * scale > far_reach;
  };
  return std::ranges::any_of(scene.items, [&](const core::DrawItem& item) {
        return costly(item.style_program, item.transformed_bounds, item.visual_bounds);
      }) ||
      std::ranges::any_of(scene.paint_scopes, [&](const core::EvaluatedPaintScope& scope) {
        return costly(scope.filters, scope.input_bounds, scope.visual_bounds);
      });
}

void accumulate(SceneDrawMetrics& total, const SceneDrawMetrics& m) {
  total.items_visited += m.items_visited;
  total.draw_calls += m.draw_calls;
  total.duration_ms += m.duration_ms;
  total.image_uploads += m.image_uploads;
  total.image_upload_bytes += m.image_upload_bytes;
  total.image_cache_hits += m.image_cache_hits;
  accumulate_quality_failures(total, m);
  total.instance_records += m.instance_records;
  total.instance_batches += m.instance_batches;
  total.text_raster_cache_hits += m.text_raster_cache_hits;
  total.text_raster_cache_misses += m.text_raster_cache_misses;
  total.text_raster_cache_evictions += m.text_raster_cache_evictions;
  total.effect_cache_hits += m.effect_cache_hits;
  total.effect_cache_misses += m.effect_cache_misses;
  total.effect_cache_evictions += m.effect_cache_evictions;
  total.effect_surface_allocations += m.effect_surface_allocations;
  total.camera_lens_layers += m.camera_lens_layers;
  total.camera_lens_largest_bytes = std::max(total.camera_lens_largest_bytes, m.camera_lens_largest_bytes);
  total.camera_lens_reduced += m.camera_lens_reduced;
  total.camera_lens_fallbacks += m.camera_lens_fallbacks;
  total.material_sampled_pixels += m.material_sampled_pixels;
  total.path_resources_created += m.path_resources_created;
  total.path_resources_updated += m.path_resources_updated;
  total.material_tile_cache_hits += m.material_tile_cache_hits;
  total.material_tile_cache_misses += m.material_tile_cache_misses;
  total.gpu_readbacks += m.gpu_readbacks;
  total.text_raster_cache_bytes = m.text_raster_cache_bytes;
  total.effect_cache_bytes = m.effect_cache_bytes;
  total.material_tile_cache_bytes = m.material_tile_cache_bytes;
}

}  // namespace

std::size_t ArtworkTileCache::KeyHash::operator()(const Key& key) const noexcept {
  std::uint64_t hash = key.scale * 0x9E3779B97F4A7C15ULL;
  for (const std::uint64_t value : {key.device_scale, static_cast<std::uint64_t>(key.quality),
                                    static_cast<std::uint64_t>(key.x), static_cast<std::uint64_t>(key.y)})
    hash = (hash ^ value) * 0x100000001B3ULL + (hash >> 29U);
  return static_cast<std::size_t>(hash);
}

ArtworkTileCache::ArtworkTileCache(std::size_t byte_budget) : byte_budget_(byte_budget) {}
ArtworkTileCache::~ArtworkTileCache() = default;

void ArtworkTileCache::clear() noexcept {
  tiles_.clear();
  recency_.clear();
  bytes_ = 0;
}

void ArtworkTileCache::drop_failed_frame() noexcept {
  clear();
  if (last_view_) failed_scale_ = last_view_->scale;
}

void ArtworkTileCache::observe(const core::EvaluatedScene& scene, const Layer3DDrawProvider* layers) {
  const auto identity = layer_3d_presentation_identity(layers);
  if (identity != layer_identity_) {
    auto next=layer_3d_presentation_stamps(scene,layers);
    if (const auto dirty=layer_3d_presentation_damage(scene,layer_stamps_,next)) {
      for (auto& [key,tile]:tiles_) {
        (void)key;
        if (!tile.rendered || dirty->x>=tile.world.x+tile.world.width || tile.world.x>=dirty->x+dirty->width ||
            dirty->y>=tile.world.y+tile.world.height || tile.world.y>=dirty->y+dirty->height) continue;
        tile.pending=tile.pending ? core::united(*tile.pending,*dirty) : *dirty;
      }
    }
    layer_stamps_=std::move(next);layer_identity_=identity;
  }
  if (generation_ && scene.generation == *generation_ && scene.paint_identity == identity_) return;
  if (!scene_damage_continues(scene, generation_)) {
    clear();
  } else if (!scene.dirty_region->empty()) {
    const auto& dirty = *scene.dirty_region;
    for (auto& [key, tile] : tiles_) {
      if (!tile.rendered || dirty.x >= tile.world.x + tile.world.width ||
          tile.world.x >= dirty.x + dirty.width || dirty.y >= tile.world.y + tile.world.height ||
          tile.world.y >= dirty.y + dirty.height) continue;
      tile.pending = tile.pending ? core::united(*tile.pending, dirty) : dirty;
    }
  }
  generation_ = scene.generation;
  identity_ = scene.paint_identity;
}

bool ArtworkTileCache::eligible(const core::EvaluatedScene& scene) {
  if (eligible_generation_ && *eligible_generation_ == scene.generation && eligible_identity_ == scene.paint_identity)
    return eligible_;
  // Particle commands produce a whole-board GPU image per invocation. Replaying
  // them per tile can exhaust their bounded submission slots and cache holes.
  // Use the direct path until particle images can be shared across tile draws.
  const auto has_particles = [](const auto& program) {
    return std::ranges::any_of(program, [](const auto& command) {
      return command.operation == core::Layer3DPaintOperation::draw_particles;
    });
  };
  const bool particle_body = scene.layers_3d &&
      (has_particles(scene.layers_3d->outer_program) ||
       std::ranges::any_of(scene.layers_3d->layers, [&](const auto& layer) {
         return has_particles(layer.body_program);
       }));
  // Backdrop readers sample beyond their tile; Spatial cards blend against it. A
  // seamless board draws wrapped copies in tiles its items do not overlap.
  eligible_ = !particle_body && !scene.artboard_bounds.empty() && !detail::scene_has_seamless_board(scene) &&
      std::ranges::none_of(scene.items, [](const core::DrawItem& item) {
        return item.spatial_card || core::reads_effect_backdrop(item.style_program) ||
            stateful_effects(item.style_program);
      }) &&
      std::ranges::none_of(scene.paint_scopes, [](const core::EvaluatedPaintScope& scope) {
        return core::reads_effect_backdrop(scope.filters) || stateful_effects(scope.filters);
      });
  eligible_generation_ = scene.generation;
  eligible_identity_ = scene.paint_identity;
  return eligible_;
}

void ArtworkTileCache::evict(std::uint64_t frame) {
  while (bytes_ > byte_budget_ && !recency_.empty()) {
    const auto found = tiles_.find(recency_.back());
    if (found->second.used_frame == frame) break;  // everything left is on screen
    bytes_ -= found->second.bytes;
    tiles_.erase(found);
    recency_.pop_back();
  }
}

std::optional<SceneDrawMetrics> ArtworkTileCache::draw(
    SkCanvas& working, const core::EvaluatedScene& scene, const ArtworkTileView& view,
    const CanvasOverlay* overlay, const SceneDamage& damage,
    TextRasterCache* text_raster_cache, RetainedAppearanceCache* retained_appearance_cache,
    const RetainedScopeIdentities* scopes, const Layer3DDrawProvider* layers) {
  const bool scene_changed = previous_generation_ != scene.generation;
  previous_generation_ = scene.generation;
  // Pixel Preview draws its board from one export frame, not from artwork tiles.
  if ((overlay && (overlay->preview || overlay->pixel_preview)) || !eligible(scene)) return std::nullopt;
  const auto projection = core::make_canvas_projection(scene.artboard_bounds, view.logical_width,
      view.logical_height, view.device_scale, view.camera);
  const double scale = projection.scale * projection.device_scale;
  const Key view_key{std::bit_cast<std::uint64_t>(scale), std::bit_cast<std::uint64_t>(view.device_scale),
                     scene.quality, 0, 0};
  // Admit tiles only at a scale the previous frame also used, so a zoom gesture
  // never pays for tiles it discards on the next frame.
  const bool stable = last_view_ == view_key;
  last_view_ = view_key;
  if (!stable) return std::nullopt;
  if (failed_scale_) {
    if (*failed_scale_ == view_key.scale) return std::nullopt;
    failed_scale_.reset();
  }
  if (effects_render_per_tile(scene, scale)) return std::nullopt;
  if (const auto state = retained_overlay_state(overlay); state != overlay_) {
    clear();
    overlay_ = state;
  }
  const auto started = std::chrono::steady_clock::now();
  const double origin_x = std::round(projection.offset.x * projection.device_scale);
  const double origin_y = std::round(projection.offset.y * projection.device_scale);
  auto target = SkIRect::MakeWH(static_cast<int>(view.pixel_width), static_cast<int>(view.pixel_height));
  if (!damage.full_redraw) {
    if (!damage.region) return SceneDrawMetrics{};
    const auto& region = *damage.region;
    const auto first = projection.world_to_physical({region.x, region.y});
    const auto last = projection.world_to_physical({region.x + region.width, region.y + region.height});
    if (!target.intersect(SkRect::MakeLTRB(static_cast<float>(first.x), static_cast<float>(first.y),
            static_cast<float>(last.x), static_cast<float>(last.y)).roundOut()))
      return SceneDrawMetrics{};
  }
  constexpr double size = kTileSize;
  const double world_size = size / scale;
  const auto first_x = floor_div(target.left() - origin_x, size);
  const auto first_y = floor_div(target.top() - origin_y, size);
  const auto end_x = floor_div(target.right() - 1 - origin_x, size) + 1;
  const auto end_y = floor_div(target.bottom() - 1 - origin_y, size) + 1;
  const auto tile_world = [world_size](std::int64_t x, std::int64_t y) {
    return core::Rect{static_cast<double>(x) * world_size, static_cast<double>(y) * world_size,
                      world_size, world_size};
  };
  // The part of a tile that must be redrawn before it can be blitted.
  const auto redraw_area = [&](const Tile* tile, core::Rect world) -> std::optional<core::Rect> {
    if (!tile || !tile->rendered || tile->provisional) return world;
    if (!tile->pending) return std::nullopt;
    const auto& pending = *tile->pending;
    const double left = std::max(pending.x, world.x), top = std::max(pending.y, world.y);
    const double right = std::min(pending.x + pending.width, world.x + world.width);
    const double bottom = std::min(pending.y + pending.height, world.y + world.height);
    if (right <= left || bottom <= top) return std::nullopt;
    return core::Rect{left, top, right - left, bottom - top};
  };
  // Plan every tile redraw first. Each tile draws the items it overlaps, so an
  // item spanning several damaged tiles draws several times. When the scene
  // changed and tiles would draw more items than one direct draw of the damage,
  // draw directly; the damaged tiles keep their pending area for a later frame.
  // A pure view change (pan, settled zoom) always renders its missing tiles.
  struct Planned final { std::int64_t x{}, y{}; std::optional<SceneDamage> plan; };
  std::vector<Planned> planned;
  std::size_t tiled_items{};
  for (auto y = first_y; y < end_y; ++y) for (auto x = first_x; x < end_x; ++x) {
    Key key = view_key;
    key.x = x;
    key.y = y;
    const auto found = tiles_.find(key);
    auto& entry = planned.emplace_back(Planned{x, y, std::nullopt});
    const auto redraw = redraw_area(found == tiles_.end() ? nullptr : &found->second, tile_world(x, y));
    if (!redraw) continue;
    auto& plan = entry.plan.emplace();
    plan.full_redraw = false;
    plan.region = antialias_safe_damage(scene, *redraw, view.camera, view.logical_width,
                                        view.logical_height, view.device_scale);
    plan.items = items_intersecting_damage(scene, *plan.region);
    tiled_items += plan.items.size();
  }
  if (scene_changed) {
    // A direct draw clips away items outside the viewport cheaply: compare
    // against the items in the visible part of the damage only.
    const core::Rect visible{(target.left() - origin_x) / scale, (target.top() - origin_y) / scale,
                             target.width() / scale, target.height() / scale};
    if (tiled_items > items_intersecting_damage(scene, visible).size()) return std::nullopt;
  }
  ++frame_;
  SceneDrawMetrics metrics;
  bool drew{};
  // Tiles draw an item once per tile, so positional playback effect addresses
  // would be counted wrongly; the frame image itself is still retained.
  const PlaybackRenderSuspend positional_effects;
  for (auto& [x, y, plan] : planned) {
    Key key = view_key;
    key.x = x;
    key.y = y;
    auto [found, inserted] = tiles_.try_emplace(key);
    auto& tile = found->second;
    if (inserted) {
      recency_.push_front(key);
      tile.recency = recency_.begin();
      tile.world = tile_world(x, y);
    } else {
      recency_.splice(recency_.begin(), recency_, tile.recency);
    }
    tile.used_frame = frame_;
    if (!tile.surface) {
      tile.surface = make_tile(working, view.sample_count);
      if (!tile.surface) return std::nullopt;  // the caller redraws the damage directly
      tile.bytes = kTileBytes * (view.sample_count > 1 ? std::size_t(view.sample_count) + 1U : 1U);
      bytes_ += tile.bytes;
    }
    const double left = origin_x + static_cast<double>(x) * size;
    const double top = origin_y + static_cast<double>(y) * size;
    if (plan) {
      const SceneDrawOverrides overrides{.damage = &*plan, .same_frame = drew, .scopes = scopes, .layers_3d = layers};
      tile.image.reset();
      auto& canvas = *tile.surface->getCanvas();
      canvas.save();
      canvas.translate(static_cast<float>(-left), static_cast<float>(-top));
      const auto drawn = draw_evaluated_scene(canvas, scene, view.pixel_width, view.pixel_height,
          view.camera, view.logical_width, view.logical_height, view.device_scale,
          text_raster_cache, retained_appearance_cache, overlay, false, nullptr, &overrides);
      canvas.restore();
      accumulate(metrics, drawn);
      tile.rendered = true;
      tile.pending.reset();
      tile.provisional = has_transient_failures(drawn);
      drew = true;
      ++renders_;
    } else {
      ++reuses_;
    }
    if (!tile.image) tile.image = tile.surface->makeImageSnapshot();
    if (!tile.image) return std::nullopt;
    // Dynamic MSAA antialiases image edges even at whole-pixel positions, so a
    // drawImage blend keeps part of the previous frame along every tile seam.
    // Device-pixel clips are exact: fill the tile's own pixel rect instead.
    const auto translate = SkMatrix::Translate(static_cast<float>(left), static_cast<float>(top));
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    paint.setShader(tile.image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(), &translate));
    working.save();
    working.clipIRect(target);
    working.clipIRect(SkIRect::MakeXYWH(static_cast<int>(left), static_cast<int>(top), kTileSize, kTileSize));
    working.drawPaint(paint);
    working.restore();
    ++metrics.draw_calls;
  }
  evict(frame_);
  metrics.duration_ms = std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - started).count();
  return metrics;
}

}  // namespace vecto::renderer
