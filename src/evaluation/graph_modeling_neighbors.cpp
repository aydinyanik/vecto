#include "graph_modeling_neighbors.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vecto::core {
namespace {
constexpr std::size_t kMaximumLines = kGraphLoopElements / 2;

bool spend_query_step(const GraphElementView& consumer, std::string& error, const char* message) {
  if (++consumer.query_work <= kGraphLoopWork) return true;
  error = message;
  return false;
}
}

GraphPointIndex::GraphPointIndex(const GraphElementView& view) {
  points_.reserve(view.points.size());
  for (const auto& point : view.points) points_.push_back(point.attributes.position);

  std::vector<std::size_t> order(points_.size());
  std::iota(order.begin(), order.end(), 0);
  nodes_.reserve(points_.size());

  const auto build = [&](auto&& self, std::size_t first, std::size_t end, bool y) -> std::size_t {
    if (first == end) return none;
    const auto mid = first + (end - first) / 2;
    const auto begin = order.begin();
    std::nth_element(begin + std::ptrdiff_t(first), begin + std::ptrdiff_t(mid), begin + std::ptrdiff_t(end),
        [&](std::size_t a, std::size_t b) {
          const auto left = y ? points_[a].y : points_[a].x;
          const auto right = y ? points_[b].y : points_[b].x;
          return left == right ? a < b : left < right;
        });
    const auto n = nodes_.size();
    nodes_.push_back({order[mid], none, none, order[mid], y});
    nodes_[n].lower = self(self, first, mid, !y);
    nodes_[n].upper = self(self, mid + 1, end, !y);
    for (const auto child : {nodes_[n].lower, nodes_[n].upper}) {
      if (child != none) nodes_[n].minimum = std::min(nodes_[n].minimum, nodes_[child].minimum);
    }
    return n;
  };
  root_ = build(build, 0, order.size(), false);
}

std::pair<std::size_t, double> GraphPointIndex::find(Point position, const GraphElementView& consumer,
    std::string& error) const {
  std::size_t best = none;
  double distance = std::numeric_limits<double>::infinity();

  const auto query = [&](auto&& self, std::size_t n) -> void {
    // An exact hit can only be beaten by a lower point index at the same position.
    if (n == none || !error.empty() || (distance == 0 && nodes_[n].minimum >= best)) return;
    if (!spend_query_step(consumer, error, "Nearest sampling exceeds the 1000000-query-step budget.")) return;

    const auto& node = nodes_[n];
    const auto candidate = points_[node.point];
    const auto dx = position.x - candidate.x;
    const auto dy = position.y - candidate.y;
    const auto squared = dx * dx + dy * dy;
    if (squared < distance || (squared == distance && node.point < best)) {
      best = node.point;
      distance = squared;
    }

    const auto delta = node.y ? dy : dx;
    self(self, delta < 0 ? node.lower : node.upper);
    if (delta * delta <= distance) self(self, delta < 0 ? node.upper : node.lower);
  };
  query(query, root_);
  return {best, std::sqrt(distance)};
}

void GraphPointIndex::within(Point position, double radius, const GraphElementView& consumer, std::string& error,
    const Visitor& visit) const {
  // A negative or non-finite radius reaches nothing.
  if (!(radius >= 0) || !std::isfinite(radius)) return;
  const auto limit = radius * radius;

  const auto query = [&](auto&& self, std::size_t n) -> void {
    if (n == none || !error.empty()) return;
    if (!spend_query_step(consumer, error, "Neighbor search exceeds the 1000000-query-step budget.")) return;

    const auto& node = nodes_[n];
    const auto candidate = points_[node.point];
    const auto dx = position.x - candidate.x;
    const auto dy = position.y - candidate.y;
    const auto squared = dx * dx + dy * dy;
    if (squared <= limit) visit(node.point, squared);

    const auto delta = node.y ? dy : dx;
    self(self, delta < 0 ? node.lower : node.upper);
    if (delta * delta <= limit) self(self, delta < 0 ? node.upper : node.lower);
  };
  query(query, root_);
}

GraphPointIndex::Neighbors GraphPointIndex::neighbors(Point position, double radius, std::size_t ignored,
    const GraphElementView& consumer, std::string& error) const {
  Neighbors result;
  double best = std::numeric_limits<double>::infinity();
  within(position, radius, consumer, error, [&](std::size_t point, double squared) {
    if (point == ignored) return;
    ++result.count;
    if (squared < best || (squared == best && point < result.nearest)) {
      result.nearest = point;
      best = squared;
    }
  });
  if (result.nearest != none) result.distance = std::sqrt(best);
  return result;
}

GraphGeometryPtr graph_connect_neighbors(const std::vector<GraphValue>& args, std::string& error) {
  const auto view = graph_element_view(std::get<GraphGeometryPtr>(args[0]), error);
  if (!error.empty()) return {};

  const auto radius = std::get<double>(args[1]);
  const auto connections = std::get<std::int64_t>(args[2]);
  if (!std::isfinite(radius) || radius < 0) {
    error = "Connect Neighbors Radius must be 0 or more.";
    return {};
  }
  if (connections < 0 || connections > 64) {
    error = "Connect Neighbors Max Connections must be between 0 and 64.";
    return {};
  }

  const GraphPointIndex index(view);
  const auto limit = static_cast<std::size_t>(connections);
  using Candidate = std::pair<double, std::size_t>;
  using Line = std::pair<std::size_t, std::size_t>;
  std::vector<Candidate> candidates;
  std::vector<Line> lines;

  for (std::size_t i = 0; i < view.points.size() && limit > 0; ++i) {
    candidates.clear();
    index.within(index.points()[i], radius, view, error, [&](std::size_t point, double squared) {
      if (point != i) candidates.emplace_back(squared, point);
    });
    if (!error.empty()) return {};

    // Nearest first; equal distances keep the lowest point index.
    if (candidates.size() > limit) {
      std::partial_sort(candidates.begin(), candidates.begin() + std::ptrdiff_t(limit), candidates.end());
      candidates.resize(limit);
    }
    for (const auto& [squared, point] : candidates) {
      (void)squared;
      lines.emplace_back(std::min(i, point), std::max(i, point));
    }
    // Each line is listed at most twice, so this many entries cannot fit the budget.
    if (lines.size() > kMaximumLines * 2) break;
  }

  std::sort(lines.begin(), lines.end());
  lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
  if (lines.size() > kMaximumLines) {
    error = "Connect Neighbors exceeds the 100000-line budget. Lower Radius or Max Connections.";
    return {};
  }
  if (lines.empty()) return std::make_shared<GraphGeometry>();

  CanonicalPath path;
  std::vector<std::size_t> sources;
  std::vector<std::string> suffixes;
  path.elements.reserve(lines.size() * 2);
  sources.reserve(lines.size() * 2);
  suffixes.reserve(lines.size() * 2);
  for (const auto& [first, second] : lines) {
    path.elements.push_back({PathVerb::move, {view.points[first].attributes.position, {}, {}}});
    path.elements.push_back({PathVerb::line, {view.points[second].attributes.position, {}, {}}});
    sources.push_back(first);
    sources.push_back(second);
    // A point joins several lines, so each copy names the point it connects to.
    suffixes.push_back("/to/" + view.points[second].id);
    suffixes.push_back("/to/" + view.points[first].id);
  }

  const auto remapped = graph_remap_points(view, std::move(path), sources, error, suffixes);
  if (!remapped) return {};

  // Open two-point lines never enclose area, whatever the source members were.
  auto result = std::make_shared<GraphGeometry>(*remapped);
  for (auto& member : result->members) member.filled_region = false;
  return result;
}
} // namespace vecto::core
