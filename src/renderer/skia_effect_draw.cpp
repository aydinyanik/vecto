#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "skia_threshold.hpp"
#include "skia_refinement_yield.hpp"
#include "skia_effect_cache_key.hpp"
#include "skia_fx_bake.hpp"
#include "skia_working_color.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scratch_surface.hpp"
#include "skia_path_field_parameter.hpp"
#include "skia_playback_cache.hpp"
#include "skia_histogram.hpp"
#include "skia_hsv_curves.hpp"
#include "skia_auto_gain.hpp"
#include "skia_shadows_highlights.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_ocio_effect.hpp"
#include "skia_invert_colors.hpp"
#include "skia_corner_pin.hpp"
#include "skia_resampling.hpp"
#include "skia_effect_bounds.hpp"
#include "skia_effect_demand.hpp"
#include "skia_effect_render_budget.hpp"
#include "skia_stage_surfaces.hpp"
#include "skia_effect_stage.hpp"
#include "skia_fx_graph_merge.hpp"
#include "skia_fx_graph_schedule.hpp"
#include "skia_light_spread.hpp"
#include "skia_light_caster.hpp"
#include "skia_lens_aperture.hpp"
#include "skia_morphology_light.hpp"
#include "skia_motion_exposure.hpp"
#include "skia_morphology_brightness.hpp"
#include "skia_spectral_refraction.hpp"
#include "skia_spectral_boundary.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_fx_reference.hpp"
#include "skia_fx_branch_cache.hpp"
#include "skia_graph_image_source.hpp"
#include "skia_material_texture.hpp"
#include "skia_blend_mode.hpp"
#include "skia_chromatic_aberration.hpp"
#include "skia_chromatic_backdrop.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_glow_convolution.hpp"
#include "skia_blend_color_sksl.hpp"
#include "skia_noise_mapping.hpp"
#include "skia_image_channel.hpp"
#include "skia_item_clip.hpp"
#include "skia_appearance_layer.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_effect_wrap.hpp"
#include "skia_lenia.hpp"
#include "skia_reaction_diffusion.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "vecto/core/projected_shadow.hpp"
#include "vecto/core/light_rays.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkBlendMode.h"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkMesh.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/core/SkShader.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <list>
#include <numbers>
#include <unordered_map>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>
#include <stdexcept>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {

constexpr int kMaximumEffectDimension = 4096;
constexpr std::size_t kEffectCacheBudget = 32U * 1024U * 1024U;
// A raster larger than the ordinary cache (an image, a combined layer, any object's stack
// at modest viewport zoom) shares the large pool with viewport artwork/Noise tiles. This
// is the pool's fixed allowance; large_effect_cache_budget() raises it with the GPU budget.
constexpr std::size_t kLargeInputCacheBudget =
    std::size_t{kMaximumEffectDimension} * kMaximumEffectDimension * 8U;

#include "skia_effect_cache.inc"



#include "skia_mask_bounds.inc"
#include "skia_color_adjustments.inc"
#include "skia_effect_fields.inc"
#include "skia_masking.inc"
#include "skia_projected_shadow.inc"
#include "skia_echo_draw.inc"
#include "skia_motion_blur_draw.inc"
#include "skia_temporal_shift.inc"
#include "skia_datamosh.inc"

sk_sp<SkImageFilter> directional_blur_filter(
    const core::EvaluatedEffect& effect, double raster_scale) {
  SkMatrix into_axis;
  into_axis.setRotate(static_cast<float>(-effect.directional_angle));
  SkMatrix from_axis;
  from_axis.setRotate(static_cast<float>(effect.directional_angle));
  const SkSamplingOptions sampling(SkFilterMode::kLinear);
  auto rotated = SkImageFilters::MatrixTransform(into_axis, sampling, nullptr);
  auto blurred = SkImageFilters::Blur(
      static_cast<float>(std::min(effect.directional_distance, 1.0e6 / 3.0) *
                         raster_scale),
      0.0F, std::move(rotated));
  return SkImageFilters::MatrixTransform(
      from_axis, sampling, std::move(blurred));
}

#include "skia_radial_blur.inc"

sk_sp<SkShader> path_blur_shader(
    const core::EvaluatedEffect& effect, core::Rect bounds,
    double raster_scale, const sk_sp<SkImage>& input_image) {
  if (effect.path_blur_segments.empty() ||
      (field_support(effect, "path_blur_distance", effect.path_blur_distance) <= 0.0 &&
       field_support(effect, "path_blur_radius", effect.path_blur_radius) <= 0.0) ||
      effect.path_blur_strength <= 0.0)
    return nullptr;
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    static constexpr char source[] = R"(
      uniform shader inputImage;
      uniform float4 segments[64];
      uniform float4 tangents[64];
      uniform int segmentCount;
      uniform shader distanceField;
      uniform shader radiusField;
      uniform int tapRadius;
      uniform float tapWeights[257];
      uniform float tangentBlendWidth;
      uniform float strength;
      half4 main(float2 p) {
        float blurDistance = distanceField.eval(p).r, blurRadius = radiusField.eval(p).r;
        float nearestDistance = 1e20;
        float2 nearestTangent = float2(1.0, 0.0);
        float2 tangentSum = float2(0.0);
        float tangentWeight = 0.0;
        float width = max(tangentBlendWidth, 0.001);
        for (int index = 0; index < 64; ++index) {
          if (index < segmentCount) {
            float2 a = segments[index].xy;
            float2 delta = segments[index].zw - a;
            float lengthSquared = max(dot(delta, delta), 1e-5);
            float along = clamp(dot(p - a, delta) / lengthSquared, 0.0, 1.0);
            float2 difference = p - (a + along * delta);
            float distance = sqrt(dot(difference, difference));
            float2 candidate = mix(tangents[index].xy,
                                   tangents[index].zw, along);
            float candidateSquared = dot(candidate, candidate);
            candidate = candidateSquared > 1e-12
                ? candidate * inversesqrt(candidateSquared)
                : tangents[index].xy;
            if (distance < nearestDistance) {
              if (nearestDistance < 1e19) {
                float rescale = exp(-(nearestDistance - distance) / width);
                tangentSum *= rescale;
                tangentWeight *= rescale;
              }
              nearestDistance = distance;
              nearestTangent = candidate;
            }
            float weight = exp(-(distance - nearestDistance) / width);
            tangentSum += candidate * weight;
            tangentWeight += weight;
          }
        }
        float2 average = tangentWeight > 0.0
            ? tangentSum / tangentWeight : nearestTangent;
        float averageSquared = dot(average, average);
        float2 tangent = averageSquared > 1e-12
            ? average * inversesqrt(averageSquared) : nearestTangent;
        half4 original = inputImage.eval(p);
        if (strength <= 0.0001) return original;
        float4 accumulated = float4(0.0);
        float totalWeight = 0.0;
        for (int tap = -128; tap <= 128; ++tap) {
          if (tap >= -tapRadius && tap <= tapRadius) {
            float position = tapRadius > 0
                ? float(tap) / float(tapRadius) : 0.0;
            float weight = tapWeights[tap + 128];
            accumulated += inputImage.eval(
                p + tangent * (blurDistance + position * blurRadius)) * weight;
            totalWeight += weight;
          }
        }
        return mix(original, accumulated / max(totalWeight, 1e-5), half(strength));
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Path Blur shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime || !input_image) return nullptr;

  std::array<float, 64U * 4U> segments{};
  std::array<float, 64U * 4U> tangents{};
  const std::size_t count = std::min<std::size_t>(64U, effect.path_blur_segments.size());
  for (std::size_t index = 0; index < count; ++index) {
    const auto& segment = effect.path_blur_segments[index];
    segments[index * 4U] = static_cast<float>((segment.from.x - bounds.x) * raster_scale);
    segments[index * 4U + 1U] = static_cast<float>((segment.from.y - bounds.y) * raster_scale);
    segments[index * 4U + 2U] = static_cast<float>((segment.to.x - bounds.x) * raster_scale);
    segments[index * 4U + 3U] = static_cast<float>((segment.to.y - bounds.y) * raster_scale);
    tangents[index * 4U] = static_cast<float>(segment.tangent_from.x);
    tangents[index * 4U + 1U] = static_cast<float>(segment.tangent_from.y);
    tangents[index * 4U + 2U] = static_cast<float>(segment.tangent_to.x);
    tangents[index * 4U + 3U] = static_cast<float>(segment.tangent_to.y);
  }
  SkRuntimeEffectBuilder builder(runtime);
  builder.uniform("segments").set(segments.data(), static_cast<int>(segments.size()));
  builder.uniform("tangents").set(tangents.data(), static_cast<int>(tangents.size()));
  builder.uniform("segmentCount") = static_cast<int>(count);
  builder.child("distanceField") = effect_parameter(effect, "path_blur_distance", effect.path_blur_distance, bounds, raster_scale, raster_scale);
  const double raster_radius =
      std::min(field_support(effect, "path_blur_radius", effect.path_blur_radius), 1.0e6) * raster_scale;
  builder.child("radiusField") = effect_parameter(effect, "path_blur_radius", effect.path_blur_radius, bounds, raster_scale, raster_scale);
  const int tap_radius = raster_radius <= 0.0 ? 0 :
      std::clamp(static_cast<int>(std::ceil(raster_radius / 2.0)), 1,
                 static_cast<int>(effect.path_blur_tap_radius_limit));
  std::array<float, 257> tap_weights{};
  for (int tap = -tap_radius; tap <= tap_radius; ++tap) {
    const double position = tap_radius > 0
        ? static_cast<double>(tap) / tap_radius : 0.0;
    // A near-zero edge weight avoids the repeated hard silhouettes produced
    // by a sparse triangular kernel at large radii.
    tap_weights[static_cast<std::size_t>(tap + 128)] =
        static_cast<float>(std::exp(-4.5 * position * position));
  }
  builder.uniform("tapRadius") = tap_radius;
  builder.uniform("tapWeights").set(
      tap_weights.data(), static_cast<int>(tap_weights.size()));
  builder.uniform("tangentBlendWidth") = static_cast<float>(
      std::clamp(raster_radius * 0.15, 2.0, 24.0));
  builder.uniform("strength") = static_cast<float>(effect.path_blur_strength);
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  return builder.makeShader();
}

sk_sp<SkImageFilter> alpha_filter(sk_sp<SkImageFilter> input = nullptr) {
  const float alpha_matrix[20] = {
      0, 0, 0, 1, 0,
      0, 0, 0, 1, 0,
      0, 0, 0, 1, 0,
      0, 0, 0, 1, 0};
  return SkImageFilters::ColorFilter(
      SkColorFilters::Matrix(alpha_matrix), std::move(input));
}

#include "skia_light_effect_fields.inc"
#include "skia_blur_color.inc"
#include "skia_lens_blur.inc"

sk_sp<SkImageFilter> light_filter(const core::EvaluatedEffect& effect,
                                  double raster_scale, const sk_sp<SkImage>& spread_mask,
                                  sk_sp<SkImageFilter> caster_blur) {
  auto color = effect.shadow_color;
  color.alpha *= effect.shadow_opacity;
  // A caster frame (skia_light_caster.hpp) already holds the spread, blurred shadow.
  auto colored_blur = std::move(caster_blur);
  if (!colored_blur) {
    auto source_mask = spread_mask ? SkImageFilters::Image(spread_mask, SkSamplingOptions{}) : alpha_filter();
    colored_blur = light_shadow_filter(effect, raster_scale, std::move(source_mask));
  }

  if (effect.type == core::EffectType::drop_shadow ||
      effect.type == core::EffectType::outer_glow) {
    return colored_blur;
  }

  // DstOut extracts the interior edge not covered by the shifted/blurred
  // source alpha. The returned tint is composited by the shared blend stage.
  auto edge = SkImageFilters::Blend(SkBlendMode::kDstOut,
                                    alpha_filter(), std::move(colored_blur));
  return SkImageFilters::ColorFilter(
      SkColorFilters::Blend(sk_color(color), nullptr, SkBlendMode::kSrcIn), std::move(edge));
}

void apply_entry_paint(const core::EvaluatedAppearanceEntry& entry,
                       const core::DrawItem& item, SkCanvas& canvas,
                       SkPaint& paint, core::EvaluationQuality quality,
                       SceneDrawMetrics& metrics) {
  paint.setAntiAlias(artwork_antialias());
  apply_material_paint(entry, item, canvas, paint, quality, metrics);
  apply_blend_mode(paint, entry.blend_mode);
  paint.setAlphaf(paint.getAlphaf() * static_cast<float>((item.stale ? 0.55 : 1.0) * entry.opacity));
  if (entry.kind == core::AppearanceEntryKind::stroke) {
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<SkScalar>(entry.stroke_width *
        (entry.stroke_alignment == core::StrokeAlignment::center ? 1.0 : 2.0)));
    paint.setStrokeCap(sk_stroke_cap(entry.stroke_cap));
    paint.setStrokeJoin(sk_stroke_join(entry.stroke_join));
    paint.setStrokeMiter(static_cast<SkScalar>(entry.miter_limit));
    if (!entry.dash_pattern.empty()) {
      std::vector<SkScalar> intervals;
      for (const auto value : entry.dash_pattern) intervals.push_back(static_cast<SkScalar>(value));
      if ((intervals.size() & 1U) != 0U) {
        const std::size_t count = intervals.size();
        for (std::size_t index = 0; index < count; ++index) {
          const auto value = intervals[index];
          intervals.push_back(value);
        }
      }
      paint.setPathEffect(SkDashPathEffect::Make(
          SkSpan<const SkScalar>(intervals.data(), intervals.size()),
          static_cast<SkScalar>(entry.dash_offset)));
    } else paint.setPathEffect(nullptr);
  } else {
    paint.setStyle(SkPaint::kFill_Style);
    paint.setPathEffect(nullptr);
  }
}

}  // namespace

#include "skia_lens_preview.inc"
#include "skia_kaleidoscope.inc"
#include "skia_fragment_shift.inc"
#include "skia_databend.inc"
#include "skia_pixel_sort.inc"
#include "skia_transform_effect.inc"
#include "skia_channel_shuffle.inc"
#include "skia_unmultiply.inc"
#include "skia_gradient_map.inc"
#include "skia_normal_map.inc"
#include "skia_surface_map.inc"
#include "skia_contour_lines.inc"
#include "skia_morphology.inc"
#include "skia_bevel.inc"
#include "skia_exponential_glow.inc"
#include "skia_light_highlights.inc"
#include "skia_bloom.inc"
#include "skia_halation.inc"
#include "skia_light_composite.inc"
#include "skia_streaks.inc"
#include "skia_light_rays.inc"

void warm_color_adjustments() {
  if (!float_adjustment_effect()) throw std::runtime_error("Floating color adjustment shader unavailable");
}

bool has_live_effects(const core::DrawItem& item) noexcept {
  for (const auto& style : item.style_program) {
    if (std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
          return effect.branch_output || effect_is_active(effect);
        })) return true;
  }
  return false;
}

// The effect window spans the canvas plus a third of it (visible_effect_window), so a canvas wider
// than three quarters of the ordinary limit must be allowed that window, or a full-frame effect on a
// 4K output loses device resolution and Final output refuses the frame.
static int maximum_effect_dimension(SkCanvas& target) {
  const auto canvas = target.getBaseLayerSize();
  const int window = static_cast<int>(std::ceil(std::max(canvas.width(), canvas.height()) / .75)) + 8;
  int maximum = std::max(kMaximumEffectDimension, window);
  if (auto* context = target.recordingContext()) maximum = std::min(maximum, context->maxRenderTargetSize());
  return maximum;
}

// The stack's per-filter stage. The body, including its bevel and shader fragments,
// reads the context under the names the stack loop used for them.
void run_effect_stage(const EffectStageContext& context, const core::EvaluatedEffect& effect,
                      const sk_sp<SkImage>& analysis, GraphSideImages graph_sides) {
  auto& target = context.target;
  auto& metrics = context.metrics;
  // A Final refinement goes to the GPU one stage at a time; input abandons the rest of the frame
  // (skia_refinement_yield.hpp). The raster then stays incomplete and is not kept.
  if (!refinement_yield(core::effect_type_name(effect.type).data())) {
    ++metrics.provisional_effect_stages;
    return;
  }
  const auto& item = context.item;
  const auto& style = context.style;
  const auto& base = context.base;
  const auto quality = context.quality;
  const auto* scope_sources = context.scope_sources;
  const auto& source_bounds = context.source_bounds;
  auto& bounds = context.bounds;
  auto& raster_scale = context.raster_scale;
  auto& width = context.width;
  auto& height = context.height;
  auto& current = context.current;
  auto& stage_surfaces = context.stage_surfaces;
  auto& histogram = context.histogram;
  auto& pin_rasters = context.pin_rasters;
  const auto& backdrop = context.backdrop;
  const auto& reached_artwork = context.reached_artwork;
  const auto effect_pass = context.effect_pass;
  const auto& draw_entries = context.draw_entries;
  const auto& mask_stack = context.mask_stack;
  const auto& dirt_stage_output = context.dirt_stage_output;
  const auto use_raster = [&](const EffectRaster& r) {
    bounds = r.bounds;
    raster_scale = r.scale;
    width = r.width;
    height = r.height;
  };

  do {
  const auto stage_input = current->makeImageSnapshot();
  histogram.sample(target, effect.effect, stage_input, metrics);
  if (!effect_is_active(effect)) continue;
  if (effect.type == core::EffectType::fx_baker) {
    // The stored upstream result replaces the stack so far (its entries were bypassed).
    if (!draw_fx_bake_stage(*current, *effect.baked, bounds, raster_scale, metrics)) ++metrics.effect_surface_failures;
    continue;
  }
  if (pin_rasters.active() && effect.type == core::EffectType::corner_pin) {
    auto warped = draw_corner_pin_input_stage(target, pin_rasters, effect, stage_input, metrics);
    if (!warped) continue;  // the check after the program falls back to the unfiltered input
    current = std::move(warped); use_raster(pin_rasters.rasters[pin_rasters.next]);
    continue;
  }
  auto next = stage_surfaces.acquire(width, height);
  if (!next) {
    ++metrics.effect_surface_failures;
    continue;  // last valid stage remains visible
  }
  ++metrics.effect_stages;
  next->getCanvas()->clear(SK_ColorTRANSPARENT);
  prepare_path_field_parameters(*next, effect, raster_scale, quality, metrics);
  if (effect.type == core::EffectType::motion_blur) {
    if (!draw_color_blur_stage(*next, effect, stage_input, bounds, source_bounds,
                              raster_scale, quality, metrics)) {
      ++metrics.effect_surface_failures; continue;
    }
    apply_effect_opacity(*next, stage_input, effect, bounds, raster_scale);
    current = std::move(next);
    continue;
  }
  if (core::object_graph_source_effect(effect.type)) {
    // Rasterize and Object Image draw their source in place of their (empty) input.
    if (!draw_graph_image_source(*next, effect, bounds, raster_scale, metrics)) {
      ++metrics.effect_surface_failures; continue;
    }
    apply_effect_opacity(*next, stage_input, effect, bounds, raster_scale);
    current = std::move(next);
    continue;
  }
  if (effect.type == core::EffectType::combine_channels) {
    // One draw packs a channel of each input (procedural-materials.md 4.1).
    if (!draw_combine_channels(*next, effect, stage_input, graph_sides)) {
      ++metrics.effect_surface_failures; continue;
    }
    current = std::move(next);
    continue;
  }
  if (effect.type == core::EffectType::echo) {
    draw_echo_stage(*next->getCanvas(), effect, current->makeImageSnapshot(),
                    bounds, raster_scale, quality, metrics);
    apply_effect_opacity(*next, stage_input, effect, bounds, raster_scale);
    current = std::move(next);
    continue;
  }
#include "skia_bevel_stage.inc"
  SkPaint filter_paint;
  if (!core::is_radiance_effect(effect.type) && effect.type != core::EffectType::projected_shadow &&
      effect.type != core::EffectType::stroke &&
      core::effect_category(effect.type) == core::EffectCategory::light_and_shadow) {
    sk_sp<SkImage> spread;
    sk_sp<SkImageFilter> caster_blur;
    // Field-driven stages sample per pixel, and wrapped or pinned rasters have their own frames.
    const auto caster_frame = effect.parameter_maps.empty() && !context.wrap && !pin_rasters.active()
        ? light_caster_frame(effect, bounds, raster_scale, context.caster_bounds) : std::nullopt;
    if (caster_frame) {
      caster_blur = light_caster_blur(target, *caster_frame, effect, stage_input, bounds,
                                      context.draw_caster, metrics);
      if (!caster_blur) continue;
    } else if (effect.parameter_maps.empty() && effect.spread_radius > 0) {
      const auto radius = effect_parameter(effect, "spread_radius", effect.spread_radius, bounds, raster_scale, raster_scale);
      const bool inner = effect.type == core::EffectType::inner_shadow || effect.type == core::EffectType::inner_glow;
      spread = spread_light_alpha(*next, stage_input, radius, inner, metrics);
      if (!spread) continue;
    }
    filter_paint.setImageFilter(light_filter(effect, raster_scale, spread, std::move(caster_blur)));
  } else if (!core::is_ocio_effect(effect.type) && effect.type != core::EffectType::color_replace && effect.type != core::EffectType::color_overlay && effect.type != core::EffectType::shadows_highlights && effect.type != core::EffectType::temperature_tint && effect.type != core::EffectType::color_palette && effect.type != core::EffectType::channel_shuffle && effect.type != core::EffectType::unmultiply && effect.type != core::EffectType::gradient_map && effect.type != core::EffectType::posterize && effect.type != core::EffectType::threshold && effect.type != core::EffectType::invert_colors && effect.type != core::EffectType::auto_gain && effect.type != core::EffectType::hsv_curves &&
             core::effect_category(effect.type) == core::EffectCategory::color) {
    filter_paint.setColorFilter(adjustment_filter(effect));
  }
  if (effect.type == core::EffectType::spectral_refraction) {
    if (!draw_spectral_refraction(*next, stage_input, item, effect, bounds, raster_scale, quality, scope_sources ? scope_sources->spectral_boundary : nullptr)) {
      ++metrics.effect_surface_failures; continue;
    }
  } else {
#include "skia_effect_shader_stage.inc"
  }
  const bool light_stage = core::effect_category(effect.type) ==
      core::EffectCategory::light_and_shadow || effect.type == core::EffectType::light_wrap;
  if (!effect.hsv_preview && !(effect.type == core::EffectType::fx_reference && effect.effect_only) && !(light_stage && effect.effect_only) && !lens_flare_replaces_input(effect) && effect.type != core::EffectType::film_grain && effect.type != core::EffectType::noise && effect.type != core::EffectType::contour_lines &&
      (light_stage || effect.type == core::EffectType::fx_reference || effect.blend_mode != core::BlendMode::normal)) {
    auto composite = effect_surface(target, working_surface_info(width, height));
    if (composite) {
      ++metrics.effect_surface_allocations;
      composite->getCanvas()->clear(SK_ColorTRANSPARENT);
      const bool behind = effect.type == core::EffectType::drop_shadow ||
                          effect.type == core::EffectType::projected_shadow ||
                          effect.type == core::EffectType::outer_glow || effect.type == core::EffectType::exponential_glow ||
                          stroke_fx_behind(effect);
      if (!behind)
        composite->getCanvas()->drawImage(stage_input, 0.0F, 0.0F,
                                           SkSamplingOptions{}, nullptr);
      // Filters rework the layer's own pixels; effects that add new light or
      // content (shadows, glows, strokes, flares, references) composite as a
      // separate layer would.
      const bool same_layer = !behind && !light_stage &&
          core::effect_category(effect.type) != core::EffectCategory::light_and_shadow &&
          effect.type != core::EffectType::fx_reference &&
          effect.type != core::EffectType::lens_flare &&
          effect.type != core::EffectType::speed_lines;
      SkPaint blend_paint;
      if (same_layer)
        blend_paint.setBlender(same_layer_blend_mode_blender(effect.blend_mode));
      else
        apply_light_blend(blend_paint, effect);
      composite->getCanvas()->drawImage(next->makeImageSnapshot(), 0.0F, 0.0F,
                                         SkSamplingOptions{}, &blend_paint);
      if (behind)
        composite->getCanvas()->drawImage(stage_input, 0.0F, 0.0F,
                                           SkSamplingOptions{}, nullptr);
      current = std::move(composite);
      ++metrics.draw_calls;
    } else {
      ++metrics.effect_surface_failures;
      current = std::move(next);
    }
  } else {
    stage_surfaces.replace(current, std::move(next));
  }
  if (!effect.hsv_preview) apply_effect_opacity(*current, stage_input, effect, bounds, raster_scale);
  if (core::effect_category(effect.type) != core::EffectCategory::blur) ++metrics.draw_calls;
  } while (false);
}

static bool draw_live_effect_region(SkCanvas& target, const core::DrawItem& item,
                           core::EvaluationQuality quality,
                           SceneDrawMetrics& metrics, bool force_raster,
                           const std::function<void(SkCanvas&)>& supplied_input,
                           std::shared_ptr<const std::uint8_t> input_identity,
                           std::size_t input_index, const core::Rect* tile_bounds, bool source_grid,
                           const EffectScopeSources* scope_sources, EffectWrap* wrap) {
  auto draw_input = supplied_input;
  if (item.filter_input) input_identity = item.filter_input->paint_identity;
  if (item.filter_input) draw_input = [&](SkCanvas& canvas) {
    core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
    const auto drawn = draw_evaluated_scene(canvas, *item.filter_input, 1, 1, {}, 1, 1, 1,
        nullptr, nullptr, nullptr, false, &projection);
    accumulate_quality_failures(metrics, drawn);
  };
  if ((!item.path && !draw_input) || (!force_raster && !has_live_effects(item))) return false;
  const bool optional_batch = force_raster && supplied_input && !has_live_effects(item);
  const bool reaction_contours = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& fx) {
      return effect_is_active(fx) && core::is_grid_simulation(fx.type);
    });
  });
  const bool filtered_effect = reaction_contours || source_grid || has_edge_smoothing(item) || std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& fx) {
      return effect_is_active(fx) && (fx.type == core::EffectType::contour_lines ||
          (fx.type == core::EffectType::bevel_emboss &&
           (fx.bevel.technique != core::BevelTechnique::chisel_hard || fx.bevel.soften > 0)));
    });
  });
  const bool temporal_motion = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& fx) { return fx.temporal_ready && !fx.temporal_motion.empty(); });
  });
  auto sampling = optional_batch || filtered_effect || temporal_motion ? SkSamplingOptions(SkFilterMode::kLinear) : SkSamplingOptions{};
  const auto source_bounds = item.path ? item.path->bounds : item.local_bounds;
  auto bounds = tile_bounds ? *tile_bounds : mask_processing_bounds(item, local_effect_bounds(item));
  // Inside a Pattern, wrapping FX run over the whole tile and the reach around it.
  if (wrap && !wrap->active()) wrap = nullptr;
  if (wrap) bounds = wrap->raster_bounds(bounds);
  const auto spectral_region = tile_bounds ? std::nullopt : spectral_viewport_bounds(target, item, bounds, scope_sources && bool(scope_sources->spectral_boundary));
  if (spectral_region) { bounds = *spectral_region; sampling = SkSamplingOptions(SkFilterMode::kLinear); }
  if (bounds.empty()) return true;
  const auto device = target.getLocalToDeviceAs3x3();
  const double device_scale = std::max(1.0e-3, std::max<double>(
      std::hypot(device.getScaleX(), device.getSkewY()),
      std::hypot(device.getSkewX(), device.getScaleY())));
  double raster_scale = device_scale;
  const bool pointwise_color = has_live_effects(item) && std::ranges::all_of(item.style_program, [](const auto& style) {
    return std::ranges::all_of(style.effects, [](const auto& fx) {
      return !fx.branch_output && (!effect_is_active(fx) || pointwise_color_effect(fx.type));
    });
  });
  // Dither places its pattern per device pixel: at another resolution it looks
  // different, so dragging, release and Final would each show another pattern.
  // Reaction contours also retain device resolution while scrubbing: changing
  // their simulation grid between interactive and final tiers changes the shape.
  const bool device_pattern = reaction_contours || pointwise_color || source_grid || spectral_region || std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& fx) {
      return fx.type == core::EffectType::dither && effect_is_active(fx);
    });
  });
  if (!device_pattern && quality == core::EvaluationQuality::interactive) raster_scale *= 0.5;
  else if (!device_pattern && quality == core::EvaluationQuality::final) raster_scale *= 1.25;
  // Corner Pins read their own input rasters at the warp's density (below); otherwise (FX groups,
  // masks, tiles, inspection) the shared raster takes their magnification within its budget.
  const bool pin_inputs = corner_pin_input_rasters_apply(item, tile_bounds || optional_batch || source_grid);
  if (!pin_inputs) raster_scale = corner_pin_raster_scale(item, bounds, raster_scale);
  raster_scale = transform_raster_scale(item, bounds, raster_scale);
  raster_scale = edge_smoothing_raster_scale(item, bounds, quality, raster_scale);
  // Depth of Field computes its layered scene from the image: it gets the depth Image's own
  // raster over its whole bounds, never a view-dependent scale or window (see focus_blur_scene_scale).
  const double focus_blur_scale = focus_blur_scene_scale(item);
  if (focus_blur_scale > 0.0) {
    raster_scale = focus_blur_scale;
    sampling = SkSamplingOptions(SkFilterMode::kLinear);  // usually enlarged to the device
  }
  // A Material on the canvas (MAT-013) renders its graph once at its Output Size texture over
  // its whole frame; the cache keeps it for every zoom and pan. Interactive frames and the
  // playback range fill render as large as the view needs, at most Output Size.
  const double texture_scale = tile_bounds || optional_batch || spectral_region || focus_blur_scale > 0.0
      ? 0.0 : material_texture_scale(item);
  const bool material_texture = texture_scale > 0.0 && quality != core::EvaluationQuality::interactive &&
      !playback_fill_render_active();
  if (material_texture) {
    raster_scale = texture_scale;
    quality = core::EvaluationQuality::final;  // what a render exports; Preview frames share it
  } else if (texture_scale > 0.0) {
    raster_scale = std::min(raster_scale, texture_scale);
  }
#include "skia_noise_tiles.inc"
  bounds = core::padded(bounds, 2.0 / raster_scale);
  // Anchor every FX raster to the object's texel grid, including its allocated extent.
  // The grid must not move with the stack's total bounds: FX below a stage (or a
  // camera pan) would otherwise shift what the stage samples, and iterated FX such as
  // repeating groups magnify that shift into a different result.
  const auto anchor = [&](core::Rect value) {
    // A Material texture keeps the board's texel grid whatever the view's phase.
    if (material_texture || !pointwise_color || !device.isScaleTranslate() || device.getScaleX() != raster_scale ||
        device.getScaleY() != raster_scale)
      return anchored_raster_bounds(item, value, raster_scale);
    // Color-only FX must not up/downsample an aligned image. Include the device
    // phase when snapping so odd image sizes and half-unit owners align too.
    const double x = device.getTranslateX() / raster_scale, y = device.getTranslateY() / raster_scale;
    value.x += x; value.y += y;
    value = anchored_raster_bounds(item, value, raster_scale);
    value.x -= x; value.y -= y;
    return value;
  };
  bounds = anchor(bounds);
  int maximum_dimension = maximum_effect_dimension(target);
  // A Material texture is never windowed to the view: only the GPU's largest surface bounds it.
  if (auto* context = material_texture ? target.recordingContext() : nullptr)
    maximum_dimension = std::max(maximum_dimension, context->maxRenderTargetSize());
  const auto unwindowed_bounds = bounds;  // light stages read their caster beyond a window
  const bool windowed = focus_blur_scale <= 0.0 && !material_texture &&
      std::max(bounds.width, bounds.height) * std::max(raster_scale, device_scale) > maximum_dimension;
  if (windowed) {
    // Two texels inside the limit: anchoring the window to the texel grid adds up to one. A window of
    // exactly the limit came out one texel over it in a quarter of the Preview rasters, and the clamp
    // below then rendered the whole raster at 0.9993 of the device scale with linear sampling.
    bounds = oversized_effect_bounds(item, bounds, target, 1 / raster_scale,
        (maximum_dimension - 2) / std::max(raster_scale, device_scale), drawing_effect_source());
  }
  if (windowed && bounds.empty()) return true; // nothing of the effect reaches this canvas
  if (windowed) bounds = anchor(bounds);
  int width = std::max(1, static_cast<int>(std::round(bounds.width * raster_scale)));
  int height = std::max(1, static_cast<int>(std::round(bounds.height * raster_scale)));
  if (width > maximum_dimension || height > maximum_dimension) {
    // Re-anchoring at the reduced scale may add up to one texel on each side.
    const double limit = double(maximum_dimension - 2);
    const double reduction = std::min(limit / width, limit / height);
    // Trimming only the Final supersampling margin keeps device resolution: not a fallback.
    const double required = std::min(raster_scale, device_scale);
    raster_scale *= reduction;
    bounds = anchor(bounds);
    width = std::max(1, static_cast<int>(std::round(bounds.width * raster_scale)));
    height = std::max(1, static_cast<int>(std::round(bounds.height * raster_scale)));
    if (raster_scale < required) ++metrics.effect_oversized_clamps;
  }
  // A raster at another density than the device must be filtered. Reduced (Final)
  // rasters: nearest sampling drops every fifth texel at 1.25x and turns smooth
  // falloffs such as wide glows into a periodic staircase. Enlarged (interactive or
  // budget-reduced) rasters: nearest sampling turns smooth edges into stair steps.
  if (raster_scale != device_scale) sampling = SkSamplingOptions(SkFilterMode::kLinear);
  if (material_texture) sampling = material_texture_sampling(raster_scale, device_scale);
  metrics.effect_raster_scale = raster_scale;
  metrics.effect_filtered_sampling = sampling.filter != SkFilterMode::kNearest || sampling.useCubic;
  const auto backend = backend_identity(target);
  const bool scene_aligned_masks = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& e) { return (e.type == core::EffectType::mask || e.type == core::EffectType::fx_reference) && e.enabled; });
  });
  const auto grain_mapping_transform = scene_aligned_masks ? item.world_matrix : film_grain_canvas_mapping_transform(item);
  const auto destination = SkRect::MakeXYWH(
      static_cast<float>(bounds.x), static_cast<float>(bounds.y),
      static_cast<float>(bounds.width), static_cast<float>(bounds.height));
  const auto bits = [](double value) { return std::to_string(std::bit_cast<std::uint64_t>(value)); };
  // A Material the playback cache draws for a view (not its canvas texture) is one raster of
  // its whole frame. Tile repeats draw that same raster once per tile, and every view zoomed
  // in past Output Size draws it at Output Size: addressed by position and view, each of them
  // rendered and kept its own identical copy.
  const bool material_raster = texture_scale > 0.0 && !material_texture && !windowed;
  const bool output_size_raster = material_raster && raster_scale == texture_scale;
  const auto address = optional_batch || tile_bounds || spectral_region || material_raster
      ? std::string(tile_bounds ? "noise:" : spectral_region ? "spectral:" : material_raster ? "material:" : "artwork:") +
      item.owner.text() + ":" + std::to_string(input_index) + ":" +
      bits(bounds.x) + ":" + bits(bounds.y) + ":" + bits(bounds.width) + ":" + bits(bounds.height) + ":" + bits(raster_scale) : "";
  // A windowed raster holds only the part of the effect around the view. After a pan to
  // another part it has the same position, zoom and size, and is still another image.
  const auto window = windowed
      ? ":window:" + bits(bounds.x) + ":" + bits(bounds.y) + ":" + bits(bounds.width) + ":" + bits(bounds.height)
      : std::string{};
  PlaybackEffect playback(width, height, address, false, output_size_raster, window);
  // The canvas texture stays out of the playback cache by design; the range fill draws this frame for it.
  if (material_texture) playback.leave_to_fill();
  const bool backdrop_dependent = core::reads_effect_backdrop(item.style_program);
  // A running Live grid simulation changes with every canvas frame: never reuse an
  // earlier result, including one an output render cached for the same settings.
  const bool live_reaction = progressive_draw_active() && std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const auto& fx) { return reaction_diffusion_running_live(fx); });
  });
  HistogramProbe histogram(item, quality, bounds, raster_scale, grain_mapping_transform, input_identity, input_index);
  const bool inspect_input = effect_input_sampling() || histogram.needed() || (draw_input && HistogramRenderScope::inspecting());
  if (!playback.active() && !inspect_input && destination.isFinite() && target.quickReject(destination)) return true;
  // A Material texture stays out of the playback cache: it keeps composed frames, not textures.
  if (SkRect source; auto image = backdrop_dependent || live_reaction || inspect_input || material_texture
          ? nullptr : playback.find(&source)) {
    target.drawImageRect(image, source, destination, sampling, nullptr, SkCanvas::kStrict_SrcRectConstraint);
    ++metrics.effect_cache_hits; ++metrics.draw_calls; return true;
  }
  auto& cache = effect_cache();
  const auto provisional_before = metrics.provisional_effect_stages;
  const auto failures_before = metrics.effect_surface_failures;
  const auto image_failures_before = metrics.image_surface_failures;
  const bool refine_before = metrics.paint_refine_pending;
  std::vector<std::weak_ptr<const core::EvaluatedScene>> mask_source_keys;
  for (const auto& style : item.style_program) for (const auto& effect : style.effects) {
    for (const auto member : kEffectSceneMembers) {
      if (const auto& scene = effect.*member) {
        mask_source_keys.push_back(scene);
      }
    }
    for (const auto& occluder : effect.lens_flare_occluder_scenes) mask_source_keys.push_back(occluder);
  }
  sk_sp<SkSurface> current;
  if (optional_batch) {
    const auto spare = std::ranges::find_if(cache.spare_surfaces, [&](const auto& candidate) {
      return candidate.first == backend && candidate.second->width() == width && candidate.second->height() == height &&
          candidate.second->imageInfo().colorType() == working_surface_info(1, 1).colorType();
    });
    if (spare != cache.spare_surfaces.end()) { current = std::move(spare->second); cache.spare_surfaces.erase(spare); }
  }
  const auto wrap_identity = wrap ? wrap->identity() : seamless_paint_identity(item);
  const auto key = effect_lookup_key(item, bool(draw_input), input_index, quality, bounds, raster_scale,
      backend, grain_mapping_transform, core::active_blend_mode_space(), wrap_identity);
  const EffectLookup lookup{item, bool(draw_input), input_identity, input_index, quality, bounds,
      grain_mapping_transform, raster_scale, backend, wrap_identity, core::active_blend_mode_space(),
      full_precision_active(), image_previews_allowed(), mask_source_keys};
  const auto matches = [&](const CachedEffect& entry) {
    return !entry.stage_prefix && effect_mismatch(entry, lookup) == kEffectFields.size();
  };
  auto cached = EffectEntries::iterator{};
  bool found{};
  if (!backdrop_dependent && !live_reaction)
    for (auto [first, last] = cache.index.equal_range(key); first != last && !found; ++first)
      if (matches(*first->second)) { cached = first->second; found = true; }
  if (!inspect_input && found && cached->image) {
    if (!material_texture) playback.retain(cached->image);
    cached->sequence = ++cache.sequence;
    auto& pool = cache.pool(*cached);
    pool.splice(pool.begin(), pool, cached);
    const SkRect source = SkRect::MakeWH(
        static_cast<float>(cached->image->width()),
        static_cast<float>(cached->image->height()));
    target.drawImageRect(cached->image, source, destination, sampling, nullptr,
                         SkCanvas::kStrict_SrcRectConstraint);
    ++metrics.effect_cache_hits; ++metrics.draw_calls;
    metrics.effect_cache_entries = cache.size();
    metrics.effect_cache_bytes = cache.bytes;
    return true;
  }
  // A moved view renders its missing rasters over several frames (EffectRenderBudget). A
  // raster left out draws nothing and marks the frame provisional, so no cache keeps it.
  // Rasters that are never cached must be rendered by the final pass in any case: they
  // neither use the budget up nor count as progress.
  auto* budget = effect_render_budget();
  const bool cacheable_raster = !backdrop_dependent && !live_reaction && !inspect_input && !material_texture;
  const bool deferrable = effect_deferral_allowed() && !inspect_input && !material_texture;
  if (deferrable && budget->exhausted()) {
    budget->defer();
    ++metrics.provisional_effect_stages;
    return true;
  }
  // A refinement frame stops before recording this raster's input when input is already waiting.
  if (!refinement_yield("raster.input")) {
    ++metrics.provisional_effect_stages;
    return true;
  }
  const EffectDeferralScope stages_render_everything(false);
  ++metrics.effect_cache_misses;
  const double trace_begin = core::interaction_trace_now();
  // Why this lookup missed, for the RASTER trace; read before the new raster joins the cache.
  const auto miss_reason = core::interaction_trace_enabled() ? effect_miss_reason(cache, lookup) : std::string{};
  const auto appearance_key = effect_appearance_key(item.appearance_program);
  const auto style_key = effect_style_key(item.style_program);

  // The stages up to the first Corner Pin run on its input raster; each pin moves to the next one.
  auto pin_rasters = pin_inputs ? corner_pin_rasters(item, {bounds, raster_scale, width, height}, quality,
                                                     kMaximumEffectDimension, metrics) : CornerPinRasters{};
  const auto use_raster = [&](const EffectRaster& r) { bounds = r.bounds; raster_scale = r.scale; width = r.width; height = r.height; };
  if (pin_rasters.active()) use_raster(pin_rasters.rasters.front());
  // The FX before those that changed since the last render start from a kept picture.
  auto stage_prefix = cacheable_raster && !wrap && !pin_rasters.active() && !optional_batch && !tile_bounds &&
      !histogram.needed() && stage_prefix_eligible(item) ? plan_stage_prefix(cache, lookup) : StagePrefix{};
  StageSurfaces stage_surfaces(target, metrics.effect_surface_allocations);
  if (!current) {
    current = effect_surface(target, working_surface_info(width, height));
    if (current) ++metrics.effect_surface_allocations;
  }
  if (!current) {
    ++metrics.effect_surface_failures;
    // Optional vector batching must fall back to current geometry, not stale paint.
    if (optional_batch || backdrop_dependent) return false;
    // Failure path only: the newest raster this owner left in either pool.
    const CachedEffect* fallback{};
    for (const auto* entries : {&cache.ordinary, &cache.retained, &cache.materials})
      for (const auto& candidate : *entries) {
        if (candidate.owner != item.owner || candidate.backend != backend || !candidate.image ||
            candidate.stage_prefix) continue;
        if (tile_bounds && candidate.bounds != bounds) continue;
        if (!fallback || candidate.sequence > fallback->sequence) fallback = &candidate;
        break;
      }
    if (fallback) {
      const SkRect old_source = SkRect::MakeWH(
          static_cast<float>(fallback->image->width()),
          static_cast<float>(fallback->image->height()));
      const SkRect old_destination = SkRect::MakeXYWH(
          static_cast<float>(fallback->bounds.x), static_cast<float>(fallback->bounds.y),
          static_cast<float>(fallback->bounds.width), static_cast<float>(fallback->bounds.height));
      target.drawImageRect(fallback->image, old_source, old_destination,
                           SkSamplingOptions{}, nullptr,
                           SkCanvas::kStrict_SrcRectConstraint);
      ++metrics.effect_cache_hits; ++metrics.draw_calls;
      return true;
    }
    return false;  // no last-valid cache: caller presents unfiltered input
  }
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * working_surface_bytes_per_pixel());
  current->getCanvas()->resetMatrix();
  current->getCanvas()->clear(SK_ColorTRANSPARENT);
  const auto backdrop = backdrop_dependent
      ? capture_chromatic_backdrop(target, bounds, raster_scale, metrics) : nullptr;

#include "skia_mask_stack.inc"
#include "skia_effect_input_draw.inc"

  if (draw_input) {
    auto& canvas = *current->getCanvas();
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.scale(static_cast<float>(raster_scale), static_cast<float>(raster_scale));
    canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
    const EffectSourceScope source;  // effects drawn by the input land on this raster
    const auto deferred_before = budget ? budget->deferred() : 0;
    {
      const EffectDeferralScope input_may_defer(deferrable);
      draw_input(canvas);
    }
    // An input still waiting for rasters of its own: this raster renders once they are there.
    if (budget && budget->deferred() != deferred_before) {
      ++metrics.provisional_effect_stages;
      return true;
    }
  }
  if (deferrable && cacheable_raster) {
    // The lookup key is shared by objects with equal stacks and bounds: name this object's raster.
    const std::uint64_t occurrence = (static_cast<std::uint64_t>(item.instance_index) << 32) ^
        item.instance_source_index ^ (static_cast<std::uint64_t>(item.loom_strand.value_or(0)) << 16) ^
        std::bit_cast<std::uint64_t>(item.continuous_blend_parameter);
    const core::ContentFingerprint raster{key.low ^ std::hash<std::string>{}(item.owner.text()),
                                          key.high + input_index + occurrence * 0x9e3779b97f4a7c15ULL};
    budget->charge(static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height), raster);
  }
  if (!item.appearance_layers.empty()) {
    auto& canvas = *current->getCanvas();
    canvas.save();
    canvas.scale(static_cast<float>(raster_scale), static_cast<float>(raster_scale));
    canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
    SkPaint layer_paint; layer_paint.setAntiAlias(artwork_antialias());
    for (const auto& layer : item.appearance_layers)
      draw_appearance_layer(canvas, layer, item, layer_paint, quality, metrics);
    canvas.restore();
  }

  std::vector<core::EvaluatedAppearanceEntry> base;
  for (const auto& entry : item.appearance_program)
    if (!entry.tag) base.push_back(entry);
  auto& image_canvas = *current->getCanvas();
  image_canvas.save();
  image_canvas.scale(static_cast<float>(raster_scale), static_cast<float>(raster_scale));
  image_canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
  if (!draw_paint_raster(image_canvas, item, metrics)) draw_linked_image(image_canvas, item, metrics);
  image_canvas.restore();
  draw_entries(*current->getCanvas(), base);
  // A render's alpha (Premultiplied-content object Masks, PASS-001) belongs to its passes: with
  // FX on the owner it applies to their input, so the FX see the render's coverage and run once
  // per frame (its source is captured without the owner's FX, mask_source_evaluation.inc).
  const bool render_alpha_input = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect.type != core::EffectType::mask && effect_is_active(effect);
    });
  }) && std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect.type == core::EffectType::mask && effect.mask.premultiplied &&
             core::mask_targets(effect.mask.target, core::MaskTarget::object);
    });
  });
  if (render_alpha_input)
    apply_mask_image(*current, mask_stack(core::MaskTarget::object, {}, core::MaskPlacement::output, nullptr, true),
                     {}, true);
  sk_sp<SkImage> hsv_range_preview; bool input_sample_reached{};
  // An FX Layer's Masks limit where its FX show: they mix the unprocessed input back.
  const bool layer_contribution = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect.type == core::EffectType::mask && effect.tag == effect.effect &&
             core::mask_targets(effect.mask.target, core::MaskTarget::object) &&
             effect.mask.placement == core::MaskPlacement::contribution;
    });
  });
  const auto layer_input = layer_contribution ? current->makeImageSnapshot() : sk_sp<SkImage>{};
  // An FX Layer draws its reached artwork into this input, so it never lands on the target.
  // Backdrop stages still see it as what is behind them.
  const auto reached_artwork = item.reached_artwork_input && backdrop_dependent
      ? current->makeImageSnapshot() : sk_sp<SkImage>{};
  // Stages feeding a Lens Flare's Dirt Image in this pass, and their outputs so far.
  std::vector<std::pair<core::Uuid, sk_sp<SkImage>>> dirt_stage_outputs;
  for (const auto& style : item.style_program)
    for (const auto& flare : style.effects)
      if (flare.enabled && flare.lens_flare_dirt_stage) dirt_stage_outputs.emplace_back(*flare.lens_flare_dirt_stage, nullptr);
  const auto feeds_dirt = [&](const core::Uuid& stage) {
    return std::ranges::find(dirt_stage_outputs, stage, &std::pair<core::Uuid, sk_sp<SkImage>>::first) != dirt_stage_outputs.end();
  };
  const auto keep_dirt_stage = [&](const core::Uuid& stage, const sk_sp<SkImage>& output) {
    for (auto& [id, image] : dirt_stage_outputs)
      if (id == stage) image = output;
  };
  const auto dirt_stage_output = [&](const core::EvaluatedEffect& flare) -> sk_sp<SkImage> {
    for (const auto& [id, image] : dirt_stage_outputs)
      if (flare.lens_flare_dirt_stage == id) return image;
    return nullptr;
  };
  const bool caster_masked = std::ranges::any_of(item.style_program, [](const auto& style) {
    return std::ranges::any_of(style.effects, [](const core::EvaluatedEffect& effect) {
      return effect.type == core::EffectType::mask && effect.enabled;
    });
  });
  for (const auto& style : item.style_program) {
    draw_entries(*current->getCanvas(), style.entries);
    if (wrap) wrap->fold_input(*current, bounds, raster_scale);
    const auto original = current->makeImageSnapshot(); std::uint64_t effect_pass{};
    // The object's own drawing up to this style in another frame (skia_light_caster.hpp). An
    // input and Masks belong to this raster's frame, so such an object is not drawn outside it.
    const auto draw_caster = [&](SkCanvas& canvas, const core::Rect& frame, double scale) {
      if (draw_input || caster_masked) return false;
      const auto raster_bounds = bounds;
      const double raster_density = raster_scale;
      bounds = frame;  // draw_entries reads the frame from these two
      raster_scale = scale;
      canvas.save();
      canvas.scale(static_cast<float>(scale), static_cast<float>(scale));
      canvas.translate(static_cast<float>(-frame.x), static_cast<float>(-frame.y));
      SkPaint layer_paint;
      layer_paint.setAntiAlias(artwork_antialias());
      for (const auto& layer : item.appearance_layers)
        draw_appearance_layer(canvas, layer, item, layer_paint, quality, metrics);
      if (!draw_paint_raster(canvas, item, metrics)) draw_linked_image(canvas, item, metrics);
      canvas.restore();
      draw_entries(canvas, base);
      for (const auto& drawn : item.style_program) {
        draw_entries(canvas, drawn.entries);
        if (&drawn == &style) break;
      }
      bounds = raster_bounds;
      raster_scale = raster_density;
      return true;
    };
    const EffectStageContext stage_context{
        target, metrics, item, style, base, quality, scope_sources, source_bounds,
        bounds, raster_scale, width, height,
        current, stage_surfaces, histogram, pin_rasters, backdrop, reached_artwork, effect_pass,
        [&draw_entries](SkCanvas& canvas, const std::vector<core::EvaluatedAppearanceEntry>& entries) {
          draw_entries(canvas, entries);
        },
        [&mask_stack](core::MaskTarget kind, const core::Uuid& id, core::MaskPlacement placement) {
          return mask_stack(kind, id, placement);
        },
        [&dirt_stage_output](const core::EvaluatedEffect& flare) { return dirt_stage_output(flare); },
        wrap, unwindowed_bounds, draw_caster};
    const auto apply_unmasked_stage = [&](const core::EvaluatedEffect& effect, const sk_sp<SkImage>& analysis,
                                          GraphSideImages graph_sides) {
      run_effect_stage(stage_context, effect, analysis, graph_sides);
    };
    // An FX Graph node's wired Mask input joins its mask stack while the node runs.
    const auto with_mask_input = [&](const core::EvaluatedEffect& effect, const GraphSideImage& mask, const auto& run) {
      if (mask.wired) graph_mask_port = GraphMaskPort{effect.effect, effect.mask, mask.image};
      run();
      graph_mask_port.reset();
    };
    const auto apply_stage = [&](const core::EvaluatedEffect& effect, const sk_sp<SkImage>& analysis = {},
                                 GraphSideImages graph_sides = {}) {
      if (wrap) wrap->prepare_stage(*current, bounds, raster_scale, effect.type, effect.wrap_edges);
      const auto unaffected = current->makeImageSnapshot();
      apply_mask_image(*current, mask_stack(core::MaskTarget::effect, effect.effect, core::MaskPlacement::input));
      apply_unmasked_stage(effect, analysis, graph_sides);
      apply_mask_image(*current, mask_stack(core::MaskTarget::effect, effect.effect, core::MaskPlacement::contribution), effect.hsv_preview ? nullptr : unaffected);
      apply_mask_image(*current, mask_stack(core::MaskTarget::effect, effect.effect, core::MaskPlacement::output));
      if (effect.hsv_preview) hsv_range_preview=current->makeImageSnapshot();
    };
    // FX Graph Merge: Front (moved by its transform) into Back (`current`), masked like a stage.
    const auto apply_merge = [&](const core::EvaluatedEffect& merge, const sk_sp<SkImage>& front) {
      const auto unaffected = current->makeImageSnapshot();
      apply_mask_image(*current, mask_stack(core::MaskTarget::effect, merge.effect, core::MaskPlacement::input));
      if (merge.opacity > 0) {
        sk_sp<SkShader> moved;
        if (front && core::merge_moves_front(merge.transform)) {
          moved = transform_effect_shader(merge, bounds, source_bounds, raster_scale, front);
          if (!moved) ++metrics.effect_surface_failures;
        } else if (front) {
          moved = front->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
        }
        draw_fx_graph_merge(*current, merge, std::move(moved));
      }
      apply_mask_image(*current, mask_stack(core::MaskTarget::effect, merge.effect, core::MaskPlacement::contribution), unaffected);
      apply_mask_image(*current, mask_stack(core::MaskTarget::effect, merge.effect, core::MaskPlacement::output));
      ++metrics.effect_stages;
    };
    const FxGraphStages graph_stages{
        [&](const core::EvaluatedEffect& member, std::span<const sk_sp<SkImage>> sides, const GraphSideImage& mask) {
          if (effect_is_active(member)) with_mask_input(member, mask, [&] { apply_stage(member, {}, sides); });
        },
        [&](const core::EvaluatedEffect& member, const sk_sp<SkImage>& front, const GraphSideImage& mask) {
          with_mask_input(member, mask, [&] { apply_merge(member, front); });
        },
        // Output's Mask input: Contribution mixes the graph's result back to its input; the
        // other placements limit the result (Output itself does nothing to it).
        [&](const core::EvaluatedEffect& container, const sk_sp<SkImage>& mask, const sk_sp<SkImage>& input) {
          const auto coverage = graph_mask_coverage(nullptr, container.mask, mask);
          const bool contribution = container.mask.placement == core::MaskPlacement::contribution;
          apply_mask_image(*current, coverage, contribution ? input : nullptr);
        }};
#include "skia_fx_groups.inc"
  }
  if (pin_rasters.active() && pin_rasters.next != pin_rasters.pins.size()) return false;  // a pin found no surface
  if (hsv_range_preview) {current->getCanvas()->clear(SK_ColorTRANSPARENT);current->getCanvas()->drawImage(hsv_range_preview,0,0);}
  if (!input_sample_reached) {
    const auto coverage = mask_stack(core::MaskTarget::object, {}, core::MaskPlacement::output, nullptr, false,
                                     render_alpha_input);
    const bool premultiplied = mask_stack_premultiplied;
    // A mixed stack (a render's alpha with a Cryptomatte or other matte): the other Masks still scale color.
    const auto premultiplied_coverage = mask_stack_mixed
        ? mask_stack(core::MaskTarget::object, {}, core::MaskPlacement::output, nullptr, true) : sk_sp<SkImage>{};
    apply_mask_image(*current, coverage, {}, premultiplied, premultiplied_coverage);
    if (layer_input)
      apply_mask_image(*current, mask_stack(core::MaskTarget::object, {}, core::MaskPlacement::contribution), layer_input);
  }
  for (const auto& style : item.style_program) for (const auto& mask : style.effects) if (mask.mask_preview && !input_sample_reached) {
    const auto preview = mask_stack(mask.mask.target, mask.mask_target.value_or(core::Uuid{}), mask.mask.placement);
    if (preview) { current->getCanvas()->clear(SK_ColorTRANSPARENT); current->getCanvas()->drawImage(preview, 0, 0); }
  }
  if (!input_sample_reached) display_mask_stacks(*current);
  auto image = sampled_mask_input ? sampled_mask_input : current->makeImageSnapshot();
  if (material_texture && !sampled_mask_input) image = material_texture_mipmaps(target, std::move(image));
  // A pass cut short by input (skia_refinement_yield.hpp) leaves this raster unfinished.
  if (refinement_abandoned()) ++metrics.provisional_effect_stages;
  const bool provisional = metrics.provisional_effect_stages != provisional_before ||
      (metrics.paint_refine_pending && !refine_before) ||
      metrics.effect_surface_failures != failures_before ||
      metrics.image_surface_failures != image_failures_before;
  if (core::interaction_trace_enabled()) {
    std::string types;
    for (const auto& style : item.style_program) for (const auto& effect : style.effects) {
      if (!types.empty()) types += ',';
      types += core::effect_type_name(effect.type);
    }
    core::interaction_trace("RASTER", "effects=%s w=%d h=%d quality=%d cpu_ms=%.1f provisional=%d fill=%d miss=%s "
        "resumed=%zu kept=%zu", types.c_str(), width, height, int(quality), core::interaction_trace_now() - trace_begin,
        int(provisional), int(playback_fill_render_active()), miss_reason.c_str(), stage_prefix.resume,
        stage_prefix.capture ? stage_prefix.capture_at : std::size_t{});
  }
  if (!backdrop_dependent && !provisional && !effect_input_sampling() && !material_texture) playback.retain(image);
  if (!image) return false;
  const SkRect source = SkRect::MakeWH(static_cast<float>(width), static_cast<float>(height));
  target.drawImageRect(image, source, destination, sampling, nullptr,
                       SkCanvas::kStrict_SrcRectConstraint);
  ++metrics.draw_calls;

  if (provisional || effect_input_sampling()) return true;
#include "skia_effect_cache_admission.inc"
  return true;
}

bool draw_live_effect_item(SkCanvas& target, const core::DrawItem& item,
                          core::EvaluationQuality quality,
                          SceneDrawMetrics& metrics, bool force_raster,
                          const std::function<void(SkCanvas&)>& supplied_input,
                          std::shared_ptr<const std::uint8_t> input_identity,
                          std::size_t input_index, bool source_grid, const EffectScopeSources* scope_sources) {
  // Inside a Pattern, a stack that wraps at the tile edges composites only its tile.
  auto wrap = EffectWrap::plan(item);
  SkAutoCanvasRestore restore(&target, wrap.active());
  wrap.clip(target);
  return draw_live_effect_region(target, item, quality, metrics, force_raster,
      supplied_input, std::move(input_identity), input_index, nullptr, source_grid, scope_sources, &wrap);
}

void clear_effect_cache() noexcept { effect_cache() = {}; clear_lens_aperture_cache(); surface_source_cache().clear(); datamosh_cache() = {}; }
void prune_datamosh_checkpoints() noexcept { prune_datamosh_cache(); }
void prune_effect_cache(SceneDrawMetrics& metrics) {
  // Once per scene draw, not per lookup: drop rasters whose sources were deleted.
  auto& cache = effect_cache();
  cache.spare_surfaces.clear();
  for (auto* entries : {&cache.ordinary, &cache.retained, &cache.materials})
    for (auto entry = entries->begin(); entry != entries->end();) {
      const auto next = std::next(entry);
      // A Paint Layer's path is rebuilt by every evaluation (same_paint_layer): its raster
      // is kept by content and leaves through the budget, not when the path expires.
      if (entry->path.expired() && entry->input_identity.expired() && !entry->path_content) {
        if (entry->surface && cache.spare_surfaces.size() < 2)
          cache.spare_surfaces.emplace_back(entry->backend, entry->surface);
        if (core::interaction_trace_enabled())
          core::interaction_trace("EFFECT_EVICT", "reason=source_deleted mb=%.1f", double(entry->bytes) / 1048576.0);
        cache.erase(entry);
        ++metrics.effect_cache_evictions;
      }
      entry = next;
    }
  // The large pool's budget follows GPU memory pressure: give memory back without waiting
  // for the next rendered raster.
  trim_effect_cache(cache, metrics);
}
bool progressive_draw_active() noexcept { return datamosh_progressive_deadline.has_value(); }
std::optional<std::chrono::steady_clock::time_point> progressive_draw_deadline() noexcept { return datamosh_progressive_deadline; }
bool progressive_gpu_wait_allowed() noexcept { return progressive_gpu_wait; }
}  // namespace vecto::renderer::detail
namespace vecto::renderer {
bool datamosh_catch_up_pending(const core::EvaluatedScene& scene, SkCanvas& target) {
  return detail::datamosh_catch_up(scene, detail::backend_identity(target));
}
DatamoshReplays datamosh_replays(const core::EvaluatedScene& scene) {
  DatamoshReplays sources; detail::datamosh_sources(scene, sources); return sources;
}
bool same_datamosh_replays(const DatamoshReplays& presented, const core::EvaluatedScene& scene) {
  const auto current = datamosh_replays(scene);
  return !current.empty() && std::ranges::all_of(current, [&](const auto& source) {
    const auto locked = source.lock();
    return std::ranges::any_of(presented, [&](const auto& shown) { return shown.lock() == locked; });
  });
}
ProgressiveDrawScope::ProgressiveDrawScope(std::chrono::milliseconds budget, bool gpu_wait)
    : previous_(detail::datamosh_progressive_deadline), previous_gpu_wait_(std::exchange(detail::progressive_gpu_wait, gpu_wait)) {
  detail::datamosh_progressive_deadline = std::chrono::steady_clock::now() + budget;
}
ProgressiveDrawScope::~ProgressiveDrawScope() { detail::datamosh_progressive_deadline = previous_; detail::progressive_gpu_wait = previous_gpu_wait_; }
}  // namespace vecto::renderer
