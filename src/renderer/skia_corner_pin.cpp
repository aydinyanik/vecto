#include "skia_corner_pin.hpp"
#include "skia_effect_input_snapshot.hpp"
#include "skia_effect_opacity.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_histogram.hpp"
#include "skia_lens_optics.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/effect_backdrop.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/corner_pin.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
// The pins' magnifications (each at its peak Strength) composed from pin `first` on.
double composed_magnification(const std::vector<double>& magnifications, std::size_t first) {
  double product = 1;
  for (std::size_t i = first; i < magnifications.size(); ++i) product *= magnifications[i];
  return std::clamp(product, 1., core::kCornerPinMaxMagnification);
}
double magnification_of(const core::EvaluatedEffect& fx) {
  return core::corner_pin_magnification(fx.corner_pin, fx.corner_pin_source_bounds, core::corner_pin_peak_strength(fx));
}
// `source` grown by two texels and snapped to the owner-local pixel grid of `scale`, so the
// raster neither clips the source's edge pixels nor shimmers as the camera moves.
EffectRaster raster_over(core::Rect source, double scale) {
  const double pad = 2. / scale;
  const double x = std::floor((source.x - pad) * scale) / scale, y = std::floor((source.y - pad) * scale) / scale;
  const int width = std::max(1, int(std::ceil((source.x + source.width + pad - x) * scale)));
  const int height = std::max(1, int(std::ceil((source.y + source.height + pad - y) * scale)));
  return {{x, y, width / scale, height / scale}, scale, width, height};
}
// `input` (raster `from`) resampled into raster `to`, unwarped: the Strength/Opacity original.
sk_sp<SkImage> resampled(SkCanvas& target, const sk_sp<SkImage>& input, const EffectRaster& from, const EffectRaster& to,
                         SceneDrawMetrics& metrics) {
  auto surface = target.makeSurface(working_surface_info(to.width, to.height));
  if (!surface) { ++metrics.effect_surface_failures; return nullptr; }
  ++metrics.effect_surface_allocations;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  const auto destination = SkRect::MakeXYWH(float((from.bounds.x - to.bounds.x) * to.scale), float((from.bounds.y - to.bounds.y) * to.scale),
                                            float(from.bounds.width * to.scale), float(from.bounds.height * to.scale));
  canvas.drawImageRect(input, destination, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear), nullptr);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
}  // namespace

sk_sp<SkShader> corner_pin_shader(const core::EvaluatedEffect& effect, const EffectRaster& to, const EffectRaster& from,
    core::Rect source, const sk_sp<SkImage>& input, SkSamplingOptions sampling) {
  static const auto runtime = [] {
    // The lens equation is the shared GPU text (skia_lens_optics.cpp, the camera's and the Lens Distortion
    // effect's): no second optical equation (TRACK-004 T4a fix M3).
    const std::string program = std::string(R"(
      uniform shader image; uniform shader strength;
      uniform float2 origin; uniform float2 frame; uniform float2 input_origin; uniform float2 input_frame;
      uniform float2 offset0; uniform float2 offset1; uniform float2 offset2; uniform float2 offset3;
      // Optional lens (unit coordinates of the incoming rectangle): centre, the full 2x2 basis
      // x = L (q - centre) and its inverse B (rows: xx xy, yx yy; any affine owner space), and the
      // focal-normalised lens (camera_lens_optics: model, projection, terms, normalisation).
      uniform float lens_on; uniform float2 lens_center; uniform float4 lens_inverse; uniform float4 lens_basis;
      uniform float3 lens_k; uniform float2 lens_p; uniform float lens_scale; uniform float lens_norm;
      uniform int lens_model; uniform int lens_projection;
    )") + lens_optics_sksl() + R"(
      float cross2(float2 a, float2 b) { return a.x*b.y-a.y*b.x; }
      // Raw -> ideal: the shared inverse on the regular branch; (-1e6) outside the lens's domain.
      float2 ideal(float2 q) {
        float2 v=q-lens_center;
        float2 x=float2(lens_inverse.x*v.x+lens_inverse.y*v.y, lens_inverse.z*v.x+lens_inverse.w*v.y);
        LensOptics s; s.k=lens_k; s.p=lens_p; s.influence=1; s.outputScale=lens_scale; s.fovTan=1; s.fishNorm=lens_norm;
        s.model=lens_model; s.projection=lens_projection;
        float2 y; float4 jacobian;
        if (!lensSolve(x,s,y,jacobian)) return float2(-1e6);
        return lens_center+float2(lens_basis.x*y.x+lens_basis.y*y.y, lens_basis.z*y.x+lens_basis.w*y.y);
      }
      half4 main(float2 p) {
        float s=clamp(float(strength.eval(p).r),0.0,1.0);
        float2 q=(p-origin)/frame;
        if (s==0 || (lens_on==0 && dot(offset0,offset0)+dot(offset1,offset1)+dot(offset2,offset2)+dot(offset3,offset3)==0))
          return image.eval(input_origin+q*input_frame);
        float2 p0=offset0*s, p1=float2(1,0)+offset1*s;
        float2 p2=float2(1,1)+offset2*s, p3=float2(0,1)+offset3*s;
        if (lens_on!=0) {
          // The plane is the homography of the undistorted corners; this pixel is undistorted too.
          q=ideal(q); p0=ideal(p0); p1=ideal(p1); p2=ideal(p2); p3=ideal(p3);
          if (q.x<-1e5 || p0.x<-1e5 || p1.x<-1e5 || p2.x<-1e5 || p3.x<-1e5) return half4(0);
        }
        float2 e0=p1-p0, e1=p2-p1, e2=p3-p2, e3=p0-p3;
        float c0=cross2(e0,e1), c1=cross2(e1,e2), c2=cross2(e2,e3), c3=cross2(e3,e0);
        // Reject folded/collapsed cages whose inverse would cross a horizon.
        if (!((c0>0.000001 && c1>0.000001 && c2>0.000001 && c3>0.000001) ||
              (c0<-.000001 && c1<-.000001 && c2<-.000001 && c3<-.000001))) return half4(0);
        float2 d1=p1-p2, d2=p3-p2, d3=p0-p1+p2-p3;
        float den=cross2(d1,d2);
        float g=cross2(d3,d2)/den, h=cross2(d1,d3)/den;
        float2 a=p1-p0+g*p1-g*q, b=p3-p0+h*p3-h*q, r=q-p0;
        float det=cross2(a,b);
        if (abs(det)<.000001) return half4(0);
        float2 uv=float2(cross2(r,b),cross2(a,r))/det;
        return image.eval(input_origin+uv*input_frame);
      }
    )";
    const auto result = SkRuntimeEffect::MakeForShader(SkString(program.c_str()));
    if (!result.effect) std::fprintf(stderr, "Corner Pin shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!effect.corner_pin_source_bounds.empty()) source = effect.corner_pin_source_bounds;
  if (!runtime || !input || source.empty()) return nullptr;
  auto strength = effect_parameter(effect, "corner_pin.strength", effect.corner_pin.strength, to.bounds, to.scale);
  if (!strength) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, sampling);
  builder.child("strength") = strength;
  // Output pixels -> the incoming rectangle's unit square -> input pixels.
  builder.uniform("origin") = SkV2{float((source.x-to.bounds.x)*to.scale), float((source.y-to.bounds.y)*to.scale)};
  builder.uniform("frame") = SkV2{float(source.width*to.scale), float(source.height*to.scale)};
  builder.uniform("input_origin") = SkV2{float((source.x-from.bounds.x)*from.scale), float((source.y-from.bounds.y)*from.scale)};
  builder.uniform("input_frame") = SkV2{float(source.width*from.scale), float(source.height*from.scale)};
  // The shared native-stage deltas: Offsets as stored, Destinations relative to this frame's
  // incoming corners (animated upstream bounds included).
  constexpr std::array names{"offset0", "offset1", "offset2", "offset3"};
  const auto deltas = core::corner_pin_deltas(effect.corner_pin, source);
  for (std::size_t i = 0; i < names.size(); ++i)
    builder.uniform(names[i]) = SkV2{float(deltas[i].x/source.width), float(deltas[i].y/source.height)};
  const auto& pin = effect.corner_pin;
  const core::LensTerms terms{pin.lens_k1, pin.lens_k2, pin.lens_k3, pin.lens_p1, pin.lens_p2};
  const bool lens = !core::lens_identity(pin.lens_model, terms) && pin.lens_focal > 0;
  builder.uniform("lens_on") = lens ? 1.f : 0.f;
  builder.uniform("lens_center") = SkV2{float((pin.lens_center_x-source.x)/source.width), float((pin.lens_center_y-source.y)/source.height)};
  // P = focal [[a, s], [s, d]] (det focal^2, tracking_lens.hpp): L = P^-1 diag(W, H), B = diag(1/W, 1/H) P.
  const double focal = std::max(pin.lens_focal, 1e-9), skew = pin.lens_skew, root = std::sqrt(1 + skew * skew);
  const double aspect = std::sqrt(std::max(pin.lens_aspect, 1e-12)), a = aspect * root, d = root / aspect;
  const double w = source.width, h = source.height;
  builder.uniform("lens_inverse") = SkV4{float(d * w / focal), float(-skew * h / focal), float(-skew * w / focal), float(a * h / focal)};
  builder.uniform("lens_basis") = SkV4{float(focal * a / w), float(focal * skew / w), float(focal * skew / h), float(focal * d / h)};
  const auto optics = camera_lens_optics(pin.lens_model, terms);
  builder.uniform("lens_k") = SkV3{optics.k[0], optics.k[1], optics.k[2]};
  builder.uniform("lens_p") = SkV2{optics.p[0], optics.p[1]};
  builder.uniform("lens_scale") = optics.output_scale;
  builder.uniform("lens_norm") = optics.fish_norm;
  builder.uniform("lens_model") = optics.model;
  builder.uniform("lens_projection") = optics.projection;
  return builder.makeShader();
}

bool corner_pin_input_rasters_apply(const core::DrawItem& item, bool shared_only) noexcept {
  if (shared_only || core::reads_effect_backdrop(item.style_program) || effect_input_sampling() || HistogramRenderScope::inspecting())
    return false;
  bool pinned{};
  for (const auto& style : item.style_program)
    for (const auto& fx : style.effects) {
      if (fx.type == core::EffectType::group || fx.type == core::EffectType::mask) return false;
      if (fx.type != core::EffectType::corner_pin || !effect_is_active(fx)) continue;
      if (fx.group || fx.blend_mode != core::BlendMode::normal || fx.corner_pin_source_bounds.empty()) return false;
      pinned = true;
    }
  return pinned;
}

CornerPinRasters corner_pin_rasters(const core::DrawItem& item, const EffectRaster& output, core::EvaluationQuality quality,
                                    int maximum_dimension, SceneDrawMetrics& metrics) {
  CornerPinRasters plan;
  std::vector<const core::EvaluatedEffect*> pins;
  for (const auto& style : item.style_program)
    for (const auto& fx : style.effects)
      if (fx.type == core::EffectType::corner_pin && effect_is_active(fx)) pins.push_back(&fx);
  if (pins.empty()) return plan;
  std::vector<double> magnifications;
  for (const auto* pin : pins) magnifications.push_back(magnification_of(*pin));
  const double budget = quality == core::EvaluationQuality::final ? kCornerPinFinalBudget : kCornerPinInputBudget;
  for (std::size_t k = 0; k < pins.size(); ++k) {
    const auto& source = pins[k]->corner_pin_source_bounds;
    const double wanted = output.scale * composed_magnification(magnifications, k);
    const double area = std::max(1e-9, source.width * source.height);
    // Within the budget, never below the output's own density.
    double scale = std::max(output.scale, std::min(wanted, std::sqrt(budget / area)));
    auto raster = raster_over(source, scale);
    if (raster.width > maximum_dimension || raster.height > maximum_dimension) {
      scale *= double(maximum_dimension - 4) / std::max(raster.width, raster.height);
      raster = raster_over(source, scale);
      if (scale < output.scale) ++metrics.effect_oversized_clamps;
    }
    plan.pins.push_back(pins[k]->effect);
    plan.rasters.push_back(raster);
  }
  plan.rasters.push_back(output);
  return plan;
}

sk_sp<SkSurface> draw_corner_pin_input_stage(SkCanvas& target, CornerPinRasters& plan, const core::EvaluatedEffect& effect,
                                             const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (plan.next + 1 >= plan.rasters.size() || plan.pins[plan.next] != effect.effect) return nullptr;
  const auto& from = plan.rasters[plan.next];
  const auto& to = plan.rasters[plan.next + 1];
  auto surface = target.makeSurface(working_surface_info(to.width, to.height));
  if (!surface) { ++metrics.effect_surface_failures; return nullptr; }
  ++metrics.effect_surface_allocations; ++metrics.effect_stages;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(from.width) * std::size_t(from.height) * 8U);
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  // A steep pin's far side minifies the dense input: trilinear (mipmapped) sampling filters it.
  const auto sampling = from.scale > to.scale * 1.25 ? SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear)
                                                     : SkSamplingOptions(SkFilterMode::kLinear);
  if (const auto shader = corner_pin_shader(effect, to, from, {}, input, sampling)) {
    SkPaint paint; paint.setShader(shader);
    canvas.drawRect(SkRect::MakeWH(float(to.width), float(to.height)), paint);
  } else if (const auto original = resampled(target, input, from, to, metrics)) {
    ++metrics.effect_surface_failures;  // the stage input stays visible, as on the shared raster
    canvas.drawImage(original, 0, 0);
  }
  ++metrics.draw_calls;
  const bool mixed = effect.opacity < 1 || std::ranges::any_of(effect.parameter_maps, [](const auto& map) { return map.property == "opacity"; });
  if (mixed) apply_effect_opacity(*surface, resampled(target, input, from, to, metrics), effect, to.bounds, to.scale);
  ++plan.next;
  return surface;
}

double corner_pin_raster_scale(const core::DrawItem& item, core::Rect bounds, double scale) {
  std::vector<double> magnifications;
  for (const auto& style : item.style_program)
    for (const auto& fx : style.effects)
      if (fx.type == core::EffectType::corner_pin && fx.enabled && !fx.corner_pin_source_bounds.empty())
        magnifications.push_back(magnification_of(fx));
  // Chained pins compose: two 2x pins need 4x.
  const double magnification = composed_magnification(magnifications, 0);
  if (magnification <= 1) return scale;
  // The stage shares one raster for its input and output: the extra resolution multiplies the
  // whole effect raster, so it stays within a pixel budget (never below the device scale).
  const double pixels = std::max(1., bounds.width * bounds.height * scale * scale);
  return scale * std::clamp(std::sqrt(kCornerPinRasterBudget / pixels), 1., magnification);
}
} // namespace vecto::renderer::detail
