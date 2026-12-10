#include "set_transfer.hpp"

#include "point_math.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::PathVerb;
using core::Point;

Point end_point(const core::PathElement& element) noexcept {
  return element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
}

bool carried(const core::EvaluatedSelection& span, const core::Uuid& skip) {
  return span.selection.owner != skip;
}

// A flattened source segment: the source element `element` it lies on.
struct Segment final {
  Point a, b;
  std::uint32_t source{};
  std::size_t element{};
};

// Uniform grid of items with bounding boxes, nearest-first search by rings of cells.
class Grid final {
 public:
  Grid(std::vector<std::pair<core::Rect, std::size_t>> boxes) {
    if (boxes.empty()) return;
    core::Rect bounds = boxes.front().first;
    for (const auto& [box, item] : boxes) {
      const double x = std::min(bounds.x, box.x);
      const double y = std::min(bounds.y, box.y);
      const double right = std::max(bounds.x + bounds.width, box.x + box.width);
      const double bottom = std::max(bounds.y + bounds.height, box.y + box.height);
      bounds = {x, y, right - x, bottom - y};
    }
    origin_ = {bounds.x, bounds.y};
    side_ = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(boxes.size())))));
    cell_ = std::max({bounds.width / side_, bounds.height / side_, 1e-6});
    cells_.assign(side_ * side_, {});
    for (const auto& [box, item] : boxes)
      for (auto y = index(box.y - origin_.y); y <= index(box.y + box.height - origin_.y); ++y)
        for (auto x = index(box.x - origin_.x); x <= index(box.x + box.width - origin_.x); ++x)
          cells_[y * side_ + x].push_back(item);
  }
  // Calls `distance(item)` for candidates until no farther ring can hold a nearer one.
  template <class Distance>
  void nearest(Point point, Distance&& distance) const {
    if (cells_.empty()) return;
    const auto column = static_cast<std::ptrdiff_t>(index(point.x - origin_.x));
    const auto row = static_cast<std::ptrdiff_t>(index(point.y - origin_.y));
    double best = std::numeric_limits<double>::infinity();
    const auto count = static_cast<std::ptrdiff_t>(side_);
    for (std::ptrdiff_t ring = 0; ring <= count; ++ring) {
      if (std::isfinite(best) && (static_cast<double>(ring) - 1.0) * cell_ > best) break;
      for (auto y = row - ring; y <= row + ring; ++y)
        for (auto x = column - ring; x <= column + ring; ++x) {
          if (std::max(std::abs(x - column), std::abs(y - row)) != ring || x < 0 || y < 0 || x >= count || y >= count)
            continue;
          for (const auto item : cells_[static_cast<std::size_t>(y * count + x)]) best = std::min(best, distance(item));
        }
    }
  }

 private:
  [[nodiscard]] std::size_t index(double offset) const noexcept {
    return static_cast<std::size_t>(std::clamp(std::floor(offset / cell_), 0.0, static_cast<double>(side_ - 1)));
  }
  Point origin_{};
  double cell_{1.0};
  std::size_t side_{1};
  std::vector<std::vector<std::size_t>> cells_;
};

double segment_distance(Point point, Point a, Point b) {
  const Point edge = point_math::sub(b, a);
  const double squared = point_math::dot(edge, edge);
  const double t = squared > 0.0 ? std::clamp(point_math::dot(point_math::sub(point, a), edge) / squared, 0.0, 1.0) : 0.0;
  return point_math::length(point_math::sub(point, point_math::lerp(a, b, t)));
}

// Adds `selection` to output element `element`, extending a span that ends there.
void add(CanonicalPath& output, const core::SelectionSetRef& selection, std::size_t element) {
  for (auto& span : output.selections)
    if (span.selection == selection && span.first <= element && element < span.end) return;
  for (auto& span : output.selections)
    if (span.selection == selection && span.end == element) { span.end = element + 1; return; }
  output.selections.push_back({selection, element, element + 1});
}

}  // namespace

void transfer_sets(std::span<const CanonicalPath* const> sources, CanonicalPath& output, const core::Uuid& skip) {
  if (output.elements.empty() || std::ranges::none_of(sources, [&](const CanonicalPath* source) {
        return source && std::ranges::any_of(source->selections, [&](const auto& span) { return carried(span, skip); });
      })) return;
  // Source segments, curves flattened in eight pieces: identity needs no more.
  std::vector<Segment> segments;
  for (std::uint32_t index = 0; index < sources.size(); ++index) {
    const auto* source = sources[index];
    if (!source) continue;
    Point current{}, start{};
    for (std::size_t element = 0; element < source->elements.size(); ++element) {
      const auto& value = source->elements[element];
      if (value.verb == PathVerb::move) { current = start = value.points[0]; continue; }
      const auto piece = [&](Point to) { segments.push_back({current, to, index, element}); current = to; };
      if (value.verb == PathVerb::line) piece(value.points[0]);
      else if (value.verb == PathVerb::close) piece(start);
      else {
        const Point from = current;
        const bool cubic = value.verb == PathVerb::cubic;
        const Point c1 = cubic ? value.points[0] : point_math::lerp(from, value.points[0], 2.0 / 3.0);
        const Point c2 = cubic ? value.points[1] : point_math::lerp(value.points[1], value.points[0], 2.0 / 3.0);
        const Point to = cubic ? value.points[2] : value.points[1];
        for (int step = 1; step <= 8; ++step) piece(point_math::cubic_point(from, c1, c2, to, step / 8.0));
      }
    }
  }
  if (segments.empty()) return;
  std::vector<std::pair<core::Rect, std::size_t>> boxes;
  boxes.reserve(segments.size());
  for (std::size_t index = 0; index < segments.size(); ++index) {
    const auto& [a, b, source, element] = segments[index];
    boxes.push_back({{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)}, index});
  }
  const Grid segment_grid(std::move(boxes));
  // Segment sets: each output anchor takes those of the nearest source segment.
  std::vector<std::size_t> anchors;
  for (std::size_t element = 0; element < output.elements.size(); ++element) {
    if (output.elements[element].verb == PathVerb::close) continue;
    anchors.push_back(element);
    const Point point = end_point(output.elements[element]);
    std::size_t nearest = segments.size();
    double best = std::numeric_limits<double>::infinity();
    segment_grid.nearest(point, [&](std::size_t index) {
      const double distance = segment_distance(point, segments[index].a, segments[index].b);
      if (distance < best) { best = distance; nearest = index; }
      return distance;
    });
    if (nearest == segments.size()) continue;
    const auto& [a, b, source, from] = segments[nearest];
    for (const auto& span : sources[source]->selections)
      if (carried(span, skip) && !core::selection_marks_points(span.selection.key) && from >= span.first && from < span.end)
        add(output, span.selection, element);
  }
  // Point sets: each member anchor marks the nearest output anchor.
  std::vector<std::pair<core::Rect, std::size_t>> anchor_boxes;
  for (const auto element : anchors) {
    const Point point = end_point(output.elements[element]);
    anchor_boxes.push_back({{point.x, point.y, 0.0, 0.0}, element});
  }
  const Grid anchor_grid(std::move(anchor_boxes));
  for (const auto* source : sources) {
    if (!source) continue;
    for (const auto& span : source->selections) {
      if (!carried(span, skip) || !core::selection_marks_points(span.selection.key)) continue;
      for (auto element = span.first; element < span.end && element < source->elements.size(); ++element) {
        if (source->elements[element].verb == PathVerb::close) continue;
        const Point point = end_point(source->elements[element]);
        std::size_t nearest = output.elements.size();
        double best = std::numeric_limits<double>::infinity();
        anchor_grid.nearest(point, [&](std::size_t candidate) {
          const double distance = point_math::length(point_math::sub(point, end_point(output.elements[candidate])));
          if (distance < best) { best = distance; nearest = candidate; }
          return distance;
        });
        if (nearest < output.elements.size()) add(output, span.selection, nearest);
      }
    }
  }
}

GenerateResult with_source_sets(const std::vector<CanonicalPath>& input, GenerateResult result,
                                const core::GenerateModifierIntent& intent) {
  using K = core::GenerateModifierKind;
  if (intent.kind != K::segmentize && intent.kind != K::extend_curve && intent.kind != K::vertex_bevel &&
      intent.kind != K::symmetry) return result;
  std::vector<const CanonicalPath*> all;
  for (const auto& path : input) all.push_back(&path);
  for (auto& output : result.paths) {
    if (output.role != GenerateRole::primary) continue;
    auto& path = output.path;
    if (intent.kind != K::symmetry) {
      if (output.source_index && *output.source_index < input.size())
        transfer_sets(std::array{&input[*output.source_index]}, path, intent.id);
      else transfer_sets(all, path, intent.id);
      continue;
    }
    // Copies are moved copies of the source sector: find its sets once and repeat them.
    const auto original = std::ranges::find_if(path.selections, [&](const auto& span) {
      return span.selection == core::SelectionSetRef{intent.id, "generated/original"}; });
    if (original == path.selections.end()) continue;
    const auto [first, end] = std::pair{original->first, original->end};
    CanonicalPath sector;
    sector.elements.assign(path.elements.begin() + static_cast<std::ptrdiff_t>(first),
                           path.elements.begin() + static_cast<std::ptrdiff_t>(end));
    transfer_sets(all, sector, intent.id);
    std::vector<core::EvaluatedSelection> copies;
    for (const auto& span : path.selections)
      if (span.selection.owner == intent.id && span.end - span.first == end - first &&
          (span.selection.key == "generated/original" || span.selection.key == "generated/copies"))
        for (const auto& set : sector.selections) copies.push_back({set.selection, span.first + set.first, span.first + set.end});
    path.selections.insert(path.selections.end(), copies.begin(), copies.end());
  }
  return result;
}

}  // namespace vecto::geometry
