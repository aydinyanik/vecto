#include "growth_internal.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/document_intents.hpp"

#include <set>

namespace vecto::geometry::growth {

bool State::edge(Point a, Point b) {
  if (length(sub(a, b)) < 1e-9 || !finite(a) || !finite(b)) return false;
  if (segments == segment_limit) { warn("Growth output reached the segment limit"); return false; }
  path.elements.push_back({PathVerb::move, {a, {}, {}}});
  path.elements.push_back({PathVerb::line, {b, {}, {}}});
  ++segments;
  return true;
}

void State::contour(const Contour& value) {
  if (value.points.size() < 2) return;
  const auto count = value.points.size() - (value.closed ? 0 : 1);
  if (count > segment_limit - segments) { warn("Growth output reached the segment limit"); return; }
  path.elements.push_back({PathVerb::move, {value.points.front(), {}, {}}});
  for (std::size_t i = 1; i < value.points.size(); ++i)
    path.elements.push_back({PathVerb::line, {value.points[i], {}, {}}});
  if (value.closed) path.elements.push_back({PathVerb::close, {}});
  segments += count;
}

GrowthResult State::finish() {
  if (settings.optimize_output && !path.elements.empty()) optimize_output(*this);
  if (!path.elements.empty()) {
    Point low = path.elements.front().points[0], high = low;
    for (const auto& element : path.elements) if (element.verb != PathVerb::close) {
      // Fitted curves use conservative control-hull bounds.
      const auto count = element.verb == PathVerb::cubic ? 3 : element.verb == PathVerb::quadratic ? 2 : 1;
      for (int i = 0; i < count; ++i) {
        const auto p = element.points[i];
        low.x = std::min(low.x, p.x); low.y = std::min(low.y, p.y);
        high.x = std::max(high.x, p.x); high.y = std::max(high.y, p.y);
      }
    }
    path.bounds = {low.x, low.y, high.x - low.x, high.y - low.y};
    result.geometry.paths.push_back({std::move(path), GenerateRole::primary, {}});
  }
  result.geometry.valid_empty = result.geometry.paths.empty();
  return std::move(result);
}

} // namespace vecto::geometry::growth

namespace vecto::geometry {

GrowthResult evaluate_growth(std::span<const core::CanonicalPath> curves,
    std::span<const core::Point> native, const core::GenerateModifierIntent& intent,
    std::size_t maximum_segments, const GenerateEvaluationContext& context) {
  using namespace growth;
  if (!core::valid_growth_intent(intent.growth) || !core::is_growth_kind(intent.kind)) {
    GrowthResult result;
    result.geometry.valid_empty = true;
    result.warning = "Invalid Growth & Networks parameters";
    return result;
  }
  State s{intent.growth, context, maximum_segments};
  const auto& p = intent.growth;
  const auto limit = static_cast<std::size_t>(p.input_limit);
  std::vector<Point> points;
  std::vector<Contour> contours;
  std::set<std::pair<double, double>> unique;
  const auto add_point = [&](Point point) {
    if (!finite(point) || unique.contains({point.x, point.y})) return false;
    if (points.size() == limit) { s.warn("Input point limit reached; increase Input Point Limit or Curve Spacing"); return false; }
    unique.emplace(point.x, point.y);
    points.push_back(point); return true;
  };
  Contour cloud;
  cloud.closed = p.closed_cloud;
  for (const auto point : native) {
    if (!s.tick()) break;
    if (add_point(point)) cloud.points.push_back(point);
    if (points.size() == limit) { if (native.size() > limit) s.warn("Input point limit reached"); break; }
  }
  if (cloud.points.size() > 1) {
    // Native point order is preserved: users can author the chain with Point Loom
    // upstream when they want a different topology. Curves retain their contours.
    contours.push_back(std::move(cloud));
  }
  for (const auto& curve : curves) {
    if (points.size() >= limit) { s.warn("Input point limit reached"); break; }
    if (core::path_has_only_points(curve)) {
      Contour point_chain{{}, p.closed_cloud};
      for (const auto& element : curve.elements) {
        if (!s.tick()) break;
        if (add_point(element.points[0])) point_chain.points.push_back(element.points[0]);
        if (points.size() >= limit) { s.warn("Input point limit reached"); break; }
      }
      if (point_chain.points.size() > 1) contours.push_back(std::move(point_chain));
      continue;
    }
    if (curve.elements.size() > 100000) { s.warn("Growth input curve exceeds the segment limit"); continue; }
    const auto table = build_arc_length_table(curve, context.quality);
    for (std::size_t i = 0; i < table.contours.size(); ++i) {
      const auto& source = table.contours[i];
      if (source.length < 1e-9) continue;
      const auto wanted = std::max(source.closed ? 3.0 : 2.0,
          std::ceil(source.length / p.sample_spacing) + (source.closed ? 0 : 1));
      const auto count = static_cast<std::size_t>(std::min(wanted, static_cast<double>(limit - points.size())));
      if (wanted > count) s.warn("Curve sampling reached Input Point Limit");
      Contour contour{{}, source.closed};
      for (std::size_t j = 0; j < count; ++j) {
        const auto point = path_coordinate_at(table, i, static_cast<double>(j) /
            std::max<std::size_t>(1, count - (source.closed ? 0 : 1))).point;
        add_point(point);
        if (contour.points.empty() || length(sub(point, contour.points.back())) > 1e-9)
          contour.points.push_back(point);
      }
      if (contour.points.size() > 1) contours.push_back(std::move(contour));
      if (points.size() >= limit) break;
    }
  }
  if (points.empty()) return s.finish();
  using K = core::GenerateModifierKind;
  switch (intent.kind) {
    case K::minimum_spanning_tree: network(s, points, false); break;
    case K::shortest_path: network(s, points, true); break;
    case K::space_colonization: colonize(s, points); break;
    case K::diffusion_limited_aggregation: aggregate(s, points); break;
    case K::differential_growth: differential(s, std::move(contours)); break;
    case K::physarum: physarum(s, points); break;
    case K::eden_growth: eden(s, points); break;
    default: break;
  }
  return s.finish();
}

} // namespace vecto::geometry
