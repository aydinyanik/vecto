#include "vecto/core/corner_pin.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/tracking_surface.hpp"
#include <algorithm>
#include <array>

namespace vecto::core {
namespace {
std::array<Point, 4> corners_of(Rect source) noexcept {
  return {{{source.x, source.y}, {source.x + source.width, source.y},
      {source.x + source.width, source.y + source.height}, {source.x, source.y + source.height}}};
}
}  // namespace

std::array<Point, 4> corner_pin_deltas(const CornerPinSettings& pins, Rect source) noexcept {
  const auto incoming = corners_of(source);
  const bool destinations = pins.coordinate_mode == CornerPinCoordinateMode::destinations;
  std::array<Point, 4> deltas{};
  for (std::size_t i = 0; i < deltas.size(); ++i) {
    deltas[i] = {pins.*corner_pin_coordinates[i * 2], pins.*corner_pin_coordinates[i * 2 + 1]};
    if (destinations) deltas[i] = {deltas[i].x - incoming[i].x, deltas[i].y - incoming[i].y};
  }
  return deltas;
}
std::array<Point, 4> corner_pin_quad(const CornerPinSettings& pins, Rect source, double strength) noexcept {
  auto points = corners_of(source);
  const auto deltas = corner_pin_deltas(pins, source);
  for (std::size_t i = 0; i < points.size(); ++i) {
    points[i].x += deltas[i].x * strength;
    points[i].y += deltas[i].y * strength;
  }
  return points;
}
TrackingLens corner_pin_lens(const CornerPinSettings& pins) noexcept {
  TrackingLens lens;
  lens.focal = pins.lens_focal; lens.center = {pins.lens_center_x, pins.lens_center_y};
  lens.model = pins.lens_model;
  lens.k1 = pins.lens_k1; lens.k2 = pins.lens_k2; lens.k3 = pins.lens_k3; lens.p1 = pins.lens_p1; lens.p2 = pins.lens_p2;
  lens.known = !lens_identity(lens.model, lens.terms());
  lens.aspect = pins.lens_aspect; lens.skew = pins.lens_skew;
  return lens;
}
std::optional<Point> corner_pin_point(const CornerPinSettings& pins, Rect source, double strength, Point uv) noexcept {
  return surface_point(corner_pin_quad(pins, source, strength), uv, corner_pin_lens(pins));
}
Point corner_pin_rest(CornerPinCoordinateMode mode, Rect source, std::size_t corner) noexcept {
  if (mode != CornerPinCoordinateMode::destinations || corner > 3) return {};
  return corners_of(source)[corner];
}
std::array<double, 8> corner_pin_coordinates_for(CornerPinCoordinateMode mode, Rect source,
                                                 const std::array<Point, 4>& quad) noexcept {
  const auto incoming = corners_of(source);
  const bool destinations = mode == CornerPinCoordinateMode::destinations;
  std::array<double, 8> values{};
  for (std::size_t i = 0; i < 4; ++i) {
    values[i * 2] = destinations ? quad[i].x : quad[i].x - incoming[i].x;
    values[i * 2 + 1] = destinations ? quad[i].y : quad[i].y - incoming[i].y;
  }
  return values;
}
double corner_pin_magnification(const CornerPinSettings& pins, Rect source, double strength) noexcept {
  if (!(source.width > 0) || !(source.height > 0)) return 1;
  const auto quad = corner_pin_quad(pins, source, std::clamp(strength, 0., 1.));
  // A folded or collapsed cage draws nothing (the shader rejects it): no extra resolution.
  int positive{}, negative{};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto& a = quad[i]; const auto& b = quad[(i + 1) % 4]; const auto& c = quad[(i + 2) % 4];
    const double cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
    positive += cross > 1e-9; negative += cross < -1e-9;
  }
  if (positive != 4 && negative != 4) return 1;
  // The quad's homography maps the unit square; the source rectangle maps onto it affinely.
  const auto homography = surface_homography(quad);
  if (!homography) return 1;
  // Spectral norm of the local Jacobian (the largest singular value) at unit-square point (u, v).
  bool singular{};
  const auto norm = [&](double u, double v) {
    const auto du = homography->differential({u, v}, {1. / source.width, 0});
    const auto dv = homography->differential({u, v}, {0, 1. / source.height});
    if (!du || !dv) { singular = true; return 1.; }
    const double a = du->x * du->x + du->y * du->y, b = du->x * dv->x + du->y * dv->y, c = dv->x * dv->x + dv->y * dv->y;
    const double largest = std::sqrt(std::max(0., (a + c) / 2 + std::sqrt(std::max(0., (a - c) * (a - c) / 4 + b * b))));
    return std::isfinite(largest) ? largest : 1.;
  };
  // A convex quad's projective map reaches its largest local scale on the boundary, though not
  // necessarily at a vertex: sweep each edge in 16 steps, then refine around the best sample by a
  // golden-section search (vecto.corner_pin.core compares it with a dense boundary sweep).
  double peak = std::max(1., norm(.5, .5));
  constexpr std::array<Point, 4> corners{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
  for (std::size_t edge = 0; edge < 4; ++edge) {
    const auto a = corners[edge], b = corners[(edge + 1) % 4];
    const auto along = [&](double t) { return norm(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t); };
    constexpr int steps = 16;
    int best = 0; double best_value = 0;
    for (int i = 0; i <= steps; ++i)
      if (const double value = along(double(i) / steps); value > best_value) { best_value = value; best = i; }
    double low = std::max(0., double(best - 1) / steps), high = std::min(1., double(best + 1) / steps);
    constexpr double ratio = 0.6180339887498949;
    for (int i = 0; i < 24; ++i) {
      const double left = high - ratio * (high - low), right = low + ratio * (high - low);
      if (along(left) < along(right)) low = left; else high = right;
    }
    peak = std::max({peak, best_value, along((low + high) / 2)});
  }
  if (singular) return 1;
  return std::min(peak, kCornerPinMaxMagnification);
}
double corner_pin_peak_strength(const EvaluatedEffect& effect) noexcept {
  double strength = effect.corner_pin.strength;
  for (const auto& map : effect.parameter_maps)
    if (map.property == "corner_pin.strength") strength = std::max(strength, map.support_maximum);
  return std::clamp(strength, 0., 1.);
}
Rect corner_pin_effect_bounds(Rect input, const EvaluatedEffect& effect, AffineTransform matrix) noexcept {
  const auto to_owner = inverse(matrix);
  if (!to_owner) return input;
  const Rect source = effect.corner_pin_source_bounds.empty()
      ? transformed_bounds(input, *to_owner) : effect.corner_pin_source_bounds;
  double left = input.x, top = input.y, right = input.x + input.width, bottom = input.y + input.height;
  // Retain the input for Strength/Opacity blending. Convex cages have no projective
  // horizon, so their corner extrema bound the complete warped raster.
  const auto include = [&](Point pin) {
    const auto p = transform_point(matrix, pin);
    left = std::min(left, p.x); top = std::min(top, p.y);
    right = std::max(right, p.x); bottom = std::max(bottom, p.y);
  };
  const auto strength = corner_pin_peak_strength(effect);
  for (const auto pin : corner_pin_quad(effect.corner_pin, source, strength)) include(pin);
  // A lens bends the edges (outward under barrel distortion): sweep them, with a small margin
  // for the bulge between samples.
  if (tracking_lens_active(corner_pin_lens(effect.corner_pin))) {
    constexpr int steps = 32;
    constexpr std::array<Point, 4> unit{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    for (std::size_t edge = 0; edge < 4; ++edge)
      for (int i = 1; i < steps; ++i) {
        const double t = double(i) / steps;
        const auto a = unit[edge], b = unit[(edge + 1) % 4];
        if (const auto p = corner_pin_point(effect.corner_pin, source, strength, {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t})) include(*p);
      }
    const double pad = .01 * std::max(right - left, bottom - top);
    left -= pad; top -= pad; right += pad; bottom += pad;
  }
  return {left, top, right - left, bottom - top};
}
std::optional<Point> corner_pin_source_point(const EvaluatedEffect& effect, Point local, bool beyond_input) noexcept {
  const auto& source = effect.corner_pin_source_bounds;
  if (!(source.width > 0) || !(source.height > 0)) return std::nullopt;
  const auto quad = corner_pin_quad(effect.corner_pin, source, std::clamp(effect.corner_pin.strength, 0., 1.));
  const auto uv = surface_uv(quad, local, corner_pin_lens(effect.corner_pin));
  if (!uv || !(beyond_input || (uv->x >= 0 && uv->x <= 1 && uv->y >= 0 && uv->y <= 1))) return std::nullopt;
  return Point{source.x + uv->x * source.width, source.y + uv->y * source.height};
}
std::optional<Rect> corner_pin_source_in(const EvaluatedScene& scene, const Uuid& effect) noexcept {
  const auto in = [&](const auto& styles) -> std::optional<Rect> {
    for (const auto& style : styles)
      for (const auto& fx : style.effects)
        if (fx.effect == effect && fx.type == EffectType::corner_pin && !fx.corner_pin_source_bounds.empty())
          return fx.corner_pin_source_bounds;
    return std::nullopt;
  };
  for (const auto& item : scene.items)
    if (const auto found = in(item.style_program)) return found;
  for (const auto& scope : scene.paint_scopes)
    if (const auto found = in(scope.filters)) return found;
  return std::nullopt;
}
} // namespace vecto::core
