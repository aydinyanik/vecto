#pragma once
#include "vecto/core/brush_behavior.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/brush.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::geometry {
core::BrushInput brush_input(const core::EvaluatedAppearanceEntry& entry,double pressure,double u,
    core::Point tangent,std::size_t contour,core::BrushControl control);
// Tilt Size Compression: tilting shrinks the tip by up to this fraction, on top
// of (and independent of) whatever input drives Size. 1 without tilt data.
double brush_tilt_compression(const core::EvaluatedAppearanceEntry& entry,double u);
constexpr std::size_t no_stamp = std::size_t(-1);
// Independent per-stamp variation is keyed by the stamp's ordinal, not by its
// normalized position: stamp positions divided by a length that shifts with
// quality, trims or extensions would otherwise re-roll every random value.
// Shape Count's extra dabs at one spacing step carry their copy number in the
// stamp ordinal's high bits, so each copy draws its own variation.
constexpr unsigned brush_copy_shift = 48;
constexpr std::size_t brush_copy_stamp(std::size_t stamp, std::size_t copy) noexcept {
  return copy == 0 ? stamp : stamp | (copy << brush_copy_shift);
}
constexpr std::size_t brush_variation_lane(std::size_t channel, std::size_t stamp) noexcept {
  return channel + 100 + (stamp == no_stamp ? 0 : (stamp >> brush_copy_shift) * 997);
}
inline double brush_variation(const core::EvaluatedAppearanceEntry& entry,std::size_t channel,double u,
    std::size_t stamp=no_stamp) {
  const auto& mapping=entry.brush_behavior.get().mappings[channel];
  const bool per_stroke=entry.brush_variation_sampling==core::BrushVariationSampling::per_stroke;
  if(stamp!=no_stamp && !per_stroke && mapping.variation_method==core::BrushVariationMethod::independent)
    return core::brush_random(std::uint64_t(entry.brush_seed),stamp,channel+100);
  return core::sample_brush_variation(mapping,u,std::uint64_t(entry.brush_seed),brush_variation_lane(channel,stamp),per_stroke);
}
// Dabs per spacing step: Shape Count, randomly reduced by Count Jitter.
inline std::size_t brush_shape_copies(double count, double jitter, std::uint64_t seed, std::size_t stamp) noexcept {
  const auto n = static_cast<std::size_t>(std::clamp(std::lround(count), 1L, 16L));
  if (n == 1 || !(jitter > 0)) return n;
  const double drop = std::floor(std::clamp(jitter, 0.0, 1.0) * double(n) * core::brush_random(seed, stamp, 71));
  return std::max<std::size_t>(1, n - static_cast<std::size_t>(drop));
}
// Random per-dab mirroring: lane 72 flips along the tip, lane 73 across it.
inline bool brush_flip_jitter(double probability, std::uint64_t seed, std::size_t stamp, std::size_t lane) noexcept {
  return probability > 0 && core::brush_random(seed, stamp, lane) < probability;
}
// Random start angle per stroke, in degrees (the seed changes per stroke when randomized).
inline double brush_start_angle(bool randomize, std::uint64_t seed) noexcept {
  return randomize ? 360 * core::brush_random(seed, 0, 74) : 0;
}
// Shapes a linear taper ramp (0 at the tip, 1 at full size): Tip Sharpness
// hollows the ramp toward a needle point, and Taper Pressure lets light pen
// pressure deepen the taper in proportion to how far into it a point lies.
inline double brush_taper_shape(double ramp, double sharpness, double pressure, double pressure_amount) noexcept {
  double t = std::clamp(ramp, 0.0, 1.0);
  if (sharpness > 0) t = std::pow(t, 1 + 3 * std::clamp(sharpness, 0.0, 1.0));
  if (pressure_amount > 0) t *= std::lerp(1.0, std::clamp(pressure, 0.0, 1.0), std::clamp(pressure_amount, 0.0, 1.0) * (1 - t));
  return t;
}
inline double brush_taper_alpha(double taper, double amount) noexcept {
  return amount > 0 ? std::lerp(1.0, std::clamp(taper, 0.0, 1.0), std::clamp(amount, 0.0, 1.0)) : 1.0;
}
inline double brush_channel(const core::EvaluatedAppearanceEntry& entry, std::size_t channel,
    double base, double pressure, double u, core::Point tangent = {1, 0}, bool relative = false,std::size_t contour=0,
    std::size_t stamp=no_stamp) {
  const auto& mapping=entry.brush_behavior.get().mappings[channel];
  if(!mapping.active())return base;
  return core::sample_brush_mapping(mapping, base, brush_input(entry,pressure,u,tangent,contour,mapping.control),
      !mapping.varies() ? .5:brush_variation(entry,channel,u,stamp), relative);
}
inline core::Point brush_source_point(const core::EvaluatedAppearanceEntry& entry, core::Point p) {
  switch (entry.brush_direction) {
    case core::BrushDirection::left: p = {-p.x, -p.y}; break;
    case core::BrushDirection::up: p = {-p.y, p.x}; break;
    case core::BrushDirection::down: p = {p.y, -p.x}; break;
    default: break;
  }
  if (entry.brush_flip_along) p.x = -p.x;
  if (entry.brush_flip_across) p.y = -p.y;
  return p;
}
inline double brush_art_position(const core::EvaluatedAppearanceEntry& entry, double at, double natural_length, double length) {
  const double ratio = natural_length / std::max(length, .0001);
  if (entry.brush_fitting == core::BrushFitting::proportional) return .5 + (at - .5) * std::min(1., ratio);
  if (entry.brush_fitting != core::BrushFitting::guides) return at;
  const double start = std::min(entry.brush_guide_start, entry.brush_guide_end);
  const double end = std::max(entry.brush_guide_start, entry.brush_guide_end);
  const double cap_scale = std::min(ratio, 1. / std::max(.0001, start + 1 - end));
  if (at < start) return at * cap_scale;
  if (at > end) return 1 - (1 - at) * cap_scale;
  return std::lerp(start * cap_scale, 1 - (1 - end) * cap_scale, (at - start) / std::max(.0001, end - start));
}
// Analytic tips have an eight-width-long source envelope. Fit its taper caps in
// the same source space as captured artwork, leaving recorded tablet input in path space.
inline double brush_shape_position(const core::EvaluatedAppearanceEntry& entry,double u,double length) {
  const double ratio=entry.stroke_width*8/std::max(.0001,length);
  if(entry.brush_fitting==core::BrushFitting::proportional)
    return .5+(u-.5)/std::max(.0001,std::min(1.,ratio));
  if(entry.brush_fitting!=core::BrushFitting::guides)return u;
  const double a=std::min(entry.brush_guide_start,entry.brush_guide_end);
  const double b=std::max(entry.brush_guide_start,entry.brush_guide_end);
  const double scale=std::max(.0001,std::min(ratio,1/std::max(.0001,a+1-b)));
  const double start=a*scale,end=1-(1-b)*scale;
  if(u<start)return u/scale;
  if(u>end)return 1-(1-u)/scale;
  return std::lerp(a,b,(u-start)/std::max(.0001,end-start));
}
// Stroke-color colorization and hue/saturation/brightness variation of one mark
// color, shared by vector marks and raster dabs. The result is sRGB.
core::Color brush_vary_color(core::Color original, core::Color stroke, core::BrushColorization mode,
    double hue, double saturation, double brightness);
// Secondary color mixing: blends the Stroke color toward the brush's secondary
// color in linear light (alpha included). Colorization then treats the result as
// the Stroke color, so vector marks and raster dabs agree. The result is linear.
inline core::Color brush_secondary_blend(core::Color primary, core::Color secondary, double mix) {
  const auto a=core::color_in_space(primary,core::ColorSpace::linear_srgb);
  if(mix<=0)return a;
  const auto b=core::color_in_space(secondary,core::ColorSpace::linear_srgb);
  const double t=std::min(mix,1.);
  return {std::lerp(a.red,b.red,t),std::lerp(a.green,b.green,t),std::lerp(a.blue,b.blue,t),
      std::lerp(a.alpha,b.alpha,t),core::ColorSpace::linear_srgb};
}
void finish_brush_coverage(BrushCoverage& coverage, const core::EvaluatedAppearanceEntry& entry,
    const ArcLengthTable& table, const BrushCoverage* secondary, const core::AffineTransform& to_field);
}  // namespace vecto::geometry
