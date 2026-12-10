#include "vecto/geometry/variable_width_stroke.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/brush.hpp"
#include "brush_dynamics.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace vecto::geometry {

std::vector<WidthProfilePoint> prepare_width_profile(
    const std::vector<core::StrokeWidthKnot>& authored, const core::Uuid& contour) {
  std::vector<WidthProfilePoint> result;
  result.reserve(authored.size() + 2U);
  result.push_back({0.0, 1.0, 1.0});
  const auto scope = core::has_contour_width_profile(authored, contour) ? contour : core::Uuid{};
  for (const auto& knot : authored) {
    if (knot.contour != scope) continue;
    const WidthProfilePoint point{knot.position, knot.left, knot.right};
    // Validation sorts coincident knots by stable ID; the later knot owns u.
    if (!result.empty() &&
        std::abs(result.back().position - point.position) <= 1.0e-12)
      result.back() = point;
    else
      result.push_back(point);
  }
  if (result.empty() || result.back().position < 1.0)
    result.push_back({1.0, 1.0, 1.0});
  return result;
}

namespace {
double width_profile_slope(const std::vector<WidthProfilePoint>& profile,
                           std::size_t index, bool left) noexcept {
  const auto value = [left](const WidthProfilePoint& point) {
    return left ? point.left : point.right;
  };
  if (profile.size() < 2U) return 0.0;
  const auto secant = [&](std::size_t segment) {
    const double span = profile[segment + 1].position - profile[segment].position;
    return span <= 1.0e-12 ? 0.0
        : (value(profile[segment + 1]) - value(profile[segment])) / span;
  };
  if (profile.size() == 2U) return secant(0);
  if (index > 0U && index + 1U < profile.size()) {
    const double before = secant(index - 1U);
    const double after = secant(index);
    if (before == 0.0 || after == 0.0 || std::signbit(before) != std::signbit(after))
      return 0.0;
    const double before_span = profile[index].position - profile[index - 1U].position;
    const double after_span = profile[index + 1U].position - profile[index].position;
    const double before_weight = 2.0 * after_span + before_span;
    const double after_weight = after_span + 2.0 * before_span;
    return (before_weight + after_weight) /
        (before_weight / before + after_weight / after);
  }
  const bool first = index == 0U;
  const std::size_t edge = first ? 0U : profile.size() - 2U;
  const std::size_t adjacent = first ? 1U : profile.size() - 3U;
  const double edge_span = profile[edge + 1U].position - profile[edge].position;
  const double adjacent_span = profile[adjacent + 1U].position - profile[adjacent].position;
  const double edge_secant = secant(edge);
  const double adjacent_secant = secant(adjacent);
  double slope = ((2.0 * edge_span + adjacent_span) * edge_secant -
                  edge_span * adjacent_secant) / (edge_span + adjacent_span);
  if (std::signbit(slope) != std::signbit(edge_secant)) return 0.0;
  if (std::signbit(edge_secant) != std::signbit(adjacent_secant) &&
      std::abs(slope) > 3.0 * std::abs(edge_secant))
    slope = 3.0 * edge_secant;
  return slope;
}

}  // namespace
double sample_width_profile(const std::vector<WidthProfilePoint>& profile,
                            double u, bool left) noexcept {
  if (profile.empty()) return 1.0;
  u = std::clamp(u, 0.0, 1.0);
  const auto value = [left](const WidthProfilePoint& point) {
    return left ? point.left : point.right;
  };
  if (u <= profile.front().position) return value(profile.front());
  const auto upper = std::ranges::upper_bound(profile, u, {}, &WidthProfilePoint::position);
  if (upper == profile.end()) return value(profile.back());
  const std::size_t right = static_cast<std::size_t>(upper - profile.begin());
  const std::size_t left_index = right - 1U;
  const double span = profile[right].position - profile[left_index].position;
  if (span <= 1.0e-12) return value(profile[right]);
  const double t = (u - profile[left_index].position) / span;
  const double t2 = t * t;
  const double t3 = t2 * t;
  const double a = value(profile[left_index]);
  const double b = value(profile[right]);
  const double ma = width_profile_slope(profile, left_index, left);
  const double mb = width_profile_slope(profile, right, left);
  // Preserve the existing shape-preserving PCHIP width interpolation.
  return std::max(0.0, (2.0 * t3 - 3.0 * t2 + 1.0) * a +
      (t3 - 2.0 * t2 + t) * span * ma + (-2.0 * t3 + 3.0 * t2) * b +
      (t3 - t2) * span * mb);
}

namespace {
double sample_pressure(const std::vector<core::PathPressureKnot>& profile,
                       double u) noexcept {
  if (profile.empty()) return 1.0;
  u = std::clamp(u, 0.0, 1.0);
  if (u <= profile.front().position) return profile.front().pressure;
  const auto right = std::lower_bound(profile.begin() + 1, profile.end(), u,
      [](const core::PathPressureKnot& knot, double position) { return knot.position < position; });
  if (right != profile.end()) {
    const auto& a = *(right - 1);
    const auto& b = *right;
    const double span = b.position - a.position;
    return span <= 1.0e-12 ? b.pressure
        : a.pressure + (b.pressure - a.pressure) * ((u - a.position) / span);
  }
  return profile.back().pressure;
}

using point_math::orientation;

void append_triangle(std::vector<StrokeCoverageContour>& result,
                     core::Point a, core::Point b, core::Point c) {
  const double area = orientation(a, b, c);
  if (area == 0.0) return;
  if (area < 0.0) std::swap(b, c);
  result.push_back({a, b, c});
}

struct StrokeSample final {
  core::Point center, tangent, left, right;
  double left_width{}, right_width{};
  double cap_depth{-1.0};
};

void append_side(std::vector<StrokeCoverageContour>& result,
                 const std::vector<StrokeSample>& samples, bool left) {
  const auto edge = [left](const StrokeSample& sample) {
    return left ? sample.left : sample.right;
  };
  std::size_t begin{};
  int center_orientation{}, edge_orientation{};
  bool folded_run{};
  std::vector<core::Point> folds;
  const auto flush = [&](std::size_t end) {
    if (begin == end) return;
    const auto boundary = [&](bool centers, int orientation) {
      if (!orientation) return;
      StrokeCoverageContour points;
      points.reserve(2U * (end - begin + 1U));
      for (std::size_t index = begin; index <= end; ++index)
        points.push_back(centers ? samples[index].center : edge(samples[index]));
      if (folded_run) {
        points.insert(points.end(), folds.rbegin(), folds.rend());
      } else {
        for (std::size_t index = end + 1U; index > begin; --index)
          points.push_back(samples[index - 1U].center);
      }
      if (orientation < 0) std::ranges::reverse(points);
      result.push_back(std::move(points));
    };
    if (folded_run) boundary(true, center_orientation);
    boundary(false, edge_orientation);
  };
  for (std::size_t index = 1; index < samples.size(); ++index) {
    const auto& a = samples[index - 1U];
    const auto& b = samples[index];
    const double first = orientation(a.center, edge(a), edge(b));
    const double second = orientation(a.center, edge(b), b.center);
    const bool folded = (first < 0.0 && second > 0.0) ||
                        (first > 0.0 && second < 0.0);
    const auto sign = [](double area) { return area > 0.0 ? 1 : area < 0.0 ? -1 : 0; };
    int center_sign{}, edge_sign = sign(first != 0.0 ? first : second);
    core::Point intersection{};
    if (folded) {
      const core::Point section_a{edge(a).x - a.center.x, edge(a).y - a.center.y};
      const core::Point section_b{edge(b).x - b.center.x, edge(b).y - b.center.y};
      const core::Point delta{b.center.x - a.center.x, b.center.y - a.center.y};
      const double denominator = orientation({}, section_a, section_b);
      const double t = denominator != 0.0 ? orientation({}, delta, section_b) / denominator : -1.0;
      const double s = denominator != 0.0 ? orientation({}, delta, section_a) / denominator : -1.0;
      if (!(t >= 0.0 && t <= 1.0 && s >= 0.0 && s <= 1.0)) {
        // At a source cusp it can be the rail and centerline that cross, rather
        // than the width sections. Keep this isolated cell out of folded runs.
        flush(index - 1U);
        append_triangle(result, a.center, edge(a), edge(b));
        append_triangle(result, a.center, edge(b), b.center);
        begin = index;
        center_orientation = edge_orientation = 0;
        folded_run = false;
        folds.clear();
        continue;
      }
      intersection = {a.center.x + t * section_a.x, a.center.y + t * section_a.y};
      center_sign = sign(orientation(a.center, b.center, intersection));
      edge_sign = sign(orientation(edge(a), edge(b), intersection));
    }
    if (folded != folded_run || center_sign != center_orientation ||
        edge_sign != edge_orientation) {
      flush(index - 1U);
      begin = index - 1U;
      folded_run = folded;
      center_orientation = center_sign;
      edge_orientation = edge_sign;
      folds.clear();
    }
    if (folded) {
      // Split a bow-tie at the crossing of its two width sections. Consecutive
      // crossings lie on the shared section, so connecting them adds zero area.
      // Both lobes can therefore retain compact boundaries even through a fold,
      // instead of emitting an intersecting triangle fan at every sample.
      folds.push_back(intersection);
    }
  }
  flush(samples.size() - 1U);
}

void append_round_cap(std::vector<StrokeCoverageContour>& result,
                      const StrokeSample& sample, const StrokeSample& adjacent,
                      bool start, double device_scale) {
  const core::Point center{(sample.left.x + sample.right.x) * 0.5,
                           (sample.left.y + sample.right.y) * 0.5};
  const double radius = (sample.left_width + sample.right_width) * 0.5;
  if (radius <= 0.0) return;
  const double depth = sample.cap_depth < 0.0 ? radius : sample.cap_depth;
  if (depth <= 0.0) return;
  const core::Point normal{-sample.tangent.y, sample.tangent.x};
  const double direction = start ? -1.0 : 1.0;
  const core::Point outward{direction * sample.tangent.x, direction * sample.tangent.y};
  const auto rail_direction = [&](core::Point end, core::Point before) {
    core::Point tangent{end.x - before.x, end.y - before.y};
    const double length = std::hypot(tangent.x, tangent.y);
    // Do not let a folded-back rail make the cap loop back through itself.
    if (length <= 1.0e-12 || tangent.x * outward.x + tangent.y * outward.y <= 0.0)
      return outward;
    return core::Point{tangent.x / length, tangent.y / length};
  };
  const auto left_direction = rail_direction(sample.left, adjacent.left);
  const auto right_direction = rail_direction(sample.right, adjacent.right);
  constexpr double kappa = 0.5522847498307934;
  const double handle = radius * kappa;
  const double rail_handle = depth * kappa;
  const core::Point tip{center.x + depth * outward.x, center.y + depth * outward.y};
  const auto cubic = [](core::Point a, core::Point b, core::Point c, core::Point d, double t) {
    const double u = 1.0 - t;
    return core::Point{u*u*u*a.x + 3*u*u*t*b.x + 3*u*t*t*c.x + t*t*t*d.x,
                       u*u*u*a.y + 3*u*u*t*b.y + 3*u*t*t*c.y + t*t*t*d.y};
  };
  // Continue the *offset rail* tangents at a taper, not just the source tangent.
  // Parallel rails retain the usual two cubic quarter-circles.
  const auto steps = static_cast<std::size_t>(std::clamp(
      std::ceil(std::numbers::pi * std::sqrt(radius * device_scale) * 0.5), 6.0, 64.0));
  StrokeCoverageContour cap{sample.left};
  const auto append = [&](core::Point point) {
    const core::Point delta{point.x - center.x, point.y - center.y};
    const double envelope = std::hypot(
        (delta.x * outward.x + delta.y * outward.y) / depth,
        (delta.x * normal.x + delta.y * normal.y) / radius);
    // A widening rail must not push the cap outside its round-cap envelope
    // (and its evaluated bounds). Narrowing rails can flow smoothly inside it.
    if (envelope > 1.0)
      point = {center.x + delta.x / envelope, center.y + delta.y / envelope};
    cap.push_back(point);
  };
  for (std::size_t index = 1; index <= steps; ++index) {
    append(cubic(sample.left,
        {sample.left.x + rail_handle * left_direction.x, sample.left.y + rail_handle * left_direction.y},
        {tip.x + handle * normal.x, tip.y + handle * normal.y}, tip,
        static_cast<double>(index) / steps));
  }
  for (std::size_t index = 1; index <= steps; ++index) {
    append(cubic(tip,
        {tip.x - handle * normal.x, tip.y - handle * normal.y},
        {sample.right.x + rail_handle * right_direction.x, sample.right.y + rail_handle * right_direction.y},
        sample.right, static_cast<double>(index) / steps));
  }
  if (!start) std::ranges::reverse(cap);
  result.push_back(std::move(cap));
}

}  // namespace

double sample_stroke_width_modulation(const core::EvaluatedAppearanceEntry& entry,
                                     std::size_t contour, double position) noexcept {
  double result = 1.0;
  for (const auto& modulation : entry.stroke_width_modulations)
    if (contour < modulation->contours.size())
      result *= sample_width_profile(modulation->contours[contour], position, true);
  return result;
}

bool uses_variable_width_stroke(const core::EvaluatedAppearanceEntry& entry) noexcept {
  const bool fits_open_caps = entry.stroke_fit_endpoints && entry.stroke_cap != core::StrokeCap::butt &&
      (!entry.path_length_table || std::ranges::any_of(entry.path_length_table->contours,
          [](const auto& contour) { return !contour.closed; }));
  return entry.kind == core::AppearanceEntryKind::stroke &&
      (fits_open_caps ||
       entry.brush_family != core::BrushFamily::none || !entry.stroke_width_profile.empty() ||
       !entry.stroke_width_modulations.empty() ||
       (entry.stroke_pressure_influence > 0.0 &&
        std::ranges::any_of(entry.source_pressure_profile,
            [](const auto& knot) { return knot.pressure != 1.0; })));
}

core::Point sample_stroke_half_widths(const core::EvaluatedAppearanceEntry& entry,
    const std::vector<WidthProfilePoint>& profile, std::size_t contour,
    double position, bool closed, core::Point tangent) noexcept {
  const double captured = 1.0 + (sample_pressure(entry.source_pressure_profile, position) - 1.0) *
      entry.stroke_pressure_influence;
  const double pressure = sample_stroke_width_modulation(entry, contour, position) *
      (entry.brush_family == core::BrushFamily::none ? captured :
       brush_pressure(entry, captured, position, closed, tangent, contour) * brush_nib_width(entry, tangent));
  return {0.5 * entry.stroke_width * pressure * sample_width_profile(profile, position, true),
          0.5 * entry.stroke_width * pressure * sample_width_profile(profile, position, false)};
}

std::vector<StrokeCoverageContour> variable_width_stroke_coverage(
    const core::EvaluatedAppearanceEntry& entry, const ArcLengthTable& table,
    double device_scale) {
  std::vector<StrokeCoverageContour> result;
  for (std::size_t contour_index = 0; contour_index < table.contours.size(); ++contour_index) {
    const auto& contour = table.contours[contour_index];
    if (contour.length <= 1.0e-9) continue;
    const auto width_profile = prepare_width_profile(entry.stroke_width_profile, contour.source_contour);
    // Subdivide by offset error in device pixels, not by centerline length.
    // Long straight strokes should be as cheap as short straight strokes.
    const double error = (table.quality == core::EvaluationQuality::final ? 0.1 : 0.25) /
        std::max(device_scale, 1.0e-6);
    std::vector<double> base_coordinates{0.0, 1.0};
    if (entry.brush_family != core::BrushFamily::none && !contour.closed) {
      for(const double at:{0.,entry.brush_taper_start,entry.brush_guide_start,
          entry.brush_guide_end,1.-(entry.brush_taper_linked ? entry.brush_taper_start : entry.brush_taper_end),1.})
        base_coordinates.push_back(brush_art_position(entry,at,entry.stroke_width*8,contour.length));
    }
    for (const auto& segment : contour.segments)
      base_coordinates.push_back(segment.cumulative / contour.length);
    for (const auto& knot : width_profile)
      base_coordinates.push_back(knot.position);
    for (const auto& knot : entry.source_pressure_profile)
      base_coordinates.push_back(knot.position);
    for (const auto& modulation : entry.stroke_width_modulations)
      if (contour_index < modulation->contours.size())
        for (const auto& knot : modulation->contours[contour_index])
          base_coordinates.push_back(knot.position);
    std::ranges::sort(base_coordinates);
    base_coordinates.erase(std::unique(base_coordinates.begin(), base_coordinates.end(),
        [](double a, double b) { return std::abs(a - b) <= 1.0e-10; }), base_coordinates.end());

    std::vector<std::pair<double, double>> spans;
    if (entry.dash_pattern.empty()) {
      spans.push_back({0.0, 1.0});
    } else {
      std::vector<double> pattern = entry.dash_pattern;
      if ((pattern.size() & 1U) != 0U) {
        const auto repeat = pattern;
        pattern.insert(pattern.end(), repeat.begin(), repeat.end());
      }
      const double period = std::accumulate(pattern.begin(), pattern.end(), 0.0);
      double phase = std::fmod(entry.dash_offset, period);
      if (phase < 0.0) phase += period;
      std::size_t pattern_index{};
      while (phase >= pattern[pattern_index] && pattern_index + 1 < pattern.size())
        phase -= pattern[pattern_index++];
      double distance{};
      double remaining = pattern[pattern_index] - phase;
      while (distance < contour.length - 1.0e-9) {
        const double end = std::min(contour.length, distance + remaining);
        if ((pattern_index & 1U) == 0U && end > distance)
          spans.push_back({distance / contour.length, end / contour.length});
        distance = end;
        pattern_index = (pattern_index + 1U) % pattern.size();
        remaining = pattern[pattern_index];
      }
    }

    for (auto [u0, u1] : spans) {
      const bool capped = !contour.closed || !entry.dash_pattern.empty();
      const auto source_sample_at = [&](double u) {
        StrokeSample sample;
        const auto coordinate = path_coordinate_at(table, contour_index, u);
        sample.center = coordinate.point;
        sample.tangent = path_tangent_at(table, coordinate);
        const core::Point normal{-sample.tangent.y, sample.tangent.x};
        const auto widths = sample_stroke_half_widths(entry, width_profile, contour_index, u, contour.closed, sample.tangent);
        sample.left_width = widths.x;
        sample.right_width = widths.y;
        sample.left = {sample.center.x + normal.x * sample.left_width,
                       sample.center.y + normal.y * sample.left_width};
        sample.right = {sample.center.x - normal.x * sample.right_width,
                        sample.center.y - normal.y * sample.right_width};
        return sample;
      };
      auto first = source_sample_at(u0), last = source_sample_at(u1);
      double start_blend{}, end_blend{};
      const bool fit_start = entry.stroke_fit_endpoints && !contour.closed && u0 == 0.0;
      const bool fit_end = entry.stroke_fit_endpoints && !contour.closed && u1 == 1.0;
      if (entry.stroke_cap == core::StrokeCap::round && (fit_start || fit_end)) {
        double start_depth = fit_start ? (first.left_width + first.right_width) * 0.5 : 0.0;
        double end_depth = fit_end ? (last.left_width + last.right_width) * 0.5 : 0.0;
        // Very short strokes retain their width and use shallower, elliptical
        // caps rather than reversing the body or overshooting either endpoint.
        const double available = (u1 - u0) * contour.length;
        if (start_depth + end_depth > available) {
          const double scale = available / (start_depth + end_depth);
          start_depth *= scale; end_depth *= scale;
        }
        const auto inset = [](StrokeSample& sample, double depth, double direction) {
          const core::Point normal{-sample.tangent.y, sample.tangent.x};
          const double sideways = (sample.left_width - sample.right_width) * 0.5;
          for (auto* point : {&sample.center, &sample.left, &sample.right}) {
            point->x += direction * depth * sample.tangent.x - sideways * normal.x;
            point->y += direction * depth * sample.tangent.y - sideways * normal.y;
          }
          sample.cap_depth = depth;
        };
        if (fit_start) inset(first, start_depth, 1.0);
        if (fit_end) inset(last, end_depth, -1.0);
        u0 += start_depth / contour.length;
        u1 -= end_depth / contour.length;
        start_blend = std::min(start_depth / contour.length, (u1 - u0) * 0.5);
        end_blend = std::min(end_depth / contour.length, (u1 - u0) * 0.5);
      }
      const auto raw_first = source_sample_at(u0), raw_last = source_sample_at(u1);
      // Rejoin the original rails continuously after moving the terminal width
      // sections. This preserves the endpoint width/tangent on curves and tapers
      // without a discontinuity that would exhaust adaptive subdivision.
      const auto sample_at = [&](double u) {
        auto sample = source_sample_at(u);
        const auto weight = [](double distance, double length) {
          const double t = length > 0.0 ? std::clamp(1.0 - distance / length, 0.0, 1.0) : 0.0;
          return t * t * (3.0 - 2.0 * t);
        };
        const double a = weight(u - u0, start_blend), b = weight(u1 - u, end_blend);
        const auto adjust = [a, b](core::Point& point, core::Point start, core::Point raw_start,
                                   core::Point end, core::Point raw_end) {
          point.x += a * (start.x - raw_start.x) + b * (end.x - raw_end.x);
          point.y += a * (start.y - raw_start.y) + b * (end.y - raw_end.y);
        };
        adjust(sample.center, first.center, raw_first.center, last.center, raw_last.center);
        adjust(sample.left, first.left, raw_first.left, last.left, raw_last.left);
        adjust(sample.right, first.right, raw_first.right, last.right, raw_last.right);
        return sample;
      };
      std::vector<double> coordinates{u0, u1};
      if (start_blend > 0.0) coordinates.push_back(u0 + start_blend);
      if (end_blend > 0.0) coordinates.push_back(u1 - end_blend);
      for (const double u : base_coordinates)
        if (u > u0 + 1.0e-10 && u < u1 - 1.0e-10) coordinates.push_back(u);
      std::ranges::sort(coordinates);
      std::vector<StrokeSample> samples{first};
      const auto deviates = [error](const StrokeSample& a, const StrokeSample& b,
                                    const StrokeSample& sample, double fraction) {
        const auto off = [error, fraction](core::Point a, core::Point b, core::Point p) {
          return std::hypot(p.x - (a.x + (b.x - a.x) * fraction),
                            p.y - (a.y + (b.y - a.y) * fraction)) > error;
        };
        return off(a.center, b.center, sample.center) ||
               off(a.left, b.left, sample.left) || off(a.right, b.right, sample.right);
      };
      std::size_t subdivisions{};
      const auto refine = [&](auto&& self, double begin, const StrokeSample& a,
                              double end, const StrokeSample& b, unsigned depth) -> void {
        const double middle = (begin + end) * 0.5;
        const auto midpoint = sample_at(middle);
        // Quarter probes catch an S curve whose midpoint lies on its chord.
        const bool split = deviates(a, b, midpoint, 0.5) ||
            deviates(a, b, sample_at(begin + (end - begin) * 0.25), 0.25) ||
            deviates(a, b, sample_at(begin + (end - begin) * 0.75), 0.75);
        if (split && depth < 12U && subdivisions < 2048U) {
          ++subdivisions;
          self(self, begin, a, middle, midpoint, depth + 1U);
          self(self, middle, midpoint, end, b, depth + 1U);
        } else {
          samples.push_back(b);
        }
      };
      if (u1 - u0 <= 1.0e-10) samples.push_back(last);
      else for (std::size_t index = 1; index < coordinates.size(); ++index) {
        // Copy before refine: the vector can reallocate during subdivision.
        const auto previous = samples.back();
        refine(refine, coordinates[index - 1U], previous, coordinates[index],
               index + 1U == coordinates.size() ? last : sample_at(coordinates[index]), 0U);
      }
      if (!capped) samples.push_back(samples.front());
      else if (entry.stroke_cap == core::StrokeCap::square) {
        const auto extend = [](StrokeSample& sample, double direction) {
          const double amount = direction * std::max(sample.left_width, sample.right_width);
          for (auto* point : {&sample.center, &sample.left, &sample.right}) {
            point->x += amount * sample.tangent.x;
            point->y += amount * sample.tangent.y;
          }
        };
        if (!fit_start) extend(samples.front(), -1.0);
        if (!fit_end) extend(samples.back(), 1.0);
      }
      append_side(result, samples, true);
      append_side(result, samples, false);
      // Ordinary strokes also use this coverage path when fitting caps. Keep
      // their authored corner join instead of reducing sharp turns to bevels.
      if (entry.stroke_fit_endpoints && entry.stroke_cap != core::StrokeCap::butt && !contour.closed) {
        for (std::size_t segment = 1; segment < contour.segments.size(); ++segment) {
          const double u = contour.segments[segment].cumulative / contour.length;
          if (u <= u0 || u >= u1) continue;
          const auto before = path_tangent_at(table, PathCoordinate{contour_index, segment - 1U, 1.0});
          const auto after = path_tangent_at(table, PathCoordinate{contour_index, segment, 0.0});
          const double turn = before.x * after.y - before.y * after.x;
          if (std::abs(turn) < 1.0e-8) continue;
          const auto sample = sample_at(u);
          const double side = turn > 0.0 ? -1.0 : 1.0;
          const double radius = side > 0.0 ? sample.left_width : sample.right_width;
          const core::Point a{-side * before.y * radius, side * before.x * radius};
          const core::Point b{-side * after.y * radius, side * after.x * radius};
          const auto at = [&](core::Point offset) {
            return core::Point{sample.center.x + offset.x, sample.center.y + offset.y};
          };
          append_triangle(result, sample.center, at(a), at(b));
          const double dot = std::clamp(before.x * after.x + before.y * after.y, -1.0, 1.0);
          if (entry.stroke_join == core::StrokeJoin::miter && dot > -1.0 + 1.0e-8) {
            const core::Point tip{(a.x + b.x) / (1.0 + dot), (a.y + b.y) / (1.0 + dot)};
            if (std::hypot(tip.x, tip.y) <= radius * entry.miter_limit)
              append_triangle(result, at(a), at(tip), at(b));
          } else if (entry.stroke_join == core::StrokeJoin::round) {
            const double angle = std::atan2(turn, dot), start = std::atan2(a.y, a.x);
            const auto steps = static_cast<std::size_t>(std::clamp(
                std::ceil(std::abs(angle) * std::sqrt(radius * device_scale)), 1.0, 64.0));
            auto previous = at(a);
            for (std::size_t index = 1; index <= steps; ++index) {
              const double theta = start + angle * static_cast<double>(index) / steps;
              const auto next = at({radius * std::cos(theta), radius * std::sin(theta)});
              append_triangle(result, sample.center, previous, next);
              previous = next;
            }
          }
        }
      }
      if (capped && entry.stroke_cap == core::StrokeCap::round) {
        append_round_cap(result, samples.front(), samples[1], true, device_scale);
        append_round_cap(result, samples.back(), samples[samples.size() - 2U], false, device_scale);
      }
    }
  }
  return result;
}

}  // namespace vecto::geometry
