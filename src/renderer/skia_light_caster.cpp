#include "skia_light_caster.hpp"

#include "skia_effect_parameter.hpp"
#include "skia_light_spread.hpp"
#include "skia_scene_draw.hpp"
#include "skia_stage_surfaces.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rect_geometry.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"

#include <algorithm>
#include <cmath>

namespace vecto::renderer::detail {
namespace {
// Skia narrows a blur wider than 532 pixels; a frame takes over well before that.
constexpr double kLargestDirectSigma = 256.0;
// Pixels per blur radius in a frame: the blur hides anything finer.
constexpr double kFrameSigma = 64.0;
constexpr double kLargestFrameDimension = 2048.0;

bool casts_offset(const core::EvaluatedEffect& effect) noexcept {
  return effect.type == core::EffectType::drop_shadow || effect.type == core::EffectType::inner_shadow;
}

double blur_radius(const core::EvaluatedEffect& effect) noexcept {
  return std::clamp(effect.blur_radius, 0.0, 1.0e6 / 3.0);
}

core::Point shadow_offset(const core::EvaluatedEffect& effect) noexcept {
  if (!casts_offset(effect)) return {};
  return core::transform_point(effect.shadow_offset_basis, {
      std::clamp(effect.shadow_offset.x, -1.0e6, 1.0e6),
      std::clamp(effect.shadow_offset.y, -1.0e6, 1.0e6)});
}

core::Rect intersection(const core::Rect& a, const core::Rect& b) noexcept {
  const double x0 = std::max(a.x, b.x);
  const double y0 = std::max(a.y, b.y);
  const double x1 = std::min(a.x + a.width, b.x + b.width);
  const double y1 = std::min(a.y + a.height, b.y + b.height);
  return x1 > x0 && y1 > y0 ? core::Rect{x0, y0, x1 - x0, y1 - y0} : core::Rect{};
}

bool contains(const core::Rect& outer, const core::Rect& inner, double slack) noexcept {
  return inner.x >= outer.x - slack && inner.y >= outer.y - slack &&
      inner.x + inner.width <= outer.x + outer.width + slack &&
      inner.y + inner.height <= outer.y + outer.height + slack;
}
}  // namespace

sk_sp<SkImageFilter> light_shadow_filter(const core::EvaluatedEffect& effect, double scale,
                                         sk_sp<SkImageFilter> input) {
  const float sigma = static_cast<float>(blur_radius(effect) * scale);
  auto color = effect.shadow_color;
  color.alpha *= effect.shadow_opacity;
  const bool inner = effect.type == core::EffectType::inner_shadow ||
      effect.type == core::EffectType::inner_glow;
  const core::Color mask_color = inner ? core::Color{255, 255, 255, 255} : color;
  const auto offset = shadow_offset(effect);
  return SkImageFilters::DropShadowOnly(
      static_cast<float>(offset.x * scale), static_cast<float>(offset.y * scale),
      sigma, sigma, sk_color(mask_color), nullptr, std::move(input));
}

std::optional<LightCasterFrame> light_caster_frame(
    const core::EvaluatedEffect& effect, const core::Rect& raster_bounds, double raster_scale,
    const core::Rect& caster_bounds) {
  if (raster_bounds.empty() || !(raster_scale > 0.0)) return std::nullopt;
  const double sigma = blur_radius(effect);
  const auto offset = shadow_offset(effect);
  // A pixel reads the caster at its place moved back by the offset, as far around it as
  // the spread and three blur radii (all Skia's Gaussian reads).
  const double reach = std::max(effect.spread_radius, 0.0) + 3.0 * sigma + 2.0 / raster_scale;
  const core::Rect read{raster_bounds.x - offset.x - reach, raster_bounds.y - offset.y - reach,
                        raster_bounds.width + 2.0 * reach, raster_bounds.height + 2.0 * reach};
  const auto caster = intersection(read, caster_bounds);
  const bool beyond = !caster.empty() && !contains(raster_bounds, caster, 1.0 / raster_scale);
  if (!beyond && sigma * raster_scale <= kLargestDirectSigma) return std::nullopt;

  LightCasterFrame frame;
  frame.beyond_raster = beyond;
  frame.bounds = beyond ? core::united(raster_bounds, caster) : raster_bounds;
  frame.scale = raster_scale;
  if (sigma > 0.0) frame.scale = std::min(frame.scale, kFrameSigma / sigma);
  const double largest = std::max(frame.bounds.width, frame.bounds.height) * frame.scale;
  if (largest > kLargestFrameDimension) frame.scale *= kLargestFrameDimension / largest;
  frame.width = std::max(1, static_cast<int>(std::ceil(frame.bounds.width * frame.scale)));
  frame.height = std::max(1, static_cast<int>(std::ceil(frame.bounds.height * frame.scale)));
  return frame;
}

sk_sp<SkImageFilter> light_caster_blur(
    SkCanvas& target, const LightCasterFrame& frame, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& stage_input, const core::Rect& raster_bounds,
    const LightCasterDraw& draw_caster, SceneDrawMetrics& metrics) {
  const auto info = working_surface_info(frame.width, frame.height);
  auto caster_surface = effect_surface(target, info);
  auto shadow_surface = effect_surface(target, info);
  if (!caster_surface || !shadow_surface || !stage_input) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  metrics.effect_surface_allocations += 2;

  auto& caster_canvas = *caster_surface->getCanvas();
  caster_canvas.clear(SK_ColorTRANSPARENT);
  if (frame.beyond_raster && draw_caster) {
    // An object that cannot be drawn here keeps the raster's part alone.
    (void)draw_caster(caster_canvas, frame.bounds, frame.scale);
  }
  {
    // What the stack made of the object so far replaces the plain object inside the raster.
    SkAutoCanvasRestore restore(&caster_canvas, true);
    caster_canvas.resetMatrix();
    caster_canvas.scale(static_cast<float>(frame.scale), static_cast<float>(frame.scale));
    caster_canvas.translate(static_cast<float>(-frame.bounds.x), static_cast<float>(-frame.bounds.y));
    const auto raster = SkRect::MakeXYWH(
        static_cast<float>(raster_bounds.x), static_cast<float>(raster_bounds.y),
        static_cast<float>(raster_bounds.width), static_cast<float>(raster_bounds.height));
    caster_canvas.clipRect(raster);
    SkPaint replace;
    replace.setBlendMode(SkBlendMode::kSrc);
    caster_canvas.drawImageRect(stage_input, raster, SkSamplingOptions(SkFilterMode::kLinear), &replace);
    ++metrics.draw_calls;
  }
  const auto caster = caster_surface->makeImageSnapshot();

  sk_sp<SkImageFilter> spread_input;
  if (effect.spread_radius > 0) {
    const bool inner = effect.type == core::EffectType::inner_shadow ||
        effect.type == core::EffectType::inner_glow;
    const auto radius = effect_parameter(effect, "spread_radius", effect.spread_radius,
                                         frame.bounds, frame.scale, frame.scale);
    const auto spread = spread_light_alpha(*shadow_surface, caster, radius, inner, metrics);
    if (!spread) return nullptr;
    spread_input = SkImageFilters::Image(spread, SkSamplingOptions{});
  }

  SkPaint shadow;
  shadow.setImageFilter(light_shadow_filter(effect, frame.scale, std::move(spread_input)));
  auto& shadow_canvas = *shadow_surface->getCanvas();
  shadow_canvas.clear(SK_ColorTRANSPARENT);
  shadow_canvas.drawImage(caster, 0.0F, 0.0F, SkSamplingOptions{}, &shadow);
  ++metrics.draw_calls;

  const auto source = SkRect::MakeXYWH(
      static_cast<float>((raster_bounds.x - frame.bounds.x) * frame.scale),
      static_cast<float>((raster_bounds.y - frame.bounds.y) * frame.scale),
      static_cast<float>(raster_bounds.width * frame.scale),
      static_cast<float>(raster_bounds.height * frame.scale));
  const auto destination = SkRect::MakeWH(
      static_cast<float>(stage_input->width()), static_cast<float>(stage_input->height()));
  return SkImageFilters::Image(shadow_surface->makeImageSnapshot(), source, destination,
                               SkSamplingOptions(SkFilterMode::kLinear));
}
}  // namespace vecto::renderer::detail
