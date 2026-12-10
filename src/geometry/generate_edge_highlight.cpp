#include "generate_edge_highlight.hpp"
#include "sdf_blend_internal.hpp"
#include "point_math.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace vecto::geometry {
namespace {
using namespace core;
using point_math::add;
using point_math::cross;
using point_math::length;
using point_math::mul;
using point_math::sub;
Point unit(Point a) { const double n = length(a); return n > 1e-12 ? mul(a, 1 / n) : Point{}; }
double wrap(double t) { return t - std::floor(t); }

CanonicalPath closed_input(const CanonicalPath& source) {
  CanonicalPath result;
  result.fill_rule = source.fill_rule;
  result.bounds = source.bounds;
  std::size_t start{};
  for (std::size_t i = 0; i < source.elements.size(); ++i) {
    if (source.elements[i].verb == PathVerb::move) start = i;
    if (source.elements[i].verb == PathVerb::close)
      result.elements.insert(result.elements.end(), source.elements.begin() + start,
                             source.elements.begin() + i + 1);
  }
  return result;
}

// Three-point Gaussian quadrature integrates x*y' - y*x' exactly for a cubic.
double contour_area(const ArcLengthContour& contour) {
  double area{};
  const auto origin = contour.segments.front().cubic[0];
  constexpr double offsets[]{-.7745966692414834, 0, .7745966692414834};
  constexpr double weights[]{5.0 / 9, 8.0 / 9, 5.0 / 9};
  for (const auto& segment : contour.segments) {
    const auto& p = segment.cubic;
    if (segment.kind == ArcLengthSegmentKind::line) {
      area += cross(sub(p[0], origin), sub(p[3], origin));
      continue;
    }
    for (int i = 0; i < 3; ++i) {
      const double t = (offsets[i] + 1) * .5, u = 1 - t;
      const auto point = add(add(mul(sub(p[0], origin), u*u*u), mul(sub(p[1], origin), 3*u*u*t)),
                             add(mul(sub(p[2], origin), 3*u*t*t), mul(sub(p[3], origin), t*t*t)));
      const auto tangent = add(add(mul(sub(p[1], p[0]), 3*u*u), mul(sub(p[2], p[1]), 6*u*t)),
                               mul(sub(p[3], p[2]), 3*t*t));
      area += weights[i] * .5 * cross(point, tangent);
    }
  }
  return area * .5;
}

struct RimSample { Point outer, inner; };
double midpoint_error(Point a, Point b, Point middle) {
  return length(sub(middle, mul(add(a, b), .5)));
}

double inward_reach(Point point, Point normal, double requested,
                    const sdf_detail::InputField& boundary, double tolerance) {
  // Along a true inward normal, the source point remains a nearest boundary
  // point until the medial axis. Beyond it, another edge (including the other
  // side of a rounded tip) is closer: bevel facets meet at that ridge.
  const auto owned = [&](double distance) {
    return sdf_detail::closed_boundary_distance(sub(point, mul(normal, distance)), boundary)
        >= distance - 2 * tolerance;
  };
  if (requested <= 0 || owned(requested)) return requested;
  double low{}, high = requested;
  for (int i = 0; i < 32 && high - low > tolerance; ++i) {
    const double middle = (low + high) * .5;
    if (owned(middle)) low = middle;
    else high = middle;
  }
  return low;
}

using RibbonEdges = std::map<std::array<double, 4>, std::size_t>;

void append_ribbon_edge(RibbonEdges& edges, Point a, Point b) {
  const auto opposite = edges.find({b.x, b.y, a.x, a.y});
  if (opposite == edges.end()) ++edges[{a.x, a.y, b.x, b.y}];
  else if (--opposite->second == 0) edges.erase(opposite);
}

bool append_ribbon_triangle(RibbonEdges& edges, std::size_t& segments,
                            Point a, Point b, Point c, std::size_t max_segments) {
  const double area = cross(sub(b, a), sub(c, a));
  if (std::abs(area) <= 1e-12) return true;
  if (max_segments - segments < 4) return false;
  segments += 4;
  if (area < 0) std::swap(b, c);
  append_ribbon_edge(edges, a, b);
  append_ribbon_edge(edges, b, c);
  append_ribbon_edge(edges, c, a);
  return true;
}

bool ribbon_spike(Point a, Point b, Point c, double tolerance) {
  const auto incoming = sub(b, a), outgoing = sub(c, b);
  return incoming.x * outgoing.x + incoming.y * outgoing.y <= 0 &&
      std::abs(cross(incoming, outgoing)) <= tolerance * std::max(length(incoming), length(outgoing));
}

// Removes near-collinear out-and-back spikes, including across the closed
// contour's seam, and appends the remaining closed polygon.
void append_despiked(CanonicalPath& path, const std::vector<Point>& raw, double tolerance) {
  std::vector<Point> points;
  for (const auto& point : raw) {
    while (points.size() > 1 && ribbon_spike(points[points.size() - 2], points.back(), point, tolerance))
      points.pop_back();
    if (points.empty() || points.back() != point) points.push_back(point);
  }
  while (points.size() > 1 && points.back() == points.front()) points.pop_back();
  std::size_t first{};
  while (points.size() - first > 2) {
    if (ribbon_spike(points[points.size() - 2], points.back(), points[first], tolerance))
      points.pop_back();
    else if (ribbon_spike(points.back(), points[first], points[first + 1], tolerance)) ++first;
    else break;
  }
  if (points.size() - first < 3) return;
  path.elements.push_back({PathVerb::move, {{points[first++], {}, {}}}});
  for (; first < points.size(); ++first)
    path.elements.push_back({PathVerb::line, {{points[first], {}, {}}}});
  path.elements.push_back({PathVerb::close, {}});
}

bool stitch_ribbon(RibbonEdges& edges, CanonicalPath& path, double tolerance) {
  // Cancel shared faces in exact sample coordinates, before PathOps can round
  // newly intersected edges differently in successive pairwise unions. The
  // remaining directed cycles have exactly the sum of the positive faces'
  // winding, including folds; no signed ribbon can cut a hole in an overlap.
  path.fill_rule = FillRule::non_zero;
  while (!edges.empty()) {
    auto edge = edges.begin();
    const Point start{edge->first[0], edge->first[1]};
    std::vector<Point> points{start};
    for (;;) {
      const Point incoming{edge->first[2] - edge->first[0], edge->first[3] - edge->first[1]};
      const Point end{edge->first[2], edge->first[3]};
      if (--edge->second == 0) edges.erase(edge);
      if (end == start) break;
      // Collapsed offsets also create near-collinear out-and-back spikes, even
      // when their endpoints are far apart. Remove those sub-tolerance slivers
      // from the stitched boundary, after shared-face cancellation; dropping
      // individual thin triangles earlier would open cracks between neighbors.
      while (points.size() > 1 && ribbon_spike(points[points.size() - 2], points.back(), end, tolerance))
        points.pop_back();
      if (points.back() != end) points.push_back(end);
      constexpr double lowest = std::numeric_limits<double>::lowest();
      edge = edges.lower_bound({end.x, end.y, lowest, lowest});
      if (edge == edges.end() || edge->first[0] != end.x || edge->first[1] != end.y)
        return false;
      auto next = edge;
      double turn = -std::numbers::pi;
      for (auto candidate = edge; candidate != edges.end() && candidate->first[0] == end.x &&
           candidate->first[1] == end.y; ++candidate) {
        const Point outgoing{candidate->first[2] - end.x, candidate->first[3] - end.y};
        const double angle = std::atan2(cross(incoming, outgoing),
                                       incoming.x * outgoing.x + incoming.y * outgoing.y);
        if (angle > turn) { turn = angle; next = candidate; }
      }
      edge = next;
    }
    append_despiked(path, points, tolerance);
  }
  return true;
}

// PathOps resolves exactly cancelled faces, but a fan of facets collapsing onto
// a corner's ridge can still leave a near-zero-width out-and-back spike along
// the mitre. Curve fitting would widen it into a visible crack.
CanonicalPath despike_union(const CanonicalPath& source, double tolerance) {
  CanonicalPath result;
  result.fill_rule = source.fill_rule;
  result.bounds = source.bounds;
  std::vector<Point> points;
  for (const auto& element : source.elements) {
    switch (element.verb) {
      case PathVerb::move: points = {element.points[0]}; break;
      case PathVerb::line: points.push_back(element.points[0]); break;
      case PathVerb::close: append_despiked(result, points, tolerance); points.clear(); break;
      default: return source;
    }
  }
  return result;
}

// PathOps can report success after closing a contour it failed to assemble
// with a straight chord across the shape. Every edge of a faithful union or
// clip lies on one of its inputs, so a midpoint off them exposes that failure.
template <class OnInput>
bool traces_inputs(const CanonicalPath& resolved, OnInput&& on_input) {
  Point cursor{}, start{};
  for (const auto& element : resolved.elements) {
    const auto& p = element.points;
    switch (element.verb) {
      case PathVerb::move: cursor = start = p[0]; continue;
      case PathVerb::line:
        if (!on_input(mul(add(cursor, p[0]), .5))) return false;
        cursor = p[0]; continue;
      case PathVerb::quadratic:
        if (!on_input(mul(add(add(cursor, p[1]), mul(p[0], 2)), .25))) return false;
        cursor = p[1]; continue;
      case PathVerb::cubic:
        if (!on_input(mul(add(add(cursor, p[2]), mul(add(p[0], p[1]), 3)), .125))) return false;
        cursor = p[2]; continue;
      case PathVerb::close:
        if (!on_input(mul(add(cursor, start), .5))) return false;
        cursor = start; continue;
    }
  }
  return true;
}

CanonicalPath smooth_ribbon(const CanonicalPath& source, double tolerance) {
  CanonicalPath result;
  result.fill_rule = source.fill_rule;
  std::vector<Point> points;
  const auto append_range = [&](std::size_t first, std::size_t last) {
    std::vector<PencilSample> samples;
    samples.reserve((last - first) * 2 + 1);
    for (auto i = first; i < last; ++i) {
      samples.push_back({points[i]});
      samples.push_back({mul(add(points[i], points[i + 1]), .5)});
    }
    samples.push_back({points[last]});
    // As with Growth output, the shared fitter's error is in generator-local
    // units. Midpoints constrain the curve between the sampled boundary points.
    const auto fitted = fit_pencil_cleanup_with_error(samples, tolerance, false);
    if (fitted && fitted.cubics.size() < last - first) {
      for (const auto& cubic : fitted.cubics)
        result.elements.push_back({PathVerb::cubic, {{cubic.control1, cubic.control2, cubic.end}}});
    } else {
      for (auto i = first + 1; i <= last; ++i)
        result.elements.push_back({PathVerb::line, {{points[i], {}, {}}}});
    }
  };
  const auto corner = [&](std::size_t i) {
    const auto a = unit(sub(points[i], points[(i + points.size() - 1) % points.size()]));
    const auto b = unit(sub(points[(i + 1) % points.size()], points[i]));
    return a.x * b.x + a.y * b.y < std::cos(std::numbers::pi / 6);
  };
  for (const auto& element : source.elements) {
    if (element.verb == PathVerb::move) points = {element.points[0]};
    else if (element.verb == PathVerb::line) {
      if (points.empty() || points.back() != element.points[0]) points.push_back(element.points[0]);
    } else if (element.verb == PathVerb::close && points.size() > 2) {
      if (points.front() == points.back()) points.pop_back();
      // Start at a real corner when there is one, preserving sharp tips and
      // source corners rather than fitting across the ribbon's closing seam.
      for (std::size_t i = 0; i < points.size(); ++i) {
        if (corner(i)) { std::rotate(points.begin(), points.begin() + i, points.end()); break; }
      }
      std::vector<std::size_t> corners;
      for (std::size_t i = 1; i < points.size(); ++i)
        if (corner(i)) corners.push_back(i);
      points.push_back(points.front());
      corners.push_back(points.size() - 1);
      result.elements.push_back({PathVerb::move, {{points.front(), {}, {}}}});
      std::size_t first{};
      for (const auto last : corners) { append_range(first, last); first = last; }
      result.elements.push_back({PathVerb::close, {}});
    }
  }
  // Conservative control-point bounds also cover any fitted overshoot. The
  // final occupied-source intersection computes the resulting tight bounds.
  double left = source.bounds.x, top = source.bounds.y;
  double right = left + source.bounds.width, bottom = top + source.bounds.height;
  for (const auto& element : result.elements) {
    const int count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::close ? 0 : 1;
    for (int i = 0; i < count; ++i) {
      left = std::min(left, element.points[i].x); top = std::min(top, element.points[i].y);
      right = std::max(right, element.points[i].x); bottom = std::max(bottom, element.points[i].y);
    }
  }
  result.bounds = {left, top, right - left, bottom - top};
  return result;
}
}  // namespace

GenerateResult evaluate_edge_highlight(const std::vector<CanonicalPath>& input,
    const EdgeHighlightIntent& intent, std::size_t max_segments,
    const GenerateEvaluationContext& context) {
  GenerateResult result;
  result.valid_empty = true;
  const auto fail = [&](const char* message) {
    result.paths.clear(); result.overflow = true; result.warning = message; return result;
  };
  if (!valid_edge_highlight(intent)) return fail("Edge Highlight parameters are invalid; source is shown");
  std::vector<std::shared_ptr<const CanonicalPath>> operands;
  std::size_t input_segments{};
  for (const auto& path : input) {
    input_segments += path.elements.size();
    if (input_segments > max_segments) return fail("Edge Highlight input exceeds its segment budget; source is shown");
    auto closed = closed_input(path);
    if (!closed.elements.empty()) operands.push_back(std::make_shared<const CanonicalPath>(std::move(closed)));
  }
  if (operands.empty()) return result;
  const auto combined = evaluate_boolean_paths(operands, BooleanMode::union_, {});
  if (!combined.path) return fail("Edge Highlight could not combine its source silhouettes");
  const auto occupied = normalize_canonical_fill(*combined.path);
  if (!occupied.path) return fail("Edge Highlight could not resolve its source boundary");
  if (occupied.path->elements.empty()) return result;
  const auto table = build_arc_length_table(*occupied.path, context.quality);
  if (table.approximate || table.contours.size() > 512)
    return fail("Edge Highlight boundary exceeds its evaluation budget; source is shown");
  const double tolerance = context.quality == EvaluationQuality::interactive ? .4 :
      context.quality == EvaluationQuality::final ? .04 : .12;
  const double boundary_tolerance = tolerance * .125;
  // Coalesce sub-tolerance slivers before resolving the triangle union. A steep
  // falloff otherwise produces distinct double-precision vertices that collapse
  // or reverse orientation at the Boolean backend's single-precision boundary.
  // A power-of-two grid preserves the same shared vertices and collinearity there.
  const auto& bounds = occupied.path->bounds;
  const double scale = std::max({1.0, std::abs(bounds.x), std::abs(bounds.y),
      std::abs(bounds.x + bounds.width), std::abs(bounds.y + bounds.height)});
  const double grid = std::exp2(std::ceil(std::log2(std::max(tolerance / 16,
                                                          std::ldexp(scale, -22)))));
  const auto snap = [grid](Point p) {
    return Point{std::round(p.x / grid) * grid, std::round(p.y / grid) * grid};
  };
  sdf_detail::SdfData boundary;
  try {
    boundary = sdf_detail::flatten_inputs({{*occupied.path, 0}}, boundary_tolerance, max_segments);
  } catch (const std::overflow_error&) {
    return fail("Edge Highlight boundary exceeds its collision segment budget; source is shown");
  }
  if (boundary.fields.empty() || !boundary.fields.front().closed) return result;

  // Classify occupied sides independently of input winding, including counters
  // in text and reflected source objects. The Boolean-normalized contours never
  // cross, so containment of one boundary point determines nesting parity.
  std::vector<CanonicalPath> contours;
  for (std::size_t i = 0; i < table.contours.size(); ++i) {
    auto path = path_interval(table, i, 0, 1);
    path.elements.push_back({PathVerb::close, {}});
    contours.push_back(std::move(path));
  }
  RibbonEdges edges;
  std::size_t samples_used{}, ribbon_segments{};
  for (std::size_t c = 0; c < table.contours.size(); ++c) {
    const auto& contour = table.contours[c];
    if (!contour.closed || contour.length <= 1e-9 || contour.segments.empty()) continue;
    double side = contour_area(contour) >= 0 ? 1 : -1;
    const auto probe = contour.segments.front().cubic[0];
    for (std::size_t j = 0; j < contours.size(); ++j)
      if (j != c && point_in_path(contours[j], probe)) side = -side;
    const auto local_intent = [&](Point p) {
      EdgeHighlightIntent local = intent;
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) \
      local.M = std::clamp(context.value("highlight." #M, intent.M, p, static_cast<std::uint32_t>(c)), LOW, HIGH);
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
      return local;
    };
    // The source is treated as a flat-faceted bevel of Width, starting Inset
    // inside its edge. Inward offsets end at the medial axis, so facets meet at
    // ridges and mitres like a beveled 3D shape. A facet's light strength is
    // facing^Falloff; its highlight fills the bevel from the edge inward as the
    // strength rises from 0.2 to 0.8, so rotating the light grows and shrinks
    // facets continuously instead of switching them on and off.
    struct Lighting { Point point, normal; double facing, strength; EdgeHighlightIntent local; };
    const auto lighting = [&](double t) {
      const auto coordinate = path_coordinate_at(table, c, wrap(t));
      const auto tangent = unit(path_tangent_at(table, coordinate));
      const auto local = local_intent(coordinate.point);
      const double angle = local.direction * std::numbers::pi / 180;
      const Point normal{side * tangent.y, -side * tangent.x};
      const double facing = normal.x * std::cos(angle) + normal.y * std::sin(angle);
      return Lighting{coordinate.point, normal, facing,
                      facing > 0 ? std::pow(facing, local.falloff) : 0.0, local};
    };
    // Smoothing averages the strength along the boundary with a triangular
    // kernel of its arc-length radius. An average of continuous strengths stays
    // continuous as the light turns and cannot overshoot into lumps. A periodic
    // double integral over [-L/2, 3L/2] answers each window with three lookups;
    // cubic Hermite interpolation with its exact slope keeps it smooth.
    const double step = std::max({std::min(std::max(intent.smoothing, intent.width) * .125, contour.length),
                                  tolerance * 2, contour.length / 4096});
    const auto count = std::max<std::size_t>(8, static_cast<std::size_t>(std::ceil(contour.length / step)));
    const double spacing = contour.length / static_cast<double>(count);
    std::vector<double> first, second;
    const auto strength_at = [&](double t, double raw, double radius) {
      if (radius <= spacing * 2) return raw;
      if (second.empty()) {
        std::vector<double> strength(count);
        for (std::size_t i = 0; i < count; ++i)
          strength[i] = lighting(static_cast<double>(i) / static_cast<double>(count)).strength;
        first.assign(2 * count + 1, 0);
        second.assign(2 * count + 1, 0);
        for (std::size_t k = 1; k <= 2 * count; ++k) {
          const double previous = strength[(k - 1 + count - count / 2) % count];
          const double value = strength[(k + count - count / 2) % count];
          first[k] = first[k - 1] + spacing * (previous + value) * .5;
          second[k] = second[k - 1] + spacing * (first[k - 1] + first[k]) * .5;
        }
      }
      const auto lookup = [&](double x) {
        const double position = std::clamp(x / spacing + static_cast<double>(count / 2), 0.0,
                                            static_cast<double>(2 * count));
        const auto index = std::min(static_cast<std::size_t>(position), 2 * count - 1);
        const double u = position - static_cast<double>(index), u2 = u * u, u3 = u2 * u;
        return (2 * u3 - 3 * u2 + 1) * second[index] + (u3 - 2 * u2 + u) * spacing * first[index] +
               (3 * u2 - 2 * u3) * second[index + 1] + (u3 - u2) * spacing * first[index + 1];
      };
      const double x = t * contour.length;
      return (lookup(x + radius) - 2 * lookup(x) + lookup(x - radius)) / (radius * radius);
    };
    const auto sample = [&](double t) {
      const auto lit = lighting(t);
      const auto& local = lit.local;
      // Averaging must not carry light around a tip onto a facet facing away,
      // past the ridge, so the smoothed strength fades out continuously as the
      // facet itself turns from grazing to facing away.
      // Light is averaged over at least the bevel Width, so the highlight's
      // depth cannot change faster than its own scale: a valley or tip facing
      // the light more directly than its neighbors ramps instead of stepping.
      const double radius = std::min(std::max(local.smoothing, local.width), contour.length * .5);
      const double strength = std::clamp(lit.facing * 4, 0.0, 1.0) *
          strength_at(wrap(t), lit.strength, radius);
      const double ramp = std::clamp((strength - .2) / .6, 0.0, 1.0);
      double depth = local.width * ramp * ramp * (3 - 2 * ramp);
      // A band thinner than 3% of Width (or the tolerance) is a hairline.
      if (depth < std::max(tolerance * .5, local.width * .03)) depth = 0;
      const double reach = inward_reach(lit.point, lit.normal, local.inset + depth,
                                        boundary.fields.front(), boundary_tolerance);
      // Facets clamped at a ridge overlap their neighbor by the tolerance, so
      // two lit facets merge instead of leaving a hairline crack on the mitre.
      // A facet that the Inset already consumes stays empty.
      const bool clamped = reach < local.inset + depth;
      const double outer = std::min(local.inset, reach);
      const double inner = depth <= 0 || reach <= local.inset ? outer :
                           clamped ? reach + tolerance : local.inset + depth;
      if (inner - outer < tolerance * .5) {
        const auto collapsed = snap(sub(lit.point, mul(lit.normal, outer)));
        return RimSample{collapsed, collapsed};
      }
      // Without an inset, start slightly outside the source; the final clip then
      // restores its exact curve instead of a sampled chord.
      const double margin = outer <= 0 ? tolerance : 0;
      return RimSample{snap(sub(lit.point, mul(lit.normal, outer - margin))),
                       snap(sub(lit.point, mul(lit.normal, inner)))};
    };
    std::vector<RimSample> samples{sample(0)};
    bool overflow{};
    const auto subdivide = [&](auto&& self, double a, RimSample first, double b, RimSample last, int depth) -> void {
      if (overflow) return;
      if (++samples_used > max_segments * 2) { overflow = true; return; }
      const double m = (a + b) * .5;
      const auto middle = sample(m);
      const double error = std::max(midpoint_error(first.outer, last.outer, middle.outer),
                                    midpoint_error(first.inner, last.inner, middle.inner));
      if (depth < 18 && (error > tolerance * .25 || (b - a) * contour.length > 8)) {
        self(self, a, first, m, middle, depth + 1);
        self(self, m, middle, b, last, depth + 1);
      } else {
        samples.push_back(last);
        if (samples.size() > max_segments) overflow = true;
      }
    };
    double begin{};
    for (const auto& segment : contour.segments) {
      const double end = std::min(1.0, begin + segment.length / contour.length);
      // Segment boundaries are always retained; adaptive samples resolve both
      // the original curve and the variable-width inner edge.
      subdivide(subdivide, begin, samples.back(), end, sample(end), 0);
      if (overflow) return fail("Edge Highlight exceeded its ribbon segment budget; source is shown");
      begin = end;
    }
    // Boundary-distance bisection and precision snapping can place neighboring
    // medial-axis samples a fraction of a tolerance apart. Weld those collapsed
    // offsets before they become long, almost coincident triangular spokes.
    samples.back() = samples.front();
    const auto weld = [&](Point RimSample::* member) {
      for (std::size_t i = 1; i < samples.size(); ++i)
        if (length(sub(samples[i].*member, samples[i - 1].*member)) <= tolerance * .5)
          samples[i].*member = samples[i - 1].*member;
      // The cluster crossing the contour seam must share its first point too.
      for (std::size_t i = samples.size() - 1; i > 0; --i) {
        if (length(sub(samples[i].*member, samples.front().*member)) > tolerance * .5) break;
        samples[i].*member = samples.front().*member;
      }
    };
    weld(&RimSample::outer);
    weld(&RimSample::inner);
    // Union local swept faces rather than simplifying one signed outline: a
    // folded inner edge must not subtract from another part of the highlight.
    // Split each span because even a local quad can cross itself; independently
    // orient its triangles so every overlap adds under non-zero winding.
    for (std::size_t i = 1; i < samples.size(); ++i) {
      const auto& a = samples[i - 1];
      const auto& b = samples[i];
      if (!append_ribbon_triangle(edges, ribbon_segments, a.outer, b.outer, b.inner, max_segments) ||
          !append_ribbon_triangle(edges, ribbon_segments, a.outer, b.inner, a.inner, max_segments))
        return fail("Edge Highlight exceeded its ribbon segment budget; source is shown");
    }
  }
  if (edges.empty()) return result;
  CanonicalPath ribbon;
  ribbon.bounds = occupied.path->bounds;
  if (!stitch_ribbon(edges, ribbon, tolerance * .5)) return fail("Edge Highlight could not stitch its boundary");
  // The stitched non-zero outline is already a valid fill when PathOps cannot
  // resolve it faithfully.
  const auto flatten = [&](const CanonicalPath& path) {
    auto data = sdf_detail::flatten_inputs({{path, 0}}, boundary_tolerance, max_segments);
    if (data.fields.empty()) throw std::overflow_error("empty");
    return data;
  };
  const auto near = [&](const sdf_detail::InputField& field, Point point) {
    return sdf_detail::closed_boundary_distance(point, field) <= tolerance * .5;
  };
  try {
    const auto stitched = flatten(ribbon);
    const auto resolved = normalize_canonical_fill(ribbon);
    const bool faithful = resolved.path && traces_inputs(*resolved.path, [&](Point point) {
      return near(stitched.fields.front(), point);
    });
    const auto union_path = despike_union(faithful ? *resolved.path : ribbon, tolerance * .5);
    if (union_path.elements.size() > max_segments)
      return fail("Edge Highlight union exceeds its segment budget; source is shown");
    // Clip to the occupied source, which restores its exact curve along the
    // rim. If PathOps fails on the fitted curves, retry the polygonal union;
    // the ribbon itself never leaves the source by more than the tolerance
    // margin, so it is the final fallback.
    const auto clip = [&](const CanonicalPath& path) -> std::optional<CanonicalPath> {
      const auto clipped = evaluate_boolean_paths(
          {std::make_shared<const CanonicalPath>(path), occupied.path}, BooleanMode::intersection, {});
      if (!clipped.path || clipped.result_segments > max_segments) return std::nullopt;
      const auto operand = flatten(path);
      if (!traces_inputs(*clipped.path, [&](Point point) {
            return near(operand.fields.front(), point) || near(boundary.fields.front(), point); }))
        return std::nullopt;
      return *clipped.path;
    };
    const auto smooth = smooth_ribbon(union_path, tolerance * .5);
    auto output = clip(smooth);
    if (!output) output = clip(union_path);
    if (!output) output = smooth;
    // Drop specks too small to read as a highlight, such as a facet that an
    // Inset almost removes at a small rounded tip.
    const double speck = std::max(tolerance * tolerance, std::pow(intent.width * .03, 2));
    CanonicalPath kept;
    kept.fill_rule = output->fill_rule;
    kept.bounds = output->bounds;
    for (std::size_t begin = 0; begin < output->elements.size();) {
      auto end = begin + 1;
      while (end < output->elements.size() && output->elements[end].verb != PathVerb::move) ++end;
      double area{};
      Point cursor = output->elements[begin].points[0], start = cursor;
      for (auto i = begin + 1; i < end; ++i) {
        const auto& element = output->elements[i];
        const int count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::quadratic ? 2 :
                          element.verb == PathVerb::line ? 1 : 0;
        for (int k = 0; k < count; ++k) { area += cross(cursor, element.points[k]); cursor = element.points[k]; }
      }
      area += cross(cursor, start);
      if (std::abs(area) * .5 >= speck)
        kept.elements.insert(kept.elements.end(), output->elements.begin() + static_cast<std::ptrdiff_t>(begin),
                             output->elements.begin() + static_cast<std::ptrdiff_t>(end));
      begin = end;
    }
    output = std::move(kept);
    if (output->elements.size() > max_segments)
      return fail("Edge Highlight output exceeds its segment budget; source is shown");
    if (!output->elements.empty()) result.paths.push_back({std::move(*output), GenerateRole::primary});
  } catch (const std::overflow_error&) {
    return fail("Edge Highlight union exceeds its segment budget; source is shown");
  }
  return result;
}
}  // namespace vecto::geometry
