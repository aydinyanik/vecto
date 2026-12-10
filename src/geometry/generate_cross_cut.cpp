#include "generate_cross_cut.hpp"
#include "point_math.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/knife.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <tuple>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::PathVerb;
using core::Point;
using Interval = std::pair<double, double>;
constexpr double kEpsilon = 1e-9;
constexpr std::size_t kLeafBudget = 100'000;
constexpr std::size_t kPairBudget = 4'000'000;

using point_math::cross;
using point_math::dot;
using point_math::length;
using point_math::lerp;
using point_math::sub;
using point_math::update_bounds;

struct Source final {
  ArcLengthTable table;
  std::vector<std::vector<std::size_t>> elements;
  std::vector<std::size_t> starts;
  std::vector<std::vector<Interval>> cuts;
};

Source source_data(const CanonicalPath& path, core::EvaluationQuality quality) {
  Source result{build_arc_length_table(path, quality), {}, {}, {}};
  Point current{}, start{};
  for (std::size_t i = 0; i < path.elements.size(); ++i) {
    const auto& e = path.elements[i];
    if (e.verb == PathVerb::move) {
      result.starts.push_back(i);
      result.elements.emplace_back();
      current = start = e.points[0];
    } else if (!result.elements.empty()) {
      if (e.verb != PathVerb::close || current != start) result.elements.back().push_back(i);
      current = e.verb == PathVerb::close ? start :
          e.points[e.verb == PathVerb::cubic ? 2 : e.verb == PathVerb::quadratic ? 1 : 0];
    }
  }
  result.starts.push_back(path.elements.size());
  result.cuts.resize(result.table.contours.size());
  return result;
}

struct Chord final {
  std::size_t source{}, contour{}, segment{};
  double t0{}, t1{1.0};
  Point a{}, b{}, low{}, high{};
  bool straight{};
  mutable std::optional<Interval> coordinates{};
};

struct Flatness final { double span{}, polygon{}, deviation{}; };

Flatness flatness(const std::array<Point, 4>& p) noexcept {
  const auto delta = sub(p[3], p[0]);
  const double span = length(delta);
  const double polygon = length(sub(p[1], p[0])) + length(sub(p[2], p[1])) +
                         length(sub(p[3], p[2]));
  const double deviation = span > kEpsilon ?
      std::max(std::abs(cross(sub(p[1], p[0]), delta)),
               std::abs(cross(sub(p[2], p[0]), delta))) / span : polygon;
  return {span, polygon, deviation};
}

bool flatten(std::vector<Chord>& chords, const Chord& chord, const std::array<Point, 4>& cubic,
             double tolerance) {
  auto is_flat = [tolerance](const std::array<Point, 4>& p) {
    const auto f = flatness(p);
    return f.deviation <= tolerance && f.polygon - f.span <= tolerance;
  };
  auto emit_piece = [&](const std::array<Point, 4>& p, double t0, double t1) {
    if (chords.size() == kLeafBudget) return false;
    const auto f = flatness(p);
    const auto delta = sub(p[3], p[0]);
    Chord piece = chord;
    piece.t0 = t0; piece.t1 = t1;
    piece.a = p[0]; piece.b = p[3];
    piece.low = {std::min(p[0].x, p[3].x) - tolerance, std::min(p[0].y, p[3].y) - tolerance};
    piece.high = {std::max(p[0].x, p[3].x) + tolerance, std::max(p[0].y, p[3].y) + tolerance};
    piece.straight = f.deviation <= std::min(tolerance * 1e-4, 1e-12 * std::max(1.0, f.span)) &&
        dot(sub(p[1], p[0]), delta) >= 0 && dot(sub(p[2], p[1]), delta) >= 0 &&
        dot(sub(p[3], p[2]), delta) >= 0;
    chords.push_back(piece);
    return true;
  };
  return point_math::subdivide_cubic(cubic, 0, 24, false, is_flat, emit_piece);
}

Point position(const ArcLengthSegment& s, double t) {
  const auto& p = s.cubic;
  if (s.kind == ArcLengthSegmentKind::line) return lerp(p[0], p[3], t);
  return point_math::cubic_point(p[0], p[1], p[2], p[3], t);
}

Point tangent(const ArcLengthSegment& s, double t) {
  const auto& p = s.cubic;
  if (s.kind == ArcLengthSegmentKind::line) return sub(p[3], p[0]);
  return point_math::cubic_derivative(p[0], p[1], p[2], p[3], t);
}

bool intersection(const Chord& a, const Chord& b, const std::vector<Source>& sources,
                  double tolerance, double& ta, double& tb, Point& point) {
  const auto da = sub(a.b, a.a), db = sub(b.b, b.a), offset = sub(b.a, a.a);
  const double determinant = cross(da, db);
  if (std::abs(determinant) <= 1e-10 * length(da) * length(db)) return false;
  const double u = cross(offset, db) / determinant, v = cross(offset, da) / determinant;
  if (u < -kEpsilon || u > 1 + kEpsilon || v < -kEpsilon || v > 1 + kEpsilon) return false;
  ta = std::lerp(a.t0, a.t1, std::clamp(u, 0.0, 1.0));
  tb = std::lerp(b.t0, b.t1, std::clamp(v, 0.0, 1.0));
  const auto& sa = sources[a.source].table.contours[a.contour].segments[a.segment];
  const auto& sb = sources[b.source].table.contours[b.contour].segments[b.segment];
  for (unsigned step = 0; step < 12; ++step) {
    const auto residual = sub(position(sa, ta), position(sb, tb));
    const auto va = tangent(sa, ta), vb = tangent(sb, tb);
    const double divisor = cross(va, vb);
    if (std::abs(divisor) <= 1e-10 * length(va) * length(vb)) return false;
    if (length(residual) <= 1e-8) break;
    ta -= cross(residual, vb) / divisor;
    tb -= cross(residual, va) / divisor;
    if (ta < a.t0 - .001 || ta > a.t1 + .001 || tb < b.t0 - .001 || tb > b.t1 + .001)
      return false;
    ta = std::clamp(ta, 0.0, 1.0); tb = std::clamp(tb, 0.0, 1.0);
  }
  point = position(sa, ta);
  return length(sub(point, position(sb, tb))) <= std::max(1e-8, tolerance * .001);
}

// Reject continuous joins, shared endpoints and tangential touches, including
// corners that approach and leave the same side of the other branch.
bool crosses(const Source& source, const Chord& chord, double parameter, Point other_tangent) {
  const auto& contour = source.table.contours[chord.contour];
  if (parameter > kEpsilon && parameter < 1 - kEpsilon) return true;
  const auto join = chord.segment + (parameter >= 1 - kEpsilon ? 1 : 0);
  const auto count = contour.segments.size();
  if (!contour.closed && (join == 0 || join == count)) return false;
  const auto& before = contour.segments[(join + count - 1) % count];
  const auto& after = contour.segments[join % count];
  return cross(sub(position(before, 1), position(before, 1 - .00001)), other_tangent) *
         cross(sub(position(after, .00001), position(after, 0)), other_tangent) > 0;
}

// A capsule supplies a conservative candidate interval even when the subject
// stops before the centerline. Cuts are still emitted as native curve intervals.
std::optional<Interval> capsule_interval(const Chord& subject, const Chord& over, double radius) {
  const auto d = sub(subject.b, subject.a), axis = sub(over.b, over.a);
  const double dd = dot(d, d), span = length(axis);
  if (dd <= kEpsilon * kEpsilon) return {};
  double first = 1, last = 0;
  const auto include = [&](double low, double high) {
    low = std::max(0.0, low); high = std::min(1.0, high);
    if (low <= high) { first = std::min(first, low); last = std::max(last, high); }
  };
  for (const auto center : {over.a, over.b}) {
    const auto offset = sub(subject.a, center);
    const double b = dot(offset, d), c = dot(offset, offset) - radius * radius;
    const double discriminant = b * b - dd * c;
    if (discriminant >= 0) {
      const double root = std::sqrt(discriminant);
      include((-b - root) / dd, (-b + root) / dd);
    }
  }
  if (span > kEpsilon) {
    double low = 0, high = 1;
    const auto clip = [&](double start, double slope, double minimum, double maximum) {
      if (std::abs(slope) <= kEpsilon) return start >= minimum && start <= maximum;
      double a = (minimum - start) / slope, b = (maximum - start) / slope;
      if (a > b) std::swap(a, b);
      low = std::max(low, a); high = std::min(high, b);
      return low <= high;
    };
    const auto offset = sub(subject.a, over.a);
    if (clip(dot(offset, axis) / span, dot(d, axis) / span, 0, span) &&
        clip(cross(offset, axis) / span, cross(d, axis) / span, -radius, radius)) include(low, high);
  }
  if (last <= first) return {};
  return Interval{first, last};
}

double chord_parameter(const ArcLengthSegment& segment, const Chord& chord, double fraction) {
  if (fraction <= 0) return chord.t0;
  if (fraction >= 1) return chord.t1;
  if (segment.kind == ArcLengthSegmentKind::line) return std::lerp(chord.t0, chord.t1, fraction);
  const auto delta = sub(chord.b, chord.a);
  const double squared_span = dot(delta, delta), target = fraction * squared_span;
  double low = chord.t0, high = chord.t1;
  double parameter = std::lerp(low, high, fraction);
  // Geometric flatness does not imply uniform Bezier parameter speed.
  // Safeguarded Newton converges quickly on ordinary spans; bisection still
  // bounds stationary derivatives while the projection residual controls accuracy.
  for (unsigned i = 0; i < 36; ++i) {
    const double residual = dot(sub(position(segment, parameter), chord.a), delta) - target;
    if (std::abs(residual) <= squared_span * 1e-13) return parameter;
    if (residual < 0) low = parameter; else high = parameter;
    const double derivative = dot(tangent(segment, parameter), delta);
    const double next = derivative > 0 ? parameter - residual / derivative : low;
    parameter = next > low && next < high ? next : (low + high) * .5;
  }
  return parameter;
}

double clearance_coordinate(const Source& source, const Chord& chord, double parameter, std::size_t& work) {
  const auto& contour = source.table.contours[chord.contour];
  const auto& segment = contour.segments[chord.segment];
  double coordinate = normalized_length_at_parameter(source.table, chord.contour, chord.segment, parameter);
  if (segment.kind == ArcLengthSegmentKind::line || parameter <= 0 || parameter >= 1) return coordinate;
  double low = segment.cumulative / contour.length, high = (segment.cumulative + segment.length) / contour.length;
  // The forward table interpolates inside a length leaf; a geometrically flat
  // cubic can still have highly nonuniform speed. Invert the same native lookup
  // used by path_interval so its emitted endpoint matches the clearance boundary.
  for (unsigned iteration = 0; iteration < 36; ++iteration) {
    if (++work > kPairBudget) break;
    const auto sample = path_coordinate_at(source.table, chord.contour, coordinate);
    if (sample.segment == chord.segment && std::abs(sample.parameter - parameter) < 1e-10) return coordinate;
    const bool before = sample.segment < chord.segment ||
        (sample.segment == chord.segment && sample.parameter < parameter);
    if (before) low = coordinate; else high = coordinate;
    const double next = sample.segment == chord.segment ? coordinate -
        (sample.parameter - parameter) * length(tangent(segment, sample.parameter)) / contour.length : -1;
    coordinate = next > low && next < high ? next : (low + high) * .5;
  }
  return coordinate;
}

Interval chord_coordinates(const Source& source, const Chord& chord, std::size_t& work) {
  if (!chord.coordinates) chord.coordinates = Interval{
      clearance_coordinate(source, chord, chord.t0, work),
      clearance_coordinate(source, chord, chord.t1, work)};
  return *chord.coordinates;
}

bool clearance_cuts(const Chord& loser, const Chord& winner, std::vector<Source>& sources,
                    const std::vector<CanonicalPath>& input, const core::CrossCutIntent& intent,
                    const GenerateEvaluationContext& context, double maximum_radius,
                    double tolerance, std::size_t& work, std::size_t& cut_count) {
  if (maximum_radius <= kEpsilon) return true;
  auto& source = sources[loser.source];
  const auto& contour = source.table.contours[loser.contour];
  if (contour.length <= kEpsilon) return true;
  const bool self = loser.source == winner.source && loser.contour == winner.contour;
  if (self) {
    const auto follows = [&](const Chord& a, const Chord& b) {
      return (a.segment == b.segment && a.t1 == b.t0) ||
          (a.t1 == 1 && b.t0 == 0 && (a.segment + 1 == b.segment ||
              (contour.closed && a.segment + 1 == contour.segments.size() && b.segment == 0)));
    };
    if (follows(loser, winner) || follows(winner, loser)) return true;
  }
  const auto domain = capsule_interval(loser, winner, maximum_radius + 2 * tolerance);
  if (!domain) return true;
  const bool fields = context.parameter_value || context.parameter_influence ||
      context.component_value || context.component_influence;
  const double constant_radius = std::isfinite(intent.gap_size) ? std::clamp(intent.gap_size, 0.0, 1e6) * .5 : 0;
  bool check_self = self;
  if (self) {
    const auto a = chord_coordinates(source, loser, work), b = chord_coordinates(source, winner, work);
    if (work > kPairBudget) return false;
    double minimum = std::max({0.0, a.first - b.second, b.first - a.second}) * contour.length;
    double maximum = std::max(std::abs(a.first - b.second), std::abs(a.second - b.first)) * contour.length;
    if (contour.closed) {
      const double first = std::min(minimum, contour.length - minimum);
      const double last = std::min(maximum, contour.length - maximum);
      const double furthest = minimum <= contour.length * .5 && maximum >= contour.length * .5 ?
          contour.length * .5 : std::max(first, last);
      minimum = std::min(first, last); maximum = furthest;
    }
    // Most nearby chords are one continuous branch. Cache their arc bounds once
    // and avoid solving arc coordinates at every distance/Field sample.
    if (!fields && maximum < 2 * constant_radius - tolerance) return true;
    check_self = minimum <= 2 * maximum_radius + 3 * tolerance;
  }
  const auto& segment = contour.segments[loser.segment];
  const auto append = [&](double low, double high) {
    if (high <= low) return true;
    if (++cut_count > kLeafBudget) return false;
    // Keep native parameters until overlapping capsule cuts have been united.
    // Only the final union boundaries need expensive arc-coordinate inversion.
    source.cuts[loser.contour].emplace_back(
        static_cast<double>(loser.segment) + chord_parameter(segment, loser, low),
        static_cast<double>(loser.segment) + chord_parameter(segment, loser, high));
    return true;
  };
  if (!fields && !check_self && loser.straight) {
    const auto cut = capsule_interval(loser, winner, constant_radius);
    if (!cut) return true;
    const auto axis = sub(winner.b, winner.a);
    const auto middle = lerp(loser.a, loser.b, (cut->first + cut->second) * .5);
    const double squared_span = dot(axis, axis);
    const double projection = squared_span > kEpsilon * kEpsilon ?
        std::clamp(dot(sub(middle, winner.a), axis) / squared_span, 0.0, 1.0) : 0;
    // A parallel span exactly on the capsule boundary is a touch, not a cut.
    return length(sub(middle, lerp(winner.a, winner.b, projection))) >= constant_radius ||
        append(cut->first, cut->second);
  }
  const auto& over = sources[winner.source];
  const auto& over_segment = over.table.contours[winner.contour].segments[winner.segment];
  const auto axis = sub(winner.b, winner.a);
  const double squared_span = dot(axis, axis), subject_span = length(sub(loser.b, loser.a));
  const auto component = context.for_component(input[loser.source], source.elements[loser.contour][loser.segment]);
  const auto clearance = [&](double fraction) {
    if (++work > kPairBudget) return 0.0;
    const double parameter = chord_parameter(segment, loser, fraction);
    const auto point = position(segment, parameter);
    const double projection = squared_span > kEpsilon * kEpsilon ?
        std::clamp(dot(sub(point, winner.a), axis) / squared_span, 0.0, 1.0) : 0;
    const double sampled = component.value(core::kCrossCutGapSize, intent.gap_size,
        point, static_cast<std::uint32_t>(loser.source));
    const double radius = std::isfinite(sampled) ? std::clamp(sampled, 0.0, 1e6) * .5 : 0;
    double value = length(sub(point, lerp(winner.a, winner.b, projection))) - radius;
    if (check_self) {
      const double a = clearance_coordinate(source, loser, parameter, work);
      const double b = clearance_coordinate(over, winner, chord_parameter(over_segment, winner, projection), work);
      double separation = std::abs(a - b);
      if (contour.closed) separation = std::min(separation, 1 - separation);
      // Connected neighbors are the same branch, not competing self-crossings.
      value = std::max(value, 2 * radius + tolerance - separation * contour.length);
    }
    return value;
  };
  const double spacing = std::max(4 * tolerance, std::min(1.0, intent.gap_size * .125));
  const double steps = fields ? std::max(8.0, std::ceil(subject_span * (domain->second - domain->first) / spacing)) : 8;
  if (work > kPairBudget || steps > static_cast<double>(kPairBudget - work)) return false;
  const auto count = static_cast<std::size_t>(steps);
  double previous = domain->first, previous_value = clearance(previous), start = previous;
  for (std::size_t step = 1; step <= count; ++step) {
    const double next = std::lerp(domain->first, domain->second, static_cast<double>(step) / count);
    const double value = clearance(next);
    if (work > kPairBudget) return false;
    if ((value < 0) != (previous_value < 0)) {
      double low = previous, high = next;
      for (unsigned iteration = 0; iteration < 48 && (high - low) * subject_span > tolerance * .01; ++iteration) {
        const double middle = (low + high) * .5;
        if ((clearance(middle) < 0) == (previous_value < 0)) low = middle;
        else high = middle;
        if (work > kPairBudget) return false;
      }
      const double boundary = (low + high) * .5;
      if (value < 0) start = boundary;
      else if (!append(start, boundary)) return false;
    }
    previous = next; previous_value = value;
  }
  return previous_value >= 0 || append(start, domain->second);
}

bool resolve_clearance_cuts(std::vector<Source>& sources, std::size_t& work) {
  for (auto& source : sources) for (std::size_t c = 0; c < source.cuts.size(); ++c) {
    auto& cuts = source.cuts[c];
    if (cuts.empty()) continue;
    std::ranges::sort(cuts);
    std::size_t merged{};
    for (const auto& cut : cuts) {
      if (merged && cut.first <= cuts[merged - 1].second)
        cuts[merged - 1].second = std::max(cuts[merged - 1].second, cut.second);
      else cuts[merged++] = cut;
    }
    cuts.resize(merged);
    const auto coordinate = [&](double parameter) {
      const auto segment = std::min(static_cast<std::size_t>(parameter), source.table.contours[c].segments.size() - 1);
      return clearance_coordinate(source, Chord{0, c, segment}, parameter - static_cast<double>(segment), work);
    };
    for (auto& [start, end] : cuts) {
      start = coordinate(start); end = coordinate(end);
      if (work > kPairBudget) return false;
    }
  }
  return true;
}

void cut_interval(std::vector<Interval>& cuts, double center, double gap, double length, bool closed) {
  if (gap >= length && closed) { cuts.emplace_back(0, 1); return; }
  const double half = gap / (2 * length);
  const double low = center - half, high = center + half;
  cuts.emplace_back(std::max(0.0, low), std::min(1.0, high));
  if (closed && low < 0) cuts.emplace_back(1 + low, 1);
  if (closed && high > 1) cuts.emplace_back(0, high - 1);
}

std::vector<Interval> retained_intervals(std::vector<Interval> cuts, bool closed) {
  std::ranges::sort(cuts);
  std::vector<Interval> result;
  double cursor{};
  for (const auto& [low, high] : cuts) {
    if (low > cursor + kEpsilon) result.emplace_back(cursor, low);
    cursor = std::max(cursor, high);
  }
  if (cursor < 1 - kEpsilon) result.emplace_back(cursor, 1);
  if (closed && result.size() > 1 && result.front().first == 0 && result.back().second == 1) {
    result.back().second = result.front().second;
    result.erase(result.begin()); // One continuous surviving piece through the seam.
  }
  return result;
}

void append_interval(CanonicalPath& output, const CanonicalPath& input, const Source& source,
                     std::size_t contour, double start, double end, bool join = false) {
  if (end < start) {
    append_interval(output, input, source, contour, start, 1);
    append_interval(output, input, source, contour, 0, end, true);
    return;
  }
  const auto part = path_interval(source.table, contour, start, end);
  if (part.elements.size() < 2) return;
  const auto first = path_coordinate_at(source.table, contour, start);
  const auto last = path_coordinate_at(source.table, contour, end);
  if (!join) output.elements.push_back(part.elements.front());
  std::size_t element = 1;
  for (std::size_t segment = first.segment; segment <= last.segment; ++segment) {
    if ((segment == last.segment ? last.parameter : 1.0) <=
        (segment == first.segment ? first.parameter : 0.0)) continue;
    const auto begin = output.elements.size();
    output.elements.push_back(part.elements[element++]);
    core::inherit_selection(input, source.elements[contour][segment], output, begin);
  }
}

}  // namespace

GenerateResult evaluate_cross_cut(const std::vector<CanonicalPath>& input,
    const core::GenerateModifierIntent& intent, std::size_t max_output_segments,
    const GenerateEvaluationContext& context) {
  const auto overflow = [] { return GenerateResult{{}, true, false}; };
  const double tolerance = context.quality == core::EvaluationQuality::interactive ? .05 :
      context.quality == core::EvaluationQuality::final ? .002 : .01;
  std::vector<Source> sources;
  std::vector<Chord> chords;
  std::size_t input_elements{};
  for (std::size_t i = 0; i < input.size(); ++i) {
    input_elements += input[i].elements.size();
    if (input_elements > kLeafBudget) return overflow();
    sources.push_back(source_data(input[i], context.quality));
    const auto& contours = sources.back().table.contours;
    for (std::size_t c = 0; c < contours.size(); ++c)
      for (std::size_t s = 0; s < contours[c].segments.size(); ++s) {
        auto p = contours[c].segments[s].cubic;
        if (contours[c].segments[s].kind == ArcLengthSegmentKind::line)
          p = {p[0], p[0], p[3], p[3]};
        if (!flatten(chords, {i, c, s}, p, tolerance)) return overflow();
      }
  }
  std::vector<std::size_t> order(chords.size());
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return chords[a].low.x < chords[b].low.x; });
  const double envelope = context.maximum_value ? context.maximum_value(core::kCrossCutGapSize, intent.cross_cut.gap_size) :
      context.parameter_value || context.component_value ? 1e6 : intent.cross_cut.gap_size;
  const double radius = intent.cross_cut.trim_by_gap ? (std::isfinite(envelope) ? std::clamp(envelope, 0.0, 1e6) : 1e6) * .5 : 0;
  std::size_t work{}, cut_count{};
  for (std::size_t i = 0; i < order.size(); ++i) {
    const auto& a = chords[order[i]];
    for (std::size_t j = i + 1; j < order.size(); ++j) {
      const auto& b = chords[order[j]];
      if (b.low.x > a.high.x + radius) break;
      if (++work > kPairBudget) return overflow();
      if (b.low.y > a.high.y + radius || b.high.y < a.low.y - radius) continue;
      if (intent.cross_cut.trim_by_gap) {
        const bool a_first = a.source != b.source ?
            ((a.source < b.source) != intent.cross_cut.reverse_objects) :
            ((std::tie(a.contour, a.segment, a.t0) < std::tie(b.contour, b.segment, b.t0)) != intent.cross_cut.reverse_path);
        if (!clearance_cuts(a_first ? b : a, a_first ? a : b, sources, input,
            intent.cross_cut, context, radius, tolerance, work, cut_count)) return overflow();
        continue;
      }
      double ta{}, tb{};
      Point point;
      if (!intersection(a, b, sources, tolerance, ta, tb, point)) continue;
      const double la = normalized_length_at_parameter(sources[a.source].table, a.contour, a.segment, ta);
      const double lb = normalized_length_at_parameter(sources[b.source].table, b.contour, b.segment, tb);
      if (a.source == b.source && a.contour == b.contour &&
          (std::abs(la - lb) < kEpsilon || std::abs(la - lb) > 1 - kEpsilon)) continue;
      const auto& sa = sources[a.source].table.contours[a.contour].segments[a.segment];
      const auto& sb = sources[b.source].table.contours[b.contour].segments[b.segment];
      if (!crosses(sources[a.source], a, ta, tangent(sb, tb)) ||
          !crosses(sources[b.source], b, tb, tangent(sa, ta))) continue;
      const bool a_first = a.source != b.source ?
          ((a.source < b.source) != intent.cross_cut.reverse_objects) :
          ((std::tie(a.contour, la) < std::tie(b.contour, lb)) != intent.cross_cut.reverse_path);
      const auto& loser = a_first ? b : a;
      auto& source = sources[loser.source];
      const auto& contour = source.table.contours[loser.contour];
      const auto component = context.for_component(input[loser.source], source.elements[loser.contour][loser.segment]);
      const double sampled = component.value(core::kCrossCutGapSize, intent.cross_cut.gap_size,
          point, static_cast<std::uint32_t>(loser.source));
      const double gap = std::isfinite(sampled) ? std::clamp(sampled, 0.0, 1e6) : 0;
      if (gap <= kEpsilon || contour.length <= kEpsilon) continue;
      if (++cut_count > kLeafBudget) return overflow();
      cut_interval(source.cuts[loser.contour], a_first ? lb : la, gap, contour.length, contour.closed);
    }
  }
  if (intent.cross_cut.trim_by_gap && !resolve_clearance_cuts(sources, work)) return overflow();
  GenerateResult result;
  result.valid_empty = true;
  std::size_t used{};
  const auto append = [&](CanonicalPath path, std::size_t source) {
    if (path.elements.size() < 2) return true;
    used += path.elements.size();
    if (used > max_output_segments) return false;
    result.paths.emplace_back(std::move(path), GenerateRole::primary, source);
    return true;
  };
  for (std::size_t i = 0; i < input.size(); ++i) {
    const auto& source = sources[i];
    if (std::ranges::all_of(source.cuts, [](const auto& cuts) { return cuts.empty(); })) {
      if (!append(input[i], i)) return overflow();
      continue;
    }
    CanonicalPath intact;
    intact.fill_rule = input[i].fill_rule;
    for (std::size_t c = 0; c < source.cuts.size(); ++c) {
      if (source.cuts[c].empty()) {
        for (std::size_t e = source.starts[c]; e < source.starts[c + 1]; ++e) {
          const auto begin = intact.elements.size();
          intact.elements.push_back(input[i].elements[e]);
          core::inherit_selection(input[i], e, intact, begin);
        }
        continue;
      }
      for (const auto& [start, end] : retained_intervals(source.cuts[c], source.table.contours[c].closed)) {
        CanonicalPath path;
        path.fill_rule = input[i].fill_rule;
        append_interval(path, input[i], source, c, start, end);
        if (!path.elements.empty()) update_bounds(path);
        if (!append(std::move(path), i)) return overflow();
      }
    }
    if (!intact.elements.empty()) update_bounds(intact);
    if (!append(std::move(intact), i)) return overflow();
  }
  return result;
}

KnifeCurveResult cut_curve(const CanonicalPath& input,
    const std::vector<CanonicalPath>& gaps, const std::vector<CanonicalPath>& seams,
    core::EvaluationQuality quality, bool join_closed_seams) {
  const auto overflow = [] { return KnifeCurveResult{{}, "Knife curve intersection budget exceeded"}; };
  const double tolerance = quality == core::EvaluationQuality::interactive ? .05 :
      quality == core::EvaluationQuality::final ? .002 : .01;
  std::vector<Source> sources{source_data(input, quality)};
  for (const auto& gap : gaps) sources.push_back(source_data(gap, quality));
  for (const auto& seam : seams) sources.push_back(source_data(seam, quality));
  std::vector<Chord> chords;
  for (std::size_t i = 0; i < sources.size(); ++i)
    for (std::size_t c = 0; c < sources[i].table.contours.size(); ++c) {
      const auto& contour = sources[i].table.contours[c];
      for (std::size_t s = 0; s < contour.segments.size(); ++s) {
        auto p = contour.segments[s].cubic;
        if (contour.segments[s].kind == ArcLengthSegmentKind::line) p = {p[0], p[0], p[3], p[3]};
        if (!flatten(chords, {i, c, s}, p, tolerance)) return overflow();
      }
    }
  std::vector<std::size_t> boundaries;
  for (std::size_t i = 0; i < chords.size(); ++i) if (chords[i].source) boundaries.push_back(i);
  std::ranges::sort(boundaries, {}, [&](std::size_t i) { return chords[i].low.x; });
  std::size_t work{};
  for (const auto& subject : chords) {
    if (subject.source) continue;
    for (const auto index : boundaries) {
      const auto& boundary = chords[index];
      if (boundary.low.x > subject.high.x) break;
      if (++work > kPairBudget) return overflow();
      if (boundary.high.x < subject.low.x || boundary.low.y > subject.high.y ||
          boundary.high.y < subject.low.y) continue;
      double ta{}, tb{}; Point point;
      if (!intersection(subject, boundary, sources, tolerance, ta, tb, point)) continue;
      const double u = normalized_length_at_parameter(sources[0].table, subject.contour, subject.segment, ta);
      sources[0].cuts[subject.contour].emplace_back(u, u);
    }
  }
  KnifeCurveResult result;
  const auto& source = sources.front();
  for (std::size_t c = 0; c < source.table.contours.size(); ++c) {
    const bool join_seam = join_closed_seams && source.table.contours[c].closed;
    for (const auto& [start, end] : retained_intervals(source.cuts[c], join_seam)) {
      const double span = end > start ? end - start : end + 1.0 - start;
      const double center = std::fmod(start + span * .5, 1.0);
      const auto middle = path_coordinate_at(source.table, c, center).point;
      if (std::ranges::any_of(gaps, [&](const auto& gap) { return core::point_in_path(gap, middle); })) continue;
      CanonicalPath part; part.fill_rule = input.fill_rule;
      if (source.cuts[c].empty() && source.table.contours[c].closed) {
        for (std::size_t e = source.starts[c]; e < source.starts[c + 1]; ++e) {
          const auto begin = part.elements.size();
          part.elements.push_back(input.elements[e]); core::inherit_selection(input, e, part, begin);
        }
      } else if (end <= start) {
        // The surviving span runs on through the closed contour's start point.
        append_interval(part, input, source, c, start, 1.0);
        append_interval(part, input, source, c, 0.0, end, true);
      } else append_interval(part, input, source, c, start, end);
      if (part.elements.size() < 2) continue;
      update_bounds(part);
      result.fragments.push_back({std::move(part), c, start, end, source.table.contours[c].length});
    }
  }
  return result;
}

}  // namespace vecto::geometry
