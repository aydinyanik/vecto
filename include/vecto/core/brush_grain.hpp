#pragma once
#include "vecto/core/brush_behavior.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>

// Grain arithmetic shared by the vector CPU reference, the raster kernel and the
// Dual Brush. The Skia shader (src/renderer/skia_brush_texture.cpp) mirrors it.
namespace vecto::core {

// Canvas (paper) grain: scale 1 spans this many document units at any brush width.
inline constexpr double kBrushPaperTile = 64;

// Side contact develops within a normal pen lean (0..45 degrees), rather than
// requiring a nearly horizontal pen. Keep the recorded angular input unchanged
// for size, direction and cut-off; only the contact shading gets this response.
// `tilt` is the signal after the brush's Tilt cut-off (brush_tilt_signal). A
// cut-off that starts later than a 35 degree lean leaves less than that before
// the 60 degrees a tablet pen can reach, so the contact then completes within
// kBrushLateLeanDegrees of the cut-off.
inline constexpr double kBrushLateLeanDegrees = 10;
inline double brush_tilt_shading_amount(double tilt, double strength, double cutoff_degrees) noexcept {
  const double range = cutoff_degrees > 0 ? std::min(cutoff_degrees, 90.0) : 90.0;
  const double travel = std::max(range - 45, kBrushLateLeanDegrees);
  const double contact = std::clamp(tilt * (range / travel), 0.0, 1.0);
  return std::clamp(strength, 0.0, 1.0) * contact * contact * (3 - 2 * contact);
}

// A brush without grain in its tip has no marks for the lean to pack or open,
// so the lean shapes the tip's contact itself, as the side of a pencil lead
// does. The point bears the load: it keeps a firm edge, which moves in from the
// rim to kBrushLeanPoint tip radii from the centre as the pen leans. From there
// the contact stays down for kBrushLeanBody of the way to the lifted rim and
// has lifted off the page by kBrushLeanReach of it, before a soft tip's own
// rim thins the coverage. `side` runs from -1 at the rim under the point to 1
// at the lifted rim; zero lean is identity.
inline constexpr double kBrushLeanPoint = .25;
inline constexpr double kBrushLeanEdge = .05;  // half the width of the point's edge, tip radii
inline constexpr double kBrushLeanBody = .35;
inline constexpr double kBrushLeanReach = .8;
template<class T> T brush_lean_point(T amount) noexcept {
  return -std::lerp(T(1 + kBrushLeanEdge), T(kBrushLeanPoint), std::clamp(amount, T(0), T(1)));
}
// The point's edge: 0 outside it, 1 within the contact.
template<class T> T brush_lean_edge(T side, T amount) noexcept {
  if (amount <= T(0)) return T(1);
  const T firm = std::clamp((side - brush_lean_point(amount)) / T(2 * kBrushLeanEdge) + T(.5), T(0), T(1));
  return firm * firm * (T(3) - T(2) * firm);
}
// How far the contact has lifted off the page: 0 along the body, `amount` from
// kBrushLeanReach on.
template<class T> T brush_lean_lift(T side, T amount) noexcept {
  const T lean = std::clamp(amount, T(0), T(1));
  if (lean <= T(0)) return T(0);
  const T point = brush_lean_point(lean);
  const T reach = std::clamp(((side - point) / (T(1) - point) - T(kBrushLeanBody)) / T(kBrushLeanReach - kBrushLeanBody),
                             T(0), T(1));
  return lean * reach * reach * (T(3) - T(2) * reach);
}
// A round lead also curves away from the page across the lean. `cross` is the
// tip's coordinate across the lean, -1 to 1: the contact stays down to
// kBrushLeanFlank of the way from the tip's middle to its rim and has lifted
// off by kBrushLeanFlankReach of it.
inline constexpr double kBrushLeanFlank = .45;
inline constexpr double kBrushLeanFlankReach = .85;
template<class T> T brush_lean_flank(T cross, T amount) noexcept {
  const T lean = std::clamp(amount, T(0), T(1));
  const T reach = std::clamp((std::abs(cross) - T(kBrushLeanFlank)) / T(kBrushLeanFlankReach - kBrushLeanFlank), T(0), T(1));
  return lean * reach * reach * (T(3) - T(2) * reach);
}
// On paper (the brush's canvas dry grain image) a lifted contact touches fewer
// peaks of the tooth and leaves each mark it makes whole: `height` takes pigment
// where it stands above the lift, so the marks thin out and do not fade. Grain
// heights within kBrushLeanGrain below the lift form the marks' edges.
inline constexpr double kBrushLeanGrain = .05;
template<class T> T brush_lean_marks(T height, T lift) noexcept {
  const T mark = std::clamp((height - lift) / T(kBrushLeanGrain) + T(1), T(0), T(1));
  return mark * mark * (T(3) - T(2) * mark);
}
// Without paper under the tip the lifted side loses coverage instead, up to
// kBrushLeanFade of it.
inline constexpr double kBrushLeanFade = .8;
template<class T> T brush_lean_contact(T side, T amount) noexcept {
  return brush_lean_edge(side, amount) * (T(1) - T(kBrushLeanFade) * brush_lean_lift(side, amount));
}

// Whether the lean shapes the tip's contact (brush_lean_contact): Tilt shading
// on a brush with no texture layer in the tip.
inline bool brush_lean_shapes_contact(double tilt_shading, const std::vector<BrushTextureLayer>& layers) noexcept {
  return tilt_shading > 0 && std::ranges::none_of(layers, [](const BrushTextureLayer& layer) {
    return layer.enabled && layer.opacity > 0 && layer.space == BrushMappingSpace::tip;
  });
}

// How far the tip's centre moves towards the lean, in tip radii, so that the
// point's edge stays under the pen while the contact extends below its side.
inline double brush_lean_offset(double amount) noexcept {
  return kBrushLeanPoint * std::clamp(amount, 0.0, 1.0);
}

// Contact pressure changes which grain marks deposit pigment. A narrow coverage
// threshold packs the loaded side and opens pores on the lifted side; surviving
// marks keep their pigment instead of receiving an opacity ramp. Zero is identity.
template<class T> T brush_contact_shading(T coverage, T side, T amount) noexcept {
  const T edge = std::clamp(T(.5) + T(.5) * side, T(0), T(1));
  const T strength = std::clamp(amount, T(0), T(1));
  const T lift = T(1) - edge;
  const T threshold = T(.5) + strength * (T(.49) - T(3.04) * lift * lift * lift * lift);
  return std::clamp((coverage - threshold) * (T(1) + T(63) * strength) + T(.5), T(0), T(1));
}

// Dry pigment touches the highest grain peaks first. Strength is contact load,
// not pigment transparency. Tilt concentrates that load at a narrow contact edge
// and leaves a broad, sparsely deposited side. Zero load deposits nothing.
template<class T> T brush_grain_deposition(T height, T load, T side = T(0), T tilt = T(0), T softness = T(0)) noexcept {
  const T lift = T(1) - std::clamp(T(.5) + T(.5) * side, T(0), T(1));
  const T squared = lift * lift;
  const T sharp = T(.1) + T(6.4) * squared * squared * squared;
  // A soft contact needs a broad intermediate-density region as well as soft
  // grain edges. Keep the loaded edge's contact load, and open pores gradually
  // across the lifted side instead of dropping directly into a sparse fringe.
  const T broad = T(6.5) * squared * squared * squared + T(3) * lift * (T(1) - lift) * (T(1) - lift);
  const T profile = std::lerp(sharp, broad, std::clamp(softness, T(0), T(1)));
  const T contact = std::lerp(T(.3), profile, std::clamp(tilt, T(0), T(1)));
  const T threshold = T(1) - std::clamp(load, T(0), T(1)) * contact;
  if (softness <= T(0)) return std::clamp((height - threshold) * T(128), T(0), T(1));
  // Widen the grain's contact boundary, not the whole mark's opacity. Bound the
  // transition by the available height range so light pressure keeps solid peaks
  // and zero pressure remains empty. The centered cubic removes the sharp cutoff.
  const T center = threshold + T(1.0 / 256);
  if (center >= T(1)) return T(0);
  if (center <= T(0)) return T(1);
  const T width = std::min(std::lerp(T(1.0 / 128), T(.5), std::clamp(softness, T(0), T(1))),
                           T(2) * std::min(center, T(1) - center));
  const T t = std::clamp((height - center) / width + T(.5), T(0), T(1));
  return t * t * (T(3) - T(2) * t);
}

// Dry grain on a canvas or along-stroke layer is contact, not a fixed mask: the
// stroke's accumulated coverage fills it. A mark in full contact takes the whole
// coverage and an untouched pore stays empty, as a mask would. Partial contact
// takes pigment in proportion while coverage is thin, so a light stroke keeps
// the grain's texture, and fills as coverage builds, so firm or repeated contact
// packs the grain. The fill is bounded, which keeps some grain under a fully
// covering stroke.
template<class T> T brush_grain_buildup(T coverage, T contact) noexcept {
  if (contact <= T(0) || coverage <= T(0)) return T(0);
  if (contact >= T(1)) return coverage;
  const T bounded = std::min(coverage, T(255.0 / 256));
  return coverage * (T(1) - std::pow(T(1) - bounded, contact)) / bounded;
}

// Height blend: the grain is a relief and a dab's coverage (the tip's shape times
// its flow) is how high the paint stands. Paint lies where it rises over the
// grain (white grain lies lowest), whole: a lightly loaded brush and the rim of
// a soft tip reach only the lowest grain and leave opaque marks with open pores
// between them, as dry paint dragged over paper does, and a loaded brush covers.
// kBrushHeightEdge is the width of the marks' edges; grain shallower than that
// keeps the tip's falloff. `amount` blends from the plain mask (0) to the relief (1).
inline constexpr double kBrushHeightEdge = .08;
template<class T> T brush_grain_height(T coverage, T value, T amount) noexcept {
  const T plain = coverage * value;
  const T depth = T(1) - value;
  if (amount <= T(0) || coverage <= T(0) || depth <= T(0)) return plain;
  const T edge = T(kBrushHeightEdge);
  const T t = std::clamp((coverage - depth) / (T(2) * edge) + T(.5), T(0), T(1));
  const T risen = t * t * (T(3) - T(2) * t);
  const T relief = coverage + (risen - coverage) * std::min(depth / edge, T(1));
  return plain + (relief - plain) * std::min(amount, T(1));
}

// Whether a stroke's texture layers hold dry grain on a canvas or along-stroke
// layer, whose combined value is then contact for brush_grain_buildup.
inline bool brush_grain_builds_up(const std::vector<BrushTextureLayer>& layers) noexcept {
  return std::ranges::any_of(layers, [](const BrushTextureLayer& layer) {
    return layer.deposition && layer.space != BrushMappingSpace::tip;
  });
}

// Combines coverage `a` with a mask value `b`; both lie in [0, 1].
template<class T> T brush_mask_blend(T a, T b, BrushMaskBlend mode) noexcept {
  constexpr T zero{0}, one{1}, half{.5};
  switch (mode) {
    case BrushMaskBlend::screen: return one - (one - a) * (one - b);
    case BrushMaskBlend::overlay: return a < half ? 2 * a * b : one - 2 * (one - a) * (one - b);
    case BrushMaskBlend::subtract: return std::max(zero, a - b);
    case BrushMaskBlend::minimum: return std::min(a, b);
    case BrushMaskBlend::maximum: return std::max(a, b);
    case BrushMaskBlend::color_burn: return b <= zero ? (a >= one ? one : zero) : one - std::min(one, (one - a) / b);
    case BrushMaskBlend::linear_burn: return std::max(zero, a + b - one);
    case BrushMaskBlend::color_dodge: return b >= one ? (a <= zero ? zero : one) : std::min(one, a / (one - b));
    case BrushMaskBlend::add: return std::min(one, a + b);
    case BrushMaskBlend::difference: return std::abs(a - b);
    case BrushMaskBlend::exclusion: return a + b - 2 * a * b;
    case BrushMaskBlend::hard_light: return b < half ? 2 * a * b : one - 2 * (one - a) * (one - b);
    case BrushMaskBlend::soft_light: {
      if (b <= half) return a - (one - 2 * b) * a * (one - a);
      const T d = a <= T(.25) ? ((16 * a - 12) * a + 4) * a : std::sqrt(a);
      return a + (2 * b - one) * (d - a);
    }
    case BrushMaskBlend::linear_light: return std::clamp(a + 2 * b - one, zero, one);
    case BrushMaskBlend::divide: return b <= zero ? (a > zero ? one : zero) : std::min(one, a / b);
    default: return a * b;
  }
}

// Brightness shifts and contrast scales the grain around mid-gray, both in [-1, 1].
// Zero leaves the value untouched (no clamp), so defaults reproduce old output.
template<class T> T brush_grain_value(T value, T brightness, T contrast) noexcept {
  if (brightness == T(0) && contrast == T(0)) return value;
  const T k = contrast >= T(0) ? T(1) / std::max(T(1e-3), T(1) - contrast) : T(1) + contrast;
  return std::clamp((value - T(.5)) * k + T(.5) + brightness, T(0), T(1));
}

// Grain tile size: along-stroke and tip grain blend geometrically from the paper
// size (zoom 0) to the brush size (zoom 1). `paper` is kBrushPaperTile in the
// units of `brush_size` (document units on vector strokes, pixels on raster).
inline double brush_grain_tile(const BrushTextureLayer& layer, double scale, double brush_size,
                               double paper = kBrushPaperTile) noexcept {
  if (layer.space == BrushMappingSpace::canvas) return paper * scale;
  const double zoom = std::clamp(layer.zoom, 0., 1.);
  if (zoom >= 1) return brush_size * scale;
  return scale * std::pow(paper, 1 - zoom) * std::pow(std::max(brush_size, 1e-6), zoom);
}

// Texture units one grain period spans: images tile once per unit, procedural
// grain repeats every 16 units in its raster bake (kPaintTexturePeriod).
inline double brush_grain_period(const BrushTextureLayer& layer) noexcept { return layer.image.pixels.empty() ? 16 : 1; }

// Per-stroke random grain offset in texture units: up to `offset_jitter` texture
// periods, keyed by the stroke seed and the layer's stable ID.
inline std::array<double, 2> brush_grain_offset(const BrushTextureLayer& layer, std::uint64_t seed, double period) noexcept {
  if (!(layer.offset_jitter > 0)) return {0, 0};
  std::uint64_t key = 1469598103934665603ULL;
  for (const char c : std::string_view(layer.id.text())) key = (key ^ std::uint8_t(c)) * 1099511628211ULL;
  const double amount = std::clamp(layer.offset_jitter, 0., 1.) * period;
  return {brush_random(seed, std::size_t(key), 310) * amount, brush_random(seed, std::size_t(key), 311) * amount};
}

// Burnt Edges: the paint under a stroke's partly covered edge (`coverage` in
// [0, 1]) is darkened by the stroke color, most at half coverage. `under` and
// `paint` are straight color channels; returns the burnt channel.
template<class T> T brush_burnt_channel(T under, T paint, BrushBurntBlend mode) noexcept {
  const auto blend = mode == BrushBurntBlend::linear_burn ? BrushMaskBlend::linear_burn
      : mode == BrushBurntBlend::color_burn ? BrushMaskBlend::color_burn : BrushMaskBlend::multiply;
  return brush_mask_blend(under, paint, blend);
}
template<class T> T brush_burnt_weight(T amount, T coverage) noexcept {
  return amount * T(4) * coverage * (T(1) - coverage);
}

}  // namespace vecto::core
