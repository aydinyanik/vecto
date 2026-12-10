#include "vecto/core/evaluator.hpp"
#include "vecto/core/blend_sources.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "morph_evaluator.hpp"
#include "morph_topology.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <set>

namespace vecto::core {

bool blend_source_contains(const Document& document, const Uuid& root,
                           const Uuid& node) {
  for (std::optional<Uuid> cursor = node; cursor;
       cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}

std::vector<const DrawItem*> collect_blend_source_items(
    const Document& document, const Uuid& root,
    const std::vector<DrawItem>& items) {
  std::vector<const DrawItem*> result;
  for (const auto& item : items)
    if (item.path && !item.path->elements.empty() &&
        blend_source_contains(document, root, item.owner))
      result.push_back(&item);
  return result;
}

namespace {

struct Cubic final { Point start, c1, c2, end; };
struct CubicContour final { std::vector<Cubic> segments; bool closed{}; };

Point mix(Point a, Point b, double t) noexcept {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}
double mix(double a, double b, double t) noexcept { return a + (b - a) * t; }

bool finite(Point value) noexcept {
  return is_finite(value.x) && is_finite(value.y);
}

std::optional<CubicContour> cubics(const CanonicalPath& path) {
  CubicContour result;
  Point current{};
  Point contour_start{};
  bool began{};
  bool ended{};
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        if (began || ended) return std::nullopt;
        current = contour_start = element.points[0];
        began = true;
        break;
      case PathVerb::line: {
        if (!began) return std::nullopt;
        const Point end = element.points[0];
        result.segments.push_back(
            {current, mix(current, end, 1.0 / 3.0),
             mix(current, end, 2.0 / 3.0), end});
        current = end;
        break;
      }
      case PathVerb::quadratic: {
        if (!began) return std::nullopt;
        const Point control = element.points[0];
        const Point end = element.points[1];
        result.segments.push_back(
            {current, mix(current, control, 2.0 / 3.0),
             mix(end, control, 2.0 / 3.0), end});
        current = end;
        break;
      }
      case PathVerb::cubic:
        if (!began) return std::nullopt;
        result.segments.push_back(
            {current, element.points[0], element.points[1], element.points[2]});
        current = element.points[2];
        break;
      case PathVerb::close:
        if (!began || ended) return std::nullopt;
        if (current != contour_start)
          result.segments.push_back(
              {current, mix(current, contour_start, 1.0 / 3.0),
               mix(current, contour_start, 2.0 / 3.0), contour_start});
        result.closed = true;
        ended = true;
        current = contour_start;
        break;
    }
  }
  if (!began || result.segments.empty()) return std::nullopt;
  return result;
}

CubicContour aligned(CubicContour source, std::size_t start, bool reverse) {
  const std::size_t count = source.segments.size();
  if (!source.closed) {
    if (reverse) {
      std::vector<Cubic> output;
      output.reserve(count);
      for (auto it = source.segments.rbegin(); it != source.segments.rend(); ++it)
        output.push_back({it->end, it->c2, it->c1, it->start});
      source.segments = std::move(output);
    }
    return source;
  }
  start %= count;
  std::vector<Cubic> output;
  output.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    if (!reverse) {
      output.push_back(source.segments[(start + index) % count]);
    } else {
      const auto& piece = source.segments[(start + count - 1 - index) % count];
      output.push_back({piece.end, piece.c2, piece.c1, piece.start});
    }
  }
  source.segments = std::move(output);
  return source;
}

std::pair<Cubic, Cubic> split_cubic(const Cubic& piece, double t) noexcept {
  const Point a = mix(piece.start, piece.c1, t);
  const Point b = mix(piece.c1, piece.c2, t);
  const Point c = mix(piece.c2, piece.end, t);
  const Point d = mix(a, b, t);
  const Point e = mix(b, c, t);
  const Point point = mix(d, e, t);
  return {{piece.start, a, d, point}, {point, e, c, piece.end}};
}

Cubic cubic_interval(const Cubic& piece, double start, double end) noexcept {
  const double bounded_start = std::clamp(start, 0.0, 1.0);
  const double bounded_end = std::clamp(end, bounded_start, 1.0);
  Cubic left = bounded_end < 1.0 ? split_cubic(piece, bounded_end).first : piece;
  if (bounded_start <= 0.0) return left;
  return split_cubic(left, bounded_start / bounded_end).second;
}

struct RationalBoundary final { std::size_t numerator{}, denominator{1}; };

std::vector<double> common_schedule(std::size_t left, std::size_t right) {
  std::vector<RationalBoundary> boundaries;
  boundaries.reserve(left + right + 2);
  for (std::size_t index = 0; index <= left; ++index)
    boundaries.push_back({index, left});
  for (std::size_t index = 0; index <= right; ++index)
    boundaries.push_back({index, right});
  std::ranges::sort(boundaries, [](const auto& a, const auto& b) {
    return a.numerator * b.denominator < b.numerator * a.denominator;
  });
  std::vector<RationalBoundary> unique;
  for (const auto boundary : boundaries)
    if (unique.empty() ||
        unique.back().numerator * boundary.denominator !=
            boundary.numerator * unique.back().denominator)
      unique.push_back(boundary);
  std::vector<double> result;
  result.reserve(unique.size());
  for (const auto boundary : unique)
    result.push_back(static_cast<double>(boundary.numerator) /
                     static_cast<double>(boundary.denominator));
  return result;
}

CubicContour split_to_schedule(CubicContour source,
                               const std::vector<double>& schedule) {
  std::vector<Cubic> output;
  output.reserve(schedule.size() - 1);
  for (std::size_t index = 1; index < schedule.size(); ++index) {
    const double global_start = schedule[index - 1];
    const double global_end = schedule[index];
    const double middle = (global_start + global_end) * 0.5;
    const auto source_index = std::min(source.segments.size() - 1,
        static_cast<std::size_t>(middle * source.segments.size()));
    output.push_back(cubic_interval(source.segments[source_index],
        global_start * source.segments.size() - source_index,
        global_end * source.segments.size() - source_index));
  }
  if (source.closed) output.back().end = output.front().start;
  source.segments = std::move(output);
  return source;
}

void include(Point point, Rect& bounds, bool& first) noexcept {
  if (first) {
    bounds = {point.x, point.y, 0.0, 0.0};
    first = false;
    return;
  }
  const double right = std::max(bounds.x + bounds.width, point.x);
  const double bottom = std::max(bounds.y + bounds.height, point.y);
  bounds.x = std::min(bounds.x, point.x);
  bounds.y = std::min(bounds.y, point.y);
  bounds.width = right - bounds.x;
  bounds.height = bottom - bounds.y;
}

double cubic_component(double p0, double p1, double p2, double p3,
                       double t) noexcept {
  const double u = 1.0 - t;
  return u * u * u * p0 + 3.0 * u * u * t * p1 +
      3.0 * u * t * t * p2 + t * t * t * p3;
}

void include_extrema(const Cubic& value, bool x_axis, Rect& bounds,
                     bool& first) noexcept {
  const auto component = [x_axis](Point point) { return x_axis ? point.x : point.y; };
  const double p0 = component(value.start), p1 = component(value.c1);
  const double p2 = component(value.c2), p3 = component(value.end);
  const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3;
  const double b = 2.0 * (p0 - 2.0 * p1 + p2);
  const double c = p1 - p0;
  std::array<double, 2> roots{std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::quiet_NaN()};
  if (std::abs(a) <= 1.0e-14) {
    if (std::abs(b) > 1.0e-14) roots[0] = -c / b;
  } else {
    const double discriminant = b * b - 4.0 * a * c;
    if (discriminant >= 0.0) {
      const double root = std::sqrt(discriminant);
      roots = {(-b - root) / (2.0 * a), (-b + root) / (2.0 * a)};
    }
  }
  for (const double t : roots) if (t > 0.0 && t < 1.0) {
    include({cubic_component(value.start.x, value.c1.x, value.c2.x, value.end.x, t),
             cubic_component(value.start.y, value.c1.y, value.c2.y, value.end.y, t)},
            bounds, first);
  }
}

Color sample_stops(const std::vector<GradientStop>& stops, double offset,
                   Color fallback) noexcept {
  if (stops.empty()) return fallback;
  if (offset <= stops.front().offset) return stops.front().color;
  if (offset >= stops.back().offset) return stops.back().color;
  for (std::size_t index = 1; index < stops.size(); ++index) {
    if (offset <= stops[index].offset) {
      const auto& a = stops[index - 1];
      const auto& b = stops[index];
      const double range = b.offset - a.offset;
      return interpolate_blend_color(
          a.color, b.color, range <= 0.0 ? 0.0 : gradient_stop_blend(b, (offset - a.offset) / range),
          BlendColorSpace::linear_srgb);
    }
  }
  return stops.back().color;
}

bool gradient(FillMaterialType type) noexcept {
  return type == FillMaterialType::linear_gradient ||
      type == FillMaterialType::radial_gradient ||
      type == FillMaterialType::conic_gradient ||
      type == FillMaterialType::diamond_gradient;
}

FillMaterialIntent interpolate_material(const EvaluatedAppearanceEntry& left,
                                        const EvaluatedAppearanceEntry& right,
                                        double t, bool& supported,
                                        BlendColorInterpolationCache& colors) {
  FillMaterialIntent a = left.material;
  FillMaterialIntent b = right.material;
  if (a.type == FillMaterialType::solid && gradient(b.type)) {
    a = b; a.stops = {{}, {}};
    a.stops[0].offset = 0.0; a.stops[1].offset = 1.0;
    a.stops[0].color = a.stops[1].color = left.color;
  } else if (b.type == FillMaterialType::solid && gradient(a.type)) {
    b = a; b.stops = {{}, {}};
    b.stops[0].offset = 0.0; b.stops[1].offset = 1.0;
    b.stops[0].color = b.stops[1].color = right.color;
  }
  if ((!gradient(a.type) && a.type != FillMaterialType::solid) ||
      (!gradient(b.type) && b.type != FillMaterialType::solid)) {
    supported = false;
    return t < 0.5 ? left.material : right.material;
  }
  // Different gradient families still have a finite editable representation:
  // retain the nearer endpoint's geometry while continuously interpolating
  // mapping and normalized stop colors. This avoids dropping all Blend output.
  FillMaterialIntent result = t < 0.5 ? a : b;
  if (a.type == FillMaterialType::solid && b.type == FillMaterialType::solid)
    return result;
  result.mapping_transform = {
      mix(a.mapping_transform.a, b.mapping_transform.a, t),
      mix(a.mapping_transform.b, b.mapping_transform.b, t),
      mix(a.mapping_transform.c, b.mapping_transform.c, t),
      mix(a.mapping_transform.d, b.mapping_transform.d, t),
      mix(a.mapping_transform.tx, b.mapping_transform.tx, t),
      mix(a.mapping_transform.ty, b.mapping_transform.ty, t)};
  std::set<double> offsets{0.0, 1.0};
  for (const auto& stop : a.stops) offsets.insert(stop.offset);
  for (const auto& stop : b.stops) offsets.insert(stop.offset);
  result.stops.clear();
  std::size_t index{};
  for (double offset : offsets) {
    result.stops.push_back({Uuid{"blend-stop-" + std::to_string(index++)}, offset,
        colors.sample(sample_stops(a.stops, offset, left.color),
                                sample_stops(b.stops, offset, right.color), t)});
  }
  result.sampling.reset();
  return result;
}

Point sample_contour(const CubicContour& contour, double progress,
                     std::size_t start = 0, bool reverse = false) noexcept {
  const double scaled = std::clamp(progress, 0.0, 1.0) *
      static_cast<double>(contour.segments.size());
  const std::size_t index = std::min(contour.segments.size() - 1,
      static_cast<std::size_t>(scaled));
  double local = std::min(1.0, scaled - static_cast<double>(index));
  const auto count = contour.segments.size();
  const auto offset = reverse ? count - 1 - index : index;
  const auto& cubic = contour.segments[(contour.closed ? start + offset : offset) % count];
  if (reverse) local = 1.0 - local;
  return {cubic_component(cubic.start.x, cubic.c1.x, cubic.c2.x,
                          cubic.end.x, local),
          cubic_component(cubic.start.y, cubic.c1.y, cubic.c2.y,
                          cubic.end.y, local)};
}

double correspondence_score(const CubicContour& left,
                            const CubicContour& right,
                            std::size_t start = 0, bool reverse = false) noexcept {
  constexpr std::size_t samples = 8;
  double score{};
  for (std::size_t index = 0; index < samples; ++index) {
    const double progress = static_cast<double>(index) / samples;
    const Point a = sample_contour(left, progress);
    const Point b = sample_contour(right, progress, start, reverse);
    score += (a.x - b.x) * (a.x - b.x) +
             (a.y - b.y) * (a.y - b.y);
  }
  return score;
}

#include "blend_compound_paths.inc"

}  // namespace

AffineTransform interpolate_blend_transform(AffineTransform a, AffineTransform b, double t) noexcept {
  const auto mix = [t](double left, double right) { return left + (right - left) * t; };
  return {mix(a.a, b.a), mix(a.b, b.b), mix(a.c, b.c), mix(a.d, b.d), mix(a.tx, b.tx), mix(a.ty, b.ty)};
}

std::vector<BlendShapeSplineSegment> blend_shape_spline(
    std::span<const AffineTransform> relative, std::span<const Point> centers, BlendSpline mode) {
  if (mode == BlendSpline::linear || relative.size() < 3 || centers.size() != relative.size()) return {};
  const auto values = [&](std::size_t key) {
    const auto& m = relative[key];
    return std::array<double, 6>{m.a, m.b, m.c, m.d, centers[key].x, centers[key].y};
  };
  const std::size_t segments = relative.size() - 1;
  std::array<std::vector<double>, 6> tangents;
  for (std::size_t component = 0; component < 6; ++component) {
    std::vector<double> slopes;
    slopes.reserve(segments);
    for (std::size_t segment = 0; segment < segments; ++segment)
      slopes.push_back(values(segment + 1)[component] - values(segment)[component]);
    tangents[component] = blend_spline_tangents(slopes, mode);
  }
  std::vector<BlendShapeSplineSegment> result(segments);
  for (std::size_t segment = 0; segment < segments; ++segment) {
    for (std::size_t component = 0; component < 6; ++component) {
      result[segment].start_tangent[component] = tangents[component][segment];
      result[segment].end_tangent[component] = tangents[component][segment + 1];
    }
    result[segment].start_center = centers[segment];
    result[segment].end_center = centers[segment + 1];
  }
  return result;
}

AffineTransform blend_shape_spline_transform(
    const BlendShapeSplineSegment& spline, AffineTransform start, AffineTransform end,
    double t) noexcept {
  const auto curve = [&](std::size_t component, double from, double to) {
    return blend_hermite(from, to, spline.start_tangent[component], spline.end_tangent[component], t);
  };
  AffineTransform result = interpolate_blend_transform(start, end, t);
  result.a = curve(0, start.a, end.a);
  result.b = curve(1, start.b, end.b);
  result.c = curve(2, start.c, end.c);
  result.d = curve(3, start.d, end.d);
  const Point& from = spline.start_center;
  const Point& to = spline.end_center;
  result.tx += curve(4, from.x, to.x) - (from.x + (to.x - from.x) * t);
  result.ty += curve(5, from.y, to.y) - (from.y + (to.y - from.y) * t);
  return result;
}

Point blend_shape_spline_center(const BlendShapeSplineSegment& spline, double t) noexcept {
  const Point& from = spline.start_center;
  const Point& to = spline.end_center;
  return {blend_hermite(from.x, to.x, spline.start_tangent[4], spline.end_tangent[4], t),
          blend_hermite(from.y, to.y, spline.start_tangent[5], spline.end_tangent[5], t)};
}

std::optional<BlendContourCorrespondence> infer_blend_correspondence(
    const CanonicalPath& source_a, const CanonicalPath& source_b,
    std::string* diagnostic) {
  const auto fail = [&](std::string value)
      -> std::optional<BlendContourCorrespondence> {
    if (diagnostic) *diagnostic = std::move(value);
    return std::nullopt;
  };
  if (compound_blend(source_a, source_b)) {
    if (!blend_contours(source_a) || !blend_contours(source_b))
      return fail("Blend sources must contain non-empty vector contours");
    if (diagnostic) diagnostic->clear();
    return BlendContourCorrespondence{};
  }
  const auto left = cubics(source_a);
  const auto right = cubics(source_b);
  if (!left || !right)
    return fail("Blend sources must each contain one non-empty contour");
  if (left->closed != right->closed)
    return fail("Blend source contours have incompatible open/closed topology");
  BlendContourCorrespondence best;
  if (!left->closed) {
    best.source_b_reversed =
        correspondence_score(*left, *right, 0, true) < correspondence_score(*left, *right);
  } else {
    double best_score = std::numeric_limits<double>::infinity();
    for (const bool reverse : {false, true})
      for (std::size_t start = 0; start < right->segments.size(); ++start) {
        const double score = correspondence_score(
            *left, *right, start, reverse);
        if (score < best_score) {
          best_score = score;
          best.source_b_start = start;
          best.source_b_reversed = reverse;
        }
      }
  }
  if (diagnostic) diagnostic->clear();
  return best;
}

std::shared_ptr<const CanonicalPath> interpolate_blend_paths(
    const CanonicalPath& source_a, const CanonicalPath& source_b, double t,
    std::size_t start_a, std::size_t start_b, bool reverse_a, bool reverse_b,
    std::string* diagnostic) {
  const auto fail = [&](std::string value) -> std::shared_ptr<const CanonicalPath> {
    if (diagnostic) *diagnostic = std::move(value);
    return {};
  };
  if (!is_finite(t)) return fail("Blend interpolation parameter is non-finite");
  if (compound_blend(source_a, source_b))
    return interpolate_compound_blend(source_a, source_b, t,
                                      reverse_a, reverse_b, diagnostic);
  auto left = cubics(source_a);
  auto right = cubics(source_b);
  if (!left || !right) return fail("Blend sources must each contain one non-empty contour");
  if (left->closed != right->closed)
    return fail("Blend source contours have incompatible open/closed topology");
  if (!left->closed && (start_a != 0 || start_b != 0))
    return fail("Open Blend contours must start at an endpoint");
  *left = aligned(std::move(*left), start_a, reverse_a);
  *right = aligned(std::move(*right), start_b, reverse_b);
  const auto schedule = common_schedule(left->segments.size(),
                                        right->segments.size());
  *left = split_to_schedule(std::move(*left), schedule);
  *right = split_to_schedule(std::move(*right), schedule);
  CanonicalPath output;
  output.fill_rule = source_a.fill_rule;
  Rect bounds{};
  bool first = true;
  std::vector<Cubic> generated;
  generated.reserve(left->segments.size());
  for (std::size_t index = 0; index < left->segments.size(); ++index) {
    const auto& a = left->segments[index];
    const auto& b = right->segments[index];
    Cubic value{mix(a.start, b.start, t), mix(a.c1, b.c1, t),
                mix(a.c2, b.c2, t), mix(a.end, b.end, t)};
    if (!finite(value.start) || !finite(value.c1) || !finite(value.c2) ||
        !finite(value.end)) return fail("Blend interpolation produced non-finite controls");
    generated.push_back(value);
  }
  if (left->closed) generated.back().end = generated.front().start;
  output.elements.push_back({PathVerb::move, {{generated.front().start, {}, {}}}});
  include(generated.front().start, bounds, first);
  for (const auto& value : generated) {
    output.elements.push_back({PathVerb::cubic, {{value.c1, value.c2, value.end}}});
    include(value.end, bounds, first);
    include_extrema(value, true, bounds, first);
    include_extrema(value, false, bounds, first);
  }
  if (left->closed) output.elements.push_back({PathVerb::close, {}});
  output.bounds = bounds;
  if (diagnostic) diagnostic->clear();
  return std::make_shared<const CanonicalPath>(std::move(output));
}

#include "blend_color_interpolation.inc"

double blend_appearance_difference(
    const std::vector<EvaluatedAppearanceEntry>& source_a,
    const std::vector<EvaluatedAppearanceEntry>& source_b) {
  if (source_a.size() != source_b.size()) return 1.0;
  const auto color_difference = [](Color left, double left_opacity,
                                   Color right, double right_opacity) {
    const auto channel = [left_opacity, right_opacity](
                             double a, double b) {
      return std::abs(static_cast<double>(a) * left_opacity -
                      static_cast<double>(b) * right_opacity);
    };
    return std::max({channel(left.red, right.red),
        channel(left.green, right.green), channel(left.blue, right.blue),
        channel(left.alpha, right.alpha)});
  };
  double difference{};
  for (std::size_t index = 0; index < source_a.size(); ++index) {
    const auto& left = source_a[index];
    const auto& right = source_b[index];
    if (left.kind != right.kind) return 1.0;
    difference = std::max(difference, std::abs(left.opacity - right.opacity));
    FillMaterialIntent left_material = left.material;
    FillMaterialIntent right_material = right.material;
    if (left_material.type == FillMaterialType::solid &&
        gradient(right_material.type)) {
      left_material = right_material;
      left_material.stops = {{{}, 0.0, left.color}, {{}, 1.0, left.color}};
    } else if (right_material.type == FillMaterialType::solid &&
               gradient(left_material.type)) {
      right_material = left_material;
      right_material.stops = {{{}, 0.0, right.color}, {{}, 1.0, right.color}};
    }
    if (left_material.type == FillMaterialType::solid &&
        right_material.type == FillMaterialType::solid) {
      difference = std::max(difference, color_difference(
          left.color, left.opacity, right.color, right.opacity));
      continue;
    }
    if (!gradient(left_material.type) || !gradient(right_material.type) ||
        left_material.type != right_material.type)
      return 1.0;
    std::set<double> offsets{0.0, 1.0};
    for (const auto& stop : left_material.stops) offsets.insert(stop.offset);
    for (const auto& stop : right_material.stops) offsets.insert(stop.offset);
    for (const double offset : offsets)
      difference = std::max(difference, color_difference(
          sample_stops(left_material.stops, offset, left.color), left.opacity,
          sample_stops(right_material.stops, offset, right.color), right.opacity));
  }
  return difference;
}

std::vector<EvaluatedAppearanceEntry> interpolate_blend_appearance(
    const std::vector<EvaluatedAppearanceEntry>& source_a,
    const std::vector<EvaluatedAppearanceEntry>& source_b, double fill_progress,
    std::string* diagnostic, BlendColorSpace space, BlendColorInterpolationCache* cache,
    std::optional<double> stroke_progress, bool longest_hue_route,
    std::span<const std::optional<BlendColorSplineSegment>> color_splines) {
  BlendColorInterpolationCache local_colors{space, longest_hue_route};
  auto& colors = cache ? *cache : local_colors;
  // Text and shapes can expose different fill/stroke stacks. Missing entries
  // taper strokes through zero width; missing fills fade through zero opacity.
  struct PaintPair { EvaluatedAppearanceEntry a, b; bool unmatched{}; };
  std::vector<PaintPair> pairs;
  std::vector<bool> used(source_b.size());
  for (const auto& a : source_a) {
    auto b = a;
    bool unmatched = true;
    if (b.kind == AppearanceEntryKind::stroke) b.stroke_width = 0.0;
    else b.opacity = 0.0;
    for (std::size_t index = 0; index < source_b.size(); ++index)
      if (!used[index] && source_b[index].kind == a.kind) {
        b = source_b[index];
        used[index] = true;
        unmatched = false;
        break;
      }
    pairs.push_back({a, std::move(b), unmatched});
  }
  for (std::size_t index = 0; index < source_b.size(); ++index)
    if (!used[index]) {
      auto a = source_b[index];
      if (a.kind == AppearanceEntryKind::stroke) a.stroke_width = 0.0;
      else a.opacity = 0.0;
      pairs.push_back({std::move(a), source_b[index], true});
    }
  std::vector<EvaluatedAppearanceEntry> output;
  output.reserve(pairs.size());
  for (std::size_t index = 0; index < pairs.size(); ++index) {
    const auto& [a, b, unmatched] = pairs[index];
    const double t = a.kind == AppearanceEntryKind::stroke
        ? stroke_progress.value_or(fill_progress) : fill_progress;
    auto entry = t < 0.5 ? a : b;
    entry.entry = Uuid{"blend-entry-" + std::to_string(index)};
    entry.definition = {};
    const auto* spline = index < color_splines.size() && color_splines[index]
        ? &*color_splines[index] : nullptr;
    entry.color = colors.sample(a.color, b.color, t, spline);
    entry.stroke_width = mix(a.stroke_width, b.stroke_width, t);
    // A remap may finish a taper before the last sample. Missing strokes must
    // disappear there too, rather than becoming renderer zero-width hairlines.
    if (unmatched && entry.kind == AppearanceEntryKind::stroke && entry.stroke_width == 0.0) continue;
    entry.miter_limit = mix(a.miter_limit, b.miter_limit, t);
    entry.dash_offset = mix(a.dash_offset, b.dash_offset, t);
    entry.opacity = mix(a.opacity, b.opacity, t);
    if (a.dash_pattern.size() == b.dash_pattern.size())
      for (std::size_t dash = 0; dash < entry.dash_pattern.size(); ++dash)
        entry.dash_pattern[dash] = mix(a.dash_pattern[dash], b.dash_pattern[dash], t);
    const bool cross_gradient = gradient(a.material.type) &&
        gradient(b.material.type) && a.material.type != b.material.type;
    if (cross_gradient) {
      entry.blend_paint = EvaluatedBlendPaintProgram{
          {a.material, a.color, a.mapping_bounds, a.mapping_world},
          {b.material, b.color, b.mapping_bounds, b.mapping_world}, t, space, longest_hue_route};
    } else {
      entry.blend_paint.reset();
    }
    bool supported = true;
    entry.material = interpolate_material(a, b, t, supported, colors);
    if (!supported) {
      if (diagnostic) *diagnostic =
          "Blend paint kinds cannot be represented as a finite paint program";
      return {};
    }
    entry.path_length_material.reset();
    entry.path_length_table.reset();
    entry.sdf_sources.clear();
    entry.material_mesh.reset();
    output.push_back(std::move(entry));
  }
  if (diagnostic) diagnostic->clear();
  return output;
}

std::vector<std::optional<BlendColorSplineSegment>> blend_appearance_color_splines(
    std::span<const std::vector<EvaluatedAppearanceEntry>* const> keys, std::size_t segment,
    BlendColorSpace space, bool longest_hue_route, BlendSpline mode) {
  std::vector<std::optional<BlendColorSplineSegment>> result;
  if (mode == BlendSpline::linear || keys.size() < 3 || segment + 1 >= keys.size()) return result;
  // interpolate_blend_appearance pairs the n-th entry of a kind with the n-th
  // entry of that kind in the next source; the same rule links the whole chain.
  const auto nth = [](const std::vector<EvaluatedAppearanceEntry>& entries,
                      AppearanceEntryKind kind, std::size_t ordinal) -> const EvaluatedAppearanceEntry* {
    for (const auto& entry : entries)
      if (entry.kind == kind && ordinal-- == 0) return &entry;
    return nullptr;
  };
  const auto solid = [](const EvaluatedAppearanceEntry* entry) {
    return entry && entry->material.type == FillMaterialType::solid;
  };
  const auto& left = *keys[segment];
  for (std::size_t index = 0; index < left.size(); ++index) {
    const auto kind = left[index].kind;
    std::size_t ordinal{};
    for (std::size_t before = 0; before < index; ++before)
      if (left[before].kind == kind) ++ordinal;
    std::optional<BlendColorSplineSegment> spline;
    if (solid(&left[index]) && solid(nth(*keys[segment + 1], kind, ordinal))) {
      std::size_t first = segment;
      while (first > 0 && solid(nth(*keys[first - 1], kind, ordinal))) --first;
      std::size_t last = segment + 1;
      while (last + 1 < keys.size() && solid(nth(*keys[last + 1], kind, ordinal))) ++last;
      std::vector<Color> chain;
      for (std::size_t key = first; key <= last; ++key) chain.push_back(nth(*keys[key], kind, ordinal)->color);
      const auto segments = blend_color_spline(chain, space, longest_hue_route, mode);
      if (!segments.empty()) spline = segments[segment - first];
    }
    result.push_back(spline);
  }
  return result;
}

double blend_profile_progress(const std::vector<SplineProfilePoint>& profile, double progress) noexcept {
  if (progress <= 0.0) return 0.0;
  if (progress >= 1.0) return 1.0;
  return std::clamp(evaluate_spline_profile(profile, progress).value_or(progress), 0.0, 1.0);
}

std::shared_ptr<const BlendProgressRamp> prepare_blend_progress_ramp(
    const std::vector<SplineProfilePoint>& profile, std::shared_ptr<const BlendProgressRamp> previous) {
  if (previous && previous->profile == profile) return previous;
  if (profile.size() == 2 && profile.front().value == 0.0 && profile.back().value == 1.0 &&
      profile.front().out_handle == Point{1.0 / 3.0, 1.0 / 3.0} &&
      profile.back().in_handle == Point{-1.0 / 3.0, -1.0 / 3.0}) return {};
  auto ramp = std::make_shared<BlendProgressRamp>();
  ramp->profile = profile;
  for (std::size_t index = 0; index < ramp->values.size(); ++index)
    ramp->values[index] = static_cast<float>(blend_profile_progress(profile,
        static_cast<double>(index) / (ramp->values.size() - 1)));
  return ramp;
}

#include "morph_path_correspondence.inc"

}  // namespace vecto::core
