#include "skia_depth_of_field.hpp"
#include "skia_blend_mode.hpp"

#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::renderer::detail {

sk_sp<SkImage> projected_blur_level(SkCanvas& target, const sk_sp<SkImage>& input,
                                    float sigma, float reduction, SceneDrawMetrics& metrics) {
  const int width = std::max(1, static_cast<int>(std::ceil(input->width() / reduction)));
  const int height = std::max(1, static_cast<int>(std::ceil(input->height() / reduction)));
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) { ++metrics.effect_surface_failures; return nullptr; }
  ++metrics.effect_surface_allocations;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(1.0F / reduction, 1.0F / reduction);
  SkPaint paint;
  paint.setImageFilter(SkImageFilters::Blur(sigma, sigma, SkTileMode::kDecal, nullptr));
  canvas.drawImage(input, 0, 0, SkSamplingOptions{SkFilterMode::kLinear}, &paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

namespace {

// Device sigma below this is invisible; above the cap, octaves stop growing.
constexpr float kSharpSigma = 0.25F;
constexpr float kMaximumSigma = 384.0F;
constexpr int kMaximumLevels = 8; // Octave levels after the sharp base (s0).
constexpr int kMaximumSurfaceSide = 4096;

const sk_sp<SkRuntimeEffect>& depth_of_field_effect() {
  // Octave Gaussian pyramid: s0 is the unblurred card, level n (1..8) has sigma
  // base * 2^(n-1). Adjacent levels mix with second-moment matched weights, so
  // the blended kernel has exactly the requested variance.
  static const auto runtime = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader s0; uniform shader s1; uniform shader s2;
    uniform shader s3; uniform shader s4; uniform shader s5;
    uniform shader s6; uniform shader s7; uniform shader s8;
    uniform float3 numerator;
    uniform float3 denominator;
    uniform float4 lens;   // focus depth, device sigma scale, perspective, unused
    uniform float4 range;  // minimum sigma, maximum sigma, base sigma, levels
    half4 level(float i, float2 p) {
      if (i < 0.5) return s0.eval(p);
      if (i < 1.5) return s1.eval(p);
      if (i < 2.5) return s2.eval(p);
      if (i < 3.5) return s3.eval(p);
      if (i < 4.5) return s4.eval(p);
      if (i < 5.5) return s5.eval(p);
      if (i < 6.5) return s6.eval(p);
      if (i < 7.5) return s7.eval(p);
      return s8.eval(p);
    }
    half4 main(float2 p) {
      float3 h = float3(p, 1);
      float den = dot(denominator, h);
      float sigma = range.y;
      if (den != 0) {
        float depth = dot(numerator, h) / den;
        if (lens.z < 0.5 || depth > 0) sigma = lens.y * abs(depth - lens.x) / (lens.z > 0.5 ? depth : 1.0);
      }
      sigma = clamp(sigma, range.x, range.y);
      float base = range.z;
      if (sigma <= base) {
        float r = sigma / base;
        return mix(s0.eval(p), s1.eval(p), half(r * r));
      }
      float n = min(floor(log2(sigma / base)) + 1.0, range.w);
      if (n >= range.w) return level(range.w, p);
      float low = base * exp2(n - 1.0);
      float r = sigma / low;
      return mix(level(n, p), level(n + 1.0, p), half(clamp((r * r - 1.0) / 3.0, 0.0, 1.0)));
    }
  )")).effect;
  return runtime;
}

// World-space affine coefficients c . (x, y, 1) re-expressed over device pixels.
std::array<double, 3> to_device(const std::array<double, 3>& c, const SkMatrix& device_to_world) {
  return {c[0] * device_to_world.getScaleX() + c[1] * device_to_world.getSkewY(),
          c[0] * device_to_world.getSkewX() + c[1] * device_to_world.getScaleY(),
          c[0] * device_to_world.getTranslateX() + c[1] * device_to_world.getTranslateY() + c[2]};
}

SkIRect device_bounds(const SkMatrix& ctm, core::Rect r) {
  return ctm.mapRect(SkRect::MakeXYWH(static_cast<float>(r.x), static_cast<float>(r.y),
      static_cast<float>(r.width), static_cast<float>(r.height))).roundOut();
}

}  // namespace

static std::shared_ptr<DepthOfFieldLayer> prepare_depth_of_field_layer(
    SkCanvas& target, const core::DrawItem& card, core::EvaluationQuality quality,
    const std::function<void(SkCanvas&)>& draw_card, SceneDrawMetrics& metrics, const SkIRect* clip) {
  if (!card.spatial_card || !card.spatial_card->depth_of_field) return nullptr;
  const auto& dof = *card.spatial_card->depth_of_field;
  const SkMatrix ctm = target.getTotalMatrix();
  SkMatrix device_to_world;
  if (ctm.hasPerspective() || !ctm.invert(&device_to_world)) return nullptr;
  const double device_scale = std::sqrt(std::abs(ctm.getScaleX() * ctm.getScaleY() -
                                                 ctm.getSkewX() * ctm.getSkewY()));
  const double sigma_scale = core::kDepthOfFieldSigma * device_scale;
  const float maximum = std::min(kMaximumSigma, static_cast<float>(dof.maximum * sigma_scale));
  if (!(maximum >= kSharpSigma)) return nullptr;
  const float minimum = std::min(maximum, static_cast<float>(dof.minimum * sigma_scale));

  auto result = std::make_shared<DepthOfFieldLayer>();
  const int reach = static_cast<int>(std::ceil(3 * maximum)) + 1;
  result->outset = reach / std::max(device_scale, 1e-9);
  // Content outside the clip still blurs into it; the halo never exceeds 3 sigma.
  const auto content = device_bounds(ctm, card.transformed_bounds);
  SkIRect output = content.makeOutset(reach, reach);
  if (!output.intersect(clip ? *clip : target.getDeviceClipBounds())) return result;
  // The pyramid needs transparent margin for the halo to spread into.
  SkIRect source = content.makeOutset(reach, reach);
  if (!source.intersect(output.makeOutset(reach, reach))) return result;
  result->output = output;

  // Render at reduced resolution when the whole card is already soft: a sigma of
  // at least 1.5 (interactive) or 3 (final) reduced pixels hides the resampling.
  const float resample = quality == core::EvaluationQuality::final ? 3.0F : 1.5F;
  float reduction = 1;
  while (reduction < 32 && reduction * 2 * resample <= minimum) reduction *= 2;
  while (reduction < 64 && std::max(source.width(), source.height()) / reduction > kMaximumSurfaceSide)
    reduction *= 2;
  const int width = std::max(1, static_cast<int>(std::ceil(source.width() / reduction)));
  const int height = std::max(1, static_cast<int>(std::ceil(source.height() / reduction)));
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) { ++metrics.effect_surface_failures; return nullptr; }
  ++metrics.effect_surface_allocations;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(1 / reduction, 1 / reduction);
  canvas.translate(static_cast<float>(-source.left()), static_cast<float>(-source.top()));
  canvas.concat(ctm);
  draw_card(canvas);
  auto base_image = surface->makeImageSnapshot();
  if (!base_image) return nullptr;

  const auto& runtime = depth_of_field_effect();
  if (!runtime) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  const auto image_shader = [&](const sk_sp<SkImage>& image, float scale) {
    return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions{SkFilterMode::kLinear},
        SkMatrix::Concat(SkMatrix::Translate(static_cast<float>(source.left()),
            static_cast<float>(source.top())), SkMatrix::Scale(scale, scale)));
  };
  constexpr std::array<const char*, kMaximumLevels + 1> children{
      "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8"};
  builder.child(children[0]) = image_shader(base_image, reduction);
  // Octaves only span the card's own blur range; a uniformly blurred card (facing
  // the camera) needs one level.
  const float base = std::max({minimum, maximum / std::exp2(float(kMaximumLevels - 1)), 0.5F});
  int levels = 1;
  while (levels < kMaximumLevels && base * std::exp2(float(levels - 1)) < maximum) ++levels;
  auto previous = base_image;
  float previous_sigma = 0, level_scale = reduction;
  sk_sp<SkShader> last;
  for (int i = 1; i <= kMaximumLevels; ++i) {
    if (i > levels) { builder.child(children[i]) = last; continue; }
    const float sigma = base * std::exp2(float(i - 1));
    // Keep at least two reduced pixels of sigma; halve resolution one octave at a time.
    const float step = sigma / (level_scale * 2) >= 2 ? 2.0F : 1.0F;
    auto blurred = projected_blur_level(target, previous,
        std::sqrt(sigma * sigma - previous_sigma * previous_sigma) / level_scale, step, metrics);
    if (!blurred) return nullptr;
    level_scale *= step;
    last = image_shader(blurred, level_scale);
    builder.child(children[i]) = last;
    previous = std::move(blurred); previous_sigma = sigma;
  }
  auto numerator = to_device(dof.numerator, device_to_world);
  auto denominator = to_device(dof.denominator, device_to_world);
  // Depth is a ratio; normalize magnitudes for float precision, keeping signs.
  const double norm = std::max({std::abs(denominator[0]), std::abs(denominator[1]),
                                std::abs(denominator[2]), 1e-300});
  for (auto* c : {&numerator, &denominator}) for (auto& v : *c) v /= norm;
  builder.uniform("numerator") = SkV3{float(numerator[0]), float(numerator[1]), float(numerator[2])};
  builder.uniform("denominator") = SkV3{float(denominator[0]), float(denominator[1]), float(denominator[2])};
  builder.uniform("lens") = SkV4{float(dof.focus), float(dof.scale * sigma_scale),
                                 dof.perspective ? 1.0F : 0.0F, 0};
  builder.uniform("range") = SkV4{minimum, maximum, base, float(levels)};
  result->shader = builder.makeShader();
  if (!result->shader) return nullptr;
  return result;
}

std::shared_ptr<const DepthOfFieldCard> prepare_depth_of_field(
    SkCanvas& target, const core::DrawItem& card, core::EvaluationQuality quality,
    const std::function<void(SkCanvas&, const core::DrawItem&)>& draw_card,
    SceneDrawMetrics& metrics, const SkIRect* clip) {
  auto result = std::make_shared<DepthOfFieldCard>();
  result->device = target.getTotalMatrix();
  const auto append = [&](const core::DrawItem& input, core::BlendMode mode) {
    auto layer = prepare_depth_of_field_layer(target, input, quality,
        [&](SkCanvas& canvas) { draw_card(canvas, input); }, metrics, clip);
    if (!layer) return false;
    layer->blend_mode = mode;
    result->layers.push_back(std::move(layer));
    return true;
  };
  // Unisolated Fill/Stroke blending belongs against the scene backdrop, after
  // the blur. Flattening it into transparent pixels silently changes it to Normal.
  // Match draw_item_on: only active effects isolate the Style program. A Style
  // without active effects still paints its entries directly against the backdrop.
  const bool isolated = has_live_effects(card);
  const auto non_normal = [](const auto& entry) { return entry.blend_mode != core::BlendMode::normal; };
  const auto split_entries = [&](const auto& entries, auto member) {
    core::DrawItem input = card;
    auto& pending = input.*member;
    pending.clear();
    for (auto entry : entries) {
      const auto mode = entry.blend_mode;
      if (mode != core::BlendMode::normal && !pending.empty()) {
        if (!append(input, core::BlendMode::normal)) return false;
        pending.clear();
      }
      entry.blend_mode = core::BlendMode::normal;
      pending.push_back(std::move(entry));
      if (mode != core::BlendMode::normal) {
        if (!append(input, mode)) return false;
        pending.clear();
      }
    }
    return pending.empty() || append(input, core::BlendMode::normal);
  };
  bool prepared{};
  if (!isolated && !card.appearance_layers.empty() &&
      std::ranges::any_of(card.appearance_layers, non_normal))
    prepared = split_entries(card.appearance_layers, &core::DrawItem::appearance_layers);
  else if (!isolated && card.appearance_layers.empty() && card.appearance_resolved &&
           std::ranges::any_of(card.appearance_program, non_normal))
    prepared = split_entries(card.appearance_program, &core::DrawItem::appearance_program);
  else prepared = append(card, core::BlendMode::normal);
  return prepared ? result : nullptr;
}

static void draw_depth_of_field_layer(SkCanvas& target, const DepthOfFieldLayer& card,
                         const core::SpatialFragment& fragment, bool split,
                         SceneDrawMetrics& metrics, const SkMatrix& placement) {
  if (card.output.isEmpty() || !card.shader) return;
  target.save();
  if (split) {
    // Outline edges widen by the blur reach; depth seams stay exact so pieces tile.
    SkPathBuilder clip;
    const auto polygon = core::spatial_fragment_clip(fragment, card.outset);
    for (std::size_t p = 0; p < polygon.size(); ++p) {
      if (p) clip.lineTo(static_cast<float>(polygon[p].x), static_cast<float>(polygon[p].y));
      else clip.moveTo(static_cast<float>(polygon[p].x), static_cast<float>(polygon[p].y));
    }
    clip.close();
    target.clipPath(clip.detach(), false);
  }
  target.setMatrix(placement);
  SkPaint paint;
  paint.setShader(card.shader);
  apply_blend_mode(paint, card.blend_mode);
  target.drawRect(SkRect::Make(card.output), paint);
  ++metrics.draw_calls;
  target.restore();
}

void draw_depth_of_field(SkCanvas& target, const DepthOfFieldCard& card,
                         const core::SpatialFragment& fragment, bool split,
                         SceneDrawMetrics& metrics) {
  // The prepared device space within this canvas: identity on the canvas it was prepared on.
  SkMatrix placement, inverse;
  if (card.device.invert(&inverse)) placement = SkMatrix::Concat(target.getTotalMatrix(), inverse);
  if (placement.isFinite() && placement.isScaleTranslate() && std::abs(placement.getScaleX() - 1) < 1e-5 &&
      std::abs(placement.getScaleY() - 1) < 1e-5 && std::abs(placement.getTranslateX()) < 1e-4 && std::abs(placement.getTranslateY()) < 1e-4)
    placement = SkMatrix::I();
  for (const auto& layer : card.layers)
    draw_depth_of_field_layer(target, *layer, fragment, split, metrics, placement);
}

}  // namespace vecto::renderer::detail
