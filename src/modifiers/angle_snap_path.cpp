#include "angle_snap_path.hpp"
#include "path_field_influence.hpp"
#include "vecto/geometry/cubic_interpolation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <numbers>

namespace vecto::core {
namespace {
using Curve = std::array<Point, 4>;
constexpr double tolerance = .01;
constexpr std::size_t budget = 65536;

using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::dot;
using geometry::point_math::finite_point;
using geometry::point_math::lerp;
using geometry::point_math::lerp_exact;
using geometry::point_math::midpoint;
Point at(const Curve& p, double t) {
  return geometry::point_math::cubic_point(p[0], p[1], p[2], p[3], t);
}

struct Span {
  Curve source;
  std::size_t element{};
  double t0{}, t1{1};
};
struct Contour {
  std::size_t first{}, end{};
  bool closed{};
  std::vector<Span> spans{};
  std::vector<Point> snapped{};
};

// Keep exact source fragments for field blending. Flattening is only used to
// construct the full-strength angular target, never the zero-mask geometry.
// Budget exhaustion and non-finite pieces are routed to emit_piece, which fails them.
bool subdivide(Contour& contour, const Curve& curve, std::size_t element, std::size_t& count) {
  const auto usable = [&](const Curve& piece) {
    return count < budget && std::ranges::all_of(piece, finite_point);
  };
  auto is_flat = [&](const Curve& piece) {
    if (!usable(piece)) return true;
    const auto d1 = sub(piece[1], lerp(piece[0], piece[3], 1.0 / 3));
    const auto d2 = sub(piece[2], lerp(piece[0], piece[3], 2.0 / 3));
    return std::max(dot(d1, d1), dot(d2, d2)) <= tolerance * tolerance;
  };
  auto emit_piece = [&](const Curve& piece, double a, double b) {
    if (!usable(piece)) return false;
    contour.spans.push_back({piece, element, a, b}); ++count; return true;
  };
  return geometry::point_math::subdivide_cubic(curve, 0, 20, false, is_flat, emit_piece);
}

Point snapped_axis(Point delta, double step) {
  constexpr double pi = std::numbers::pi;
  double angle = std::atan2(delta.y, delta.x);
  if (angle < 0) angle += pi;
  if (angle >= pi) angle -= pi;
  const double low = std::floor(angle / step) * step;
  const double high = low + step < pi - 1e-12 ? low + step : 0;
  const auto distance = [angle](double candidate) {
    const double d = std::abs(angle - candidate);
    return std::min(d, pi - d);
  };
  const double snapped = distance(low) <= distance(high) ? low : high;
  return {std::cos(snapped), std::sin(snapped)};
}

bool snap(Contour& contour, double degrees) {
  if (contour.spans.empty()) return true;
  std::vector<Point> axes;
  std::vector<double> lengths, weights;
  Point residual{};
  double xx{}, xy{}, yy{};
  for (const auto& span : contour.spans) {
    const auto delta = sub(span.source[3], span.source[0]);
    const auto axis = snapped_axis(delta, degrees * std::numbers::pi / 180);
    const double weight = std::hypot(delta.x, delta.y), length = dot(delta, axis);
    axes.push_back(axis); lengths.push_back(length); weights.push_back(weight);
    residual = add(residual, mul(axis, length));
    xx += weight * axis.x * axis.x; xy += weight * axis.x * axis.y; yy += weight * axis.y * axis.y;
  }
  // Close in the allowed directions: distribute the residual along those axes,
  // rather than adding an arbitrary diagonal closing edge. Arc-length weights
  // keep this independent of how densely individual source curves were split.
  Point correction{};
  if (contour.closed) {
    const double determinant = xx * yy - xy * xy;
    if (determinant > (xx + yy) * (xx + yy) * 1e-12)
      correction = {(yy * residual.x - xy * residual.y) / determinant,
                    (xx * residual.y - xy * residual.x) / determinant};
    else if (xx + yy > 0)
      correction = mul(residual, 1 / (xx + yy));
  }
  contour.snapped.push_back(contour.spans.front().source[0]);
  Point center_delta{};
  double total_weight{};
  for (std::size_t i = 0; i < axes.size(); ++i) {
    const auto p = add(contour.snapped.back(), mul(axes[i], lengths[i] - weights[i] * dot(axes[i], correction)));
    if (!finite_point(p)) return false;
    center_delta = add(center_delta, mul(sub(midpoint(contour.spans[i].source[0], contour.spans[i].source[3]),
        midpoint(contour.snapped.back(), p)), weights[i]));
    total_weight += weights[i];
    contour.snapped.push_back(p);
  }
  if (contour.closed) {
    if (std::hypot(contour.snapped.back().x - contour.snapped.front().x,
                   contour.snapped.back().y - contour.snapped.front().y) > tolerance) return false;
    contour.snapped.back() = contour.snapped.front();
    if (total_weight > 0)
      for (auto& p : contour.snapped) p = add(p, mul(center_delta, 1 / total_weight));
  }
  return true;
}
}  // namespace

BendEvaluationResult evaluate_angle_snap_path(
    const std::shared_ptr<const CanonicalPath>& input, const BendIntent& intent,
    const BendEvaluationContext& context) {
  const auto failed = [&]() -> BendEvaluationResult {
    return {input, "Angle Snap parameters, geometry or sampling budget are invalid; input is passed through", 0, true};
  };
  if (!input || !valid_deformer_intent(intent)) return failed();
  std::vector<Contour> contours;
  std::size_t count{};
  Point current{}, start{};
  for (std::size_t i = 0; i < input->elements.size(); ++i) {
    const auto& element = input->elements[i];
    if (element.verb == PathVerb::move) {
      if (!contours.empty()) contours.back().end = i;
      contours.push_back({i, input->elements.size()});
      current = start = element.points[0];
      if (!finite_point(current)) return failed();
      continue;
    }
    if (contours.empty()) return failed();
    Curve curve;
    if (element.verb == PathVerb::cubic)
      curve = {current, element.points[0], element.points[1], element.points[2]};
    else if (element.verb == PathVerb::quadratic)
      curve = {current, lerp(current, element.points[0], 2.0/3),
               lerp(element.points[1], element.points[0], 2.0/3), element.points[1]};
    else {
      const auto end = element.verb == PathVerb::close ? start : element.points[0];
      curve = {current, lerp(current, end, 1.0/3), lerp(current, end, 2.0/3), end};
    }
    if (!subdivide(contours.back(), curve, i, count)) return failed();
    current = curve[3];
    contours.back().closed |= element.verb == PathVerb::close;
  }

  auto output = std::make_shared<CanonicalPath>();
  output->fill_rule = input->fill_rule;
  std::vector<std::pair<std::size_t, std::size_t>> ranges(input->elements.size(), {budget, 0});
  bool first_bound = true, any_strength = false, exhausted = false;
  const auto append = [&](PathElement element, std::size_t source) {
    if (output->elements.size() >= budget) { exhausted = true; return; }
    const auto index = output->elements.size(); output->elements.push_back(element);
    const std::size_t points = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::close ? 0 : 1;
    for (std::size_t i = 0; i < points; ++i) {
      const auto p = element.points[i];
      if (!finite_point(p)) { exhausted = true; return; }
      auto& bounds = output->bounds;
      if (first_bound) { bounds = {p.x, p.y, 0, 0}; first_bound = false; }
      else {
        const double x = std::min(bounds.x, p.x), y = std::min(bounds.y, p.y);
        bounds = {x, y, std::max(bounds.x + bounds.width, p.x) - x,
                        std::max(bounds.y + bounds.height, p.y) - y};
      }
    }
    ranges[source].first = std::min(ranges[source].first, index);
    ranges[source].second = index + 1;
  };
  PathFieldInfluence influence{context, *input, &intent};
  const bool has_fields = context.field_value || context.influence || context.component_influence;
  for (auto& contour : contours) {
    if (!snap(contour, intent.angle_snap_step)) return failed();
    influence.element(contour.first);
    if (contour.spans.empty()) { append(input->elements[contour.first], contour.first); continue; }
    for (std::size_t i = 0; i < contour.spans.size(); ++i) {
      const auto& span = contour.spans[i];
      influence.element(span.element);
      double source_speed{};
      for (std::size_t j = 1; j < span.source.size(); ++j) {
        const auto delta = sub(span.source[j], span.source[j-1]);
        source_speed = std::max(source_speed, 3 * std::hypot(delta.x, delta.y));
      }
      struct Sample { Point point; double weight; };
      const auto evaluate = [&](double t) {
        const auto source = at(span.source, t);
        const auto [strength, mask] = influence.value_and_amount(source, std::lerp(span.t0, span.t1, t));
        const double weight = std::clamp(strength / 100, 0.0, 1.0) * mask;
        if (!std::isfinite(weight)) exhausted = true;
        any_strength |= weight != 0;
        return Sample{lerp_exact(source, lerp_exact(contour.snapped[i], contour.snapped[i+1], t), weight), weight};
      };
      using Samples = std::array<Sample, 9>;
      const auto fit = [&](auto&& self, double a, double b, unsigned depth, const Samples& samples) -> void {
        if (exhausted) return;
        const auto curve = geometry::interpolate_cubic_quarters(
            samples[0].point, samples[2].point, samples[6].point, samples[8].point);
        double error{};
        for (const auto probe : {1, 3, 4, 5, 7}) {
          const auto d = sub(samples[probe].point, at(curve, double(probe)/8));
          error = std::max(error, dot(d, d));
        }
        // Bound the spacing of interior field probes even when the coarse
        // samples are all zero, so local masks on long straight edges are found.
        if (error > tolerance * tolerance || (has_fields && source_speed * (b-a) > 4)) {
          if (depth == 16) { exhausted = true; return; }
          const double middle = (a+b)*.5;
          for (int half = 0; half < 2 && !exhausted; ++half) {
            const double begin = half ? middle : a, end = half ? b : middle;
            Samples child;
            for (std::size_t j = 0; j < child.size(); ++j)
              child[j] = j % 2 ? evaluate(std::lerp(begin, end, double(j)/8)) : samples[half*4+j/2];
            self(self, begin, end, depth+1, child);
          }
        } else if (std::ranges::all_of(samples, [](const auto& s) { return s.weight == 1; }))
          append({PathVerb::line, {{curve[3], {}, {}}}}, span.element);
        else
          append({PathVerb::cubic, {{curve[1], curve[2], curve[3]}}}, span.element);
      };
      Samples samples;
      for (std::size_t j = 0; j < samples.size(); ++j) samples[j] = evaluate(double(j)/8);
      if (i == 0) append({PathVerb::move, {{samples[0].point, {}, {}}}}, contour.first);
      fit(fit, 0, 1, 0, samples);
    }
    if (contour.closed) append({PathVerb::close, {}}, contour.end-1);
    if (exhausted) return failed();
  }
  if (!any_strength) return {input, {}, 0, true};
  const auto transport = [&](const auto& source, auto& target, auto point_membership) {
    for (const auto& range : source) {
      if (range.first >= range.end || range.end > ranges.size()) continue;
      if (point_membership(range)) {
        for (auto i = range.first; i < range.end; ++i) {
          const auto [first, end] = ranges[i];
          if (first >= end) continue;
          auto mapped = range;
          mapped.first = end - 1;
          mapped.end = end;
          target.push_back(std::move(mapped));
        }
      } else {
        auto mapped = range;
        mapped.first = ranges[range.first].first;
        mapped.end = ranges[range.end - 1].second;
        if (mapped.first < mapped.end) target.push_back(std::move(mapped));
      }
    }
  };
  transport(input->selections, output->selections, [](const auto& range) {
    return selection_marks_points(range.selection.key);
  });
  transport(input->point_anchors, output->point_anchors, [](const auto&) { return true; });
  transport(input->contour_sources, output->contour_sources, [](const auto&) { return false; });
  return {output, {}, count, false};
}
}  // namespace vecto::core
