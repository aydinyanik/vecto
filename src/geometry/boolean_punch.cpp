#include "vecto/geometry/boolean_punch.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/path_reverse.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace vecto::geometry {
namespace {
using core::BooleanMode;
using core::CanonicalPath;
using core::PathVerb;
using core::Point;
using Path = std::shared_ptr<const CanonicalPath>;

// Rotation taking the travel direction to +X, so every ray is a horizontal line.
struct Frame final {
  double c{1.0}, s{0.0};
  [[nodiscard]] Point to_frame(Point p) const noexcept { return {c * p.x + s * p.y, -s * p.x + c * p.y}; }
  [[nodiscard]] Point from_frame(Point p) const noexcept { return {c * p.x - s * p.y, s * p.x + c * p.y}; }
};

// A non-horizontal boundary edge stored bottom-up (a.y < b.y).
struct Edge final {
  Point a, b;
  int winding{};
  [[nodiscard]] double x_at(double y) const noexcept {
    return a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y);
  }
};

struct Outline final {
  std::vector<Edge> edges;  // sorted by a.y for the sweep
  std::vector<double> heights;
  bool even_odd{};
  double min_y{std::numeric_limits<double>::infinity()};
  double max_y{-std::numeric_limits<double>::infinity()};
};

constexpr double kMaxSegmentsPerCurve = 256.0;

// Wang's bound: segments that keep a polynomial curve within the tolerance.
std::size_t curve_segments(Point a, Point b, double factor, double tolerance) {
  const double difference = std::max(std::hypot(a.x, a.y), std::hypot(b.x, b.y));
  const double count = std::ceil(std::sqrt(factor * difference / tolerance));
  return std::isfinite(count) ? static_cast<std::size_t>(std::clamp(count, 1.0, kMaxSegmentsPerCurve)) : 1;
}

Outline flatten(const CanonicalPath& path, const Frame& frame, double tolerance) {
  Outline result;
  result.even_odd = path.fill_rule == core::FillRule::even_odd;
  Point start{}, current{};
  bool open = false;
  const auto vertex = [&](Point p) {
    result.heights.push_back(p.y);
    result.min_y = std::min(result.min_y, p.y);
    result.max_y = std::max(result.max_y, p.y);
  };
  const auto line_to = [&](Point next) {
    open = true;
    vertex(next);
    if (current.y != next.y)
      result.edges.push_back(current.y < next.y ? Edge{current, next, 1} : Edge{next, current, -1});
    current = next;
  };
  // Filled contours close implicitly.
  const auto close = [&] {
    if (open && (current.x != start.x || current.y != start.y)) line_to(start);
    open = false;
    current = start;
  };
  for (const auto& element : path.elements) {
    const auto& p = element.points;
    switch (element.verb) {
      case PathVerb::move:
        close();
        start = current = frame.to_frame(p[0]);
        vertex(start);
        break;
      case PathVerb::line: line_to(frame.to_frame(p[0])); break;
      case PathVerb::quadratic: {
        const Point from = current, control = frame.to_frame(p[0]), to = frame.to_frame(p[1]);
        const auto count = curve_segments(
            {from.x - 2 * control.x + to.x, from.y - 2 * control.y + to.y}, {}, 0.25, tolerance);
        for (std::size_t i = 1; i <= count; ++i) {
          const double t = static_cast<double>(i) / static_cast<double>(count), u = 1.0 - t;
          line_to(i == count ? to : Point{u * u * from.x + 2 * u * t * control.x + t * t * to.x,
                                          u * u * from.y + 2 * u * t * control.y + t * t * to.y});
        }
        break;
      }
      case PathVerb::cubic: {
        const Point from = current, c1 = frame.to_frame(p[0]), c2 = frame.to_frame(p[1]),
                    to = frame.to_frame(p[2]);
        const auto count = curve_segments({from.x - 2 * c1.x + c2.x, from.y - 2 * c1.y + c2.y},
                                          {c1.x - 2 * c2.x + to.x, c1.y - 2 * c2.y + to.y}, 0.75, tolerance);
        for (std::size_t i = 1; i <= count; ++i) {
          const double t = static_cast<double>(i) / static_cast<double>(count), u = 1.0 - t;
          const double w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
          line_to(i == count ? to : Point{w0 * from.x + w1 * c1.x + w2 * c2.x + w3 * to.x,
                                          w0 * from.y + w1 * c1.y + w2 * c2.y + w3 * to.y});
        }
        break;
      }
      case PathVerb::close: close(); break;
    }
  }
  close();
  std::ranges::sort(result.edges, {}, [](const Edge& edge) { return edge.a.y; });
  return result;
}

struct Span final {
  const Edge* left{};
  const Edge* right{};
  double left_x{}, right_x{};
};

// Filled spans along rays of increasing height. A queried height must not be
// a vertex height of the outline, so every active edge spans the whole slab.
class Sweep final {
 public:
  explicit Sweep(const Outline& outline) : outline_(outline) {}

  const std::vector<Span>& spans(double y) {
    while (next_ < outline_.edges.size() && outline_.edges[next_].a.y < y)
      active_.push_back(&outline_.edges[next_++]);
    std::erase_if(active_, [y](const Edge* edge) { return edge->b.y <= y; });
    crossings_.clear();
    for (const auto* edge : active_) crossings_.emplace_back(edge->x_at(y), edge);
    std::ranges::sort(crossings_, {}, &std::pair<double, const Edge*>::first);
    spans_.clear();
    int winding = 0;
    Span span;
    for (const auto& [x, edge] : crossings_) {
      const bool was = inside(winding);
      winding += edge->winding;
      if (!was && inside(winding)) span = {edge, nullptr, x, x};
      else if (was && !inside(winding)) {
        span.right = edge;
        span.right_x = x;
        spans_.push_back(span);
      }
    }
    return spans_;
  }

 private:
  [[nodiscard]] bool inside(int winding) const noexcept {
    return outline_.even_odd ? (winding & 1) != 0 : winding != 0;
  }
  const Outline& outline_;
  std::size_t next_{};
  std::vector<const Edge*> active_;
  std::vector<std::pair<double, const Edge*>> crossings_;
  std::vector<Span> spans_;
};

const Span* containing(const std::vector<Span>& spans, double x) {
  const auto found = std::ranges::find_if(spans, [x](const Span& span) {
    return span.left_x <= x && x <= span.right_x;
  });
  return found == spans.end() ? nullptr : &*found;
}

// One moved slab piece: the span [left, right] at the bottom and top heights.
struct Trapezoid final {
  double bottom{}, top{};
  double bottom_left{}, bottom_right{}, top_left{}, top_right{};
};

// Vertically continuous trapezoids form one contour: left side up, right side down.
struct Chain final {
  std::vector<Point> left, right;
};

bool near(double a, double b) noexcept {
  return std::abs(a - b) <= 1e-7 * (1.0 + std::abs(a) + std::abs(b));
}

std::vector<Trapezoid> moved_trapezoids(const Outline& removed, const Outline& body,
                                        const Outline& tool, const PunchSettings& settings) {
  std::vector<double> heights = removed.heights;
  for (const auto* outline : {&body, &tool})
    for (const double y : outline->heights)
      if (y > removed.min_y && y < removed.max_y) heights.push_back(y);
  std::ranges::sort(heights);
  heights.erase(std::unique(heights.begin(), heights.end()), heights.end());
  const bool through = settings.exit == core::PunchExit::through;
  // Merged output overlaps the base slightly so flattened curves leave no seam.
  const double overlap = settings.output == core::PunchOutput::bulge ? settings.tolerance : 0.0;
  Sweep removed_sweep(removed), body_sweep(body), tool_sweep(tool);
  std::vector<Trapezoid> result;
  for (std::size_t i = 0; i + 1 < heights.size(); ++i) {
    const double y0 = heights[i], y1 = heights[i + 1];
    if (!(y1 - y0 > 1e-9 * (1.0 + std::abs(y0)))) continue;
    const double y = 0.5 * (y0 + y1);
    const auto& removed_spans = removed_sweep.spans(y);
    const auto& body_spans = body_sweep.spans(y);
    const auto& tool_spans = tool_sweep.spans(y);
    for (const auto& span : removed_spans) {
      const double middle = 0.5 * (span.left_x + span.right_x);
      const Span* host = containing(body_spans, middle);
      if (!host) continue;
      const Edge* exit = through ? body_spans.back().right : host->right;
      const Span* cutter = containing(tool_spans, middle);
      const Edge* lead = cutter ? cutter->right : span.right;
      // The removed span rides ahead of a cutter that has passed the exit.
      const double gap0 = exit->x_at(y0) - lead->x_at(y0), gap1 = exit->x_at(y1) - lead->x_at(y1);
      double cuts[3]{y0, y1, y1};
      std::size_t count = 2;
      if ((gap0 > 0.0) != (gap1 > 0.0)) {
        const double crossing = y0 + (y1 - y0) * gap0 / (gap0 - gap1);
        if (crossing > y0 && crossing < y1) {
          cuts[1] = crossing;
          count = 3;
        }
      }
      for (std::size_t k = 0; k + 1 < count; ++k) {
        const double bottom = cuts[k], top = cuts[k + 1], half = 0.5 * (bottom + top);
        const bool attached = exit->x_at(half) >= lead->x_at(half);
        const Edge* front = attached ? exit : lead;
        // The overlap stays within the base material ahead of the cutter.
        const auto left = [&](double h) {
          const double x = front->x_at(h);
          return attached ? x - std::clamp(x - lead->x_at(h), 0.0, overlap) : x;
        };
        const auto right = [&](double h) {
          return front->x_at(h) + span.right->x_at(h) - span.left->x_at(h);
        };
        result.push_back({bottom, top, left(bottom), right(bottom), left(top), right(top)});
      }
    }
  }
  return result;
}

Path moved_region(const CanonicalPath& base, const CanonicalPath& cutter, const CanonicalPath& removed,
                  Point direction, const PunchSettings& settings) {
  const double length = std::hypot(direction.x, direction.y);
  if (!(length > 0.0) || !std::isfinite(length)) return nullptr;
  const Frame frame{direction.x / length, direction.y / length};
  const auto removed_outline = flatten(removed, frame, settings.tolerance);
  if (removed_outline.edges.empty()) return nullptr;
  auto trapezoids = moved_trapezoids(removed_outline, flatten(base, frame, settings.tolerance),
                                     flatten(cutter, frame, settings.tolerance), settings);
  std::ranges::stable_sort(trapezoids, {}, &Trapezoid::bottom);
  std::vector<Chain> chains;
  struct Open final { std::size_t chain; double top, left, right; };
  std::vector<Open> open;
  for (const auto& piece : trapezoids) {
    std::erase_if(open, [&](const Open& value) { return value.top < piece.bottom && !near(value.top, piece.bottom); });
    const auto found = std::ranges::find_if(open, [&](const Open& value) {
      return near(value.top, piece.bottom) && near(value.left, piece.bottom_left) &&
          near(value.right, piece.bottom_right);
    });
    std::size_t index = chains.size();
    if (found == open.end()) {
      chains.push_back({{{piece.bottom_left, piece.bottom}}, {{piece.bottom_right, piece.bottom}}});
      open.push_back({index, piece.top, piece.top_left, piece.top_right});
    } else {
      index = found->chain;
      *found = {index, piece.top, piece.top_left, piece.top_right};
    }
    chains[index].left.push_back({piece.top_left, piece.top});
    chains[index].right.push_back({piece.top_right, piece.top});
  }
  if (chains.empty()) return nullptr;
  CanonicalPath path;
  double min_x = std::numeric_limits<double>::infinity(), min_y = min_x;
  double max_x = -min_x, max_y = -min_x;
  for (auto& chain : chains) {
    std::ranges::reverse(chain.right);
    bool first = true;
    for (const auto* side : {&chain.left, &chain.right})
      for (const auto point : *side) {
        const auto mapped = frame.from_frame(point);
        min_x = std::min(min_x, mapped.x);
        min_y = std::min(min_y, mapped.y);
        max_x = std::max(max_x, mapped.x);
        max_y = std::max(max_y, mapped.y);
        path.elements.push_back({first ? PathVerb::move : PathVerb::line, {mapped}});
        first = false;
      }
    path.elements.push_back({PathVerb::close, {}});
  }
  path.bounds = {min_x, min_y, max_x - min_x, max_y - min_y};
  // Chains may touch or overlap where the exit or cutter edge jumps.
  auto normalized = core::normalize_canonical_fill(path);
  return normalized.warning ? nullptr : normalized.path;
}

// Twice the signed area; curves are sampled, which is enough for the sign.
double signed_area(const CanonicalPath& path) {
  double sum{};
  Point start{}, previous{};
  const auto to = [&](Point next) {
    sum += previous.x * next.y - next.x * previous.y;
    previous = next;
  };
  for (const auto& element : path.elements) {
    const auto& p = element.points;
    if (element.verb == PathVerb::move) {
      to(start);
      start = previous = p[0];
    } else if (element.verb == PathVerb::line) {
      to(p[0]);
    } else if (element.verb == PathVerb::close) {
      to(start);
    } else {
      const bool cubic = element.verb == PathVerb::cubic;
      const Point from = previous;
      for (int i = 1; i <= 8; ++i) {
        const double t = i / 8.0, u = 1.0 - t;
        to(cubic ? Point{u * u * u * from.x + 3 * u * u * t * p[0].x + 3 * u * t * t * p[1].x + t * t * t * p[2].x,
                         u * u * u * from.y + 3 * u * u * t * p[0].y + 3 * u * t * t * p[1].y + t * t * t * p[2].y}
                 : Point{u * u * from.x + 2 * u * t * p[0].x + t * t * p[1].x,
                         u * u * from.y + 2 * u * t * p[0].y + t * t * p[1].y});
      }
    }
  }
  to(start);
  return sum;
}

// A normalized path's outer contours share one direction; positive here so
// concatenated pieces add winding instead of cancelling where they overlap.
Path positively_wound(Path path) {
  return signed_area(*path) < 0.0 ? std::make_shared<const CanonicalPath>(reverse_path(*path)) : path;
}

bool overlapping(const core::Rect& a, const core::Rect& b) noexcept {
  return a.x <= b.x + b.width && b.x <= a.x + a.width && a.y <= b.y + b.height && b.y <= a.y + a.height;
}

}  // namespace

PunchResult evaluate_punch_paths(const Path& base, std::span<const PunchCutter> cutters,
                                 const PunchSettings& settings) {
  PunchResult result;
  if (!base || base->elements.empty()) {
    result.path = std::make_shared<const CanonicalPath>();
    return result;
  }
  const core::BooleanEvaluationOptions options{settings.quality, settings.tolerance};
  const auto operation = [&](const Path& a, const Path& b, BooleanMode mode) -> Path {
    ++result.path_operations;
    auto evaluated = core::evaluate_boolean_paths({a, b}, mode, options);
    if (evaluated.warning || !evaluated.path) {
      if (!result.warning) result.warning = evaluated.warning.value_or("Punch path operation produced no result");
      return nullptr;
    }
    return std::move(evaluated.path);
  };
  Path current = base;
  std::vector<Path> slugs;
  for (const auto& cutter : cutters) {
    if (!cutter.path || cutter.path->elements.empty() || current->elements.empty() ||
        !overlapping(current->bounds, cutter.path->bounds)) continue;
    const auto removed = operation(current, cutter.path, BooleanMode::intersection);
    auto remaining = removed ? operation(current, cutter.path, BooleanMode::difference) : nullptr;
    if (!remaining) return result;
    auto moved = removed->elements.empty() ? nullptr
        : moved_region(*current, *cutter.path, *removed, cutter.direction, settings);
    if (moved && settings.output == core::PunchOutput::bulge) {
      // A union of separate pieces keeps each contour's direction as it is, and the
      // path operations do not wind every result alike: match the base so the bulge
      // adds winding instead of opposing it.
      if ((signed_area(*moved) < 0.0) != (signed_area(*remaining) < 0.0))
        moved = std::make_shared<const CanonicalPath>(reverse_path(*moved));
      remaining = operation(remaining, moved, BooleanMode::union_);
      if (!remaining) return result;
    } else if (moved) {
      slugs.push_back(positively_wound(std::move(moved)));
    }
    current = std::move(remaining);
  }
  if (!slugs.empty()) {
    // Normalized contours share one orientation, so concatenation keeps every piece filled.
    core::BooleanPathOperationResult normalized;
    if (current->elements.empty()) normalized.path = current;
    else normalized = core::normalize_canonical_fill(*current);
    if (normalized.warning || !normalized.path) {
      result.warning = normalized.warning.value_or("Punch output normalization failed");
      return result;
    }
    auto combined = std::make_shared<CanonicalPath>(*positively_wound(normalized.path));
    combined->fill_rule = core::FillRule::non_zero;
    for (const auto& slug : slugs) {
      combined->elements.insert(combined->elements.end(), slug->elements.begin(), slug->elements.end());
      const auto& a = combined->bounds;
      const auto& b = slug->bounds;
      if (combined->elements.size() == slug->elements.size()) combined->bounds = b;
      else {
        const double x = std::min(a.x, b.x), y = std::min(a.y, b.y);
        combined->bounds = {x, y, std::max(a.x + a.width, b.x + b.width) - x,
                            std::max(a.y + a.height, b.y + b.height) - y};
      }
    }
    current = std::move(combined);
  }
  result.path = std::move(current);
  return result;
}

}  // namespace vecto::geometry
