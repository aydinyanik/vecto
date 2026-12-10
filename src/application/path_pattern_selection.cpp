#include "vecto/core/path_pattern_selection.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace vecto::core {
PathPatternSelection::PathPatternSelection(const PathIntent& path) {
  // Corner rounding is a generated result; distances follow the authored curve.
  auto unrounded = path;
  for (auto& contour : unrounded.contours)
    for (auto& anchor : contour.anchors) anchor.corner_radius.reset();
  const auto table = geometry::build_arc_length_table(make_editable_path(unrounded), EvaluationQuality::final);
  for (std::size_t c = 0; c < path.contours.size(); ++c) {
    const auto& source = path.contours[c];
    Contour contour;
    contour.closed = source.closed;
    double distance = 0;
    for (std::size_t i = 0; i < source.anchors.size(); ++i) {
      contour.anchors.push_back({path.id, source.id, source.anchors[i].id, PathComponent::anchor});
      contour.distances.push_back(distance);
      if (c < table.contours.size() && i < table.contours[c].segments.size())
        distance += table.contours[c].segments[i].length;
    }
    contour.length = distance;
    contours_.push_back(std::move(contour));
  }
}

std::vector<PathComponentRef> PathPatternSelection::select(const PointPatternOptions& options,
    std::span<const PathComponentRef> original, std::optional<Uuid> active) const {
  std::unordered_set<Uuid> before, chosen;
  for (const auto& component : original) before.insert(component.anchor);
  const auto modulo = [](long long value, long long size) { return (value % size + size) % size; };
  long long preceding = 0;
  for (const auto& contour : contours_) {
    const auto n = static_cast<long long>(contour.anchors.size());
    if (!n) continue;
    long long start = 0;
    if (options.from_active && active) {
      const auto it = std::ranges::find(contour.anchors, *active, &PathComponentRef::anchor);
      if (it != contour.anchors.end()) {
        start = it - contour.anchors.begin();
        if (options.reverse) start = n - 1 - start;
      }
    }
    const auto mark = [&](long long index) {
      if (contour.closed) index = modulo(index, n);
      if (index < 0 || index >= n) return;
      if (options.reverse) index = n - 1 - index;
      chosen.insert(contour.anchors[static_cast<std::size_t>(index)].anchor);
    };
    if (options.mode == PointPatternMode::repeat) {
      const long long take = std::max(1, options.select), gap = std::max(0, options.skip);
      for (long long i = 0; i < n; ++i) {
        const auto ordinal = contour.closed ? modulo(i - start - options.offset, n) : i - start - options.offset;
        if (modulo(ordinal + (options.restart_contours ? 0 : preceding), take + gap) < take) mark(i);
      }
    } else {
      const auto count = std::clamp<long long>(options.count, 1, n);
      std::vector<double> distances;
      if (options.by_distance && contour.length > 0) {
        distances.reserve(static_cast<std::size_t>(n));
        for (long long i = 0; i < n; ++i)
          distances.push_back(options.reverse
              ? contour.distances.back() - contour.distances[static_cast<std::size_t>(n - 1 - i)]
              : contour.distances[static_cast<std::size_t>(i)]);
      }
      for (long long k = 0; k < count; ++k) {
        const double fraction = count == 1 ? 0.0 : double(k) / double(contour.closed ? count : count - 1);
        long long index = std::llround(fraction * double(contour.closed ? n : n - 1));
        if (!distances.empty()) {
          const double target = fraction * contour.length;
          const auto it = std::lower_bound(distances.begin(), distances.end(), target);
          index = it - distances.begin();
          if (index == n) index = n - 1;
          if (index > 0 && target - distances[static_cast<std::size_t>(index - 1)] <=
                              distances[static_cast<std::size_t>(index)] - target) --index;
          if (contour.closed && contour.length - target < std::abs(distances[static_cast<std::size_t>(index)] - target)) index = 0;
        }
        mark(index + start + options.offset);
      }
    }
    if (options.keep_endpoints && !contour.closed) { mark(0); mark(n - 1); }
    preceding += n;
  }
  std::vector<PathComponentRef> result;
  for (const auto& contour : contours_) for (const auto& anchor : contour.anchors) {
    const bool old = before.contains(anchor.anchor), pattern = chosen.contains(anchor.anchor);
    const bool keep = options.combine == PointPatternCombine::replace ? pattern
        : options.combine == PointPatternCombine::add ? old || pattern
        : options.combine == PointPatternCombine::subtract ? old && !pattern : old && pattern;
    if (keep) result.push_back(anchor);
  }
  return result;
}
} // namespace vecto::core
