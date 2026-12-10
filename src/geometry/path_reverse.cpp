#include "vecto/geometry/path_reverse.hpp"
#include <algorithm>
#include <numeric>

namespace vecto::geometry {
namespace {
using namespace core;
Point endpoint(const PathElement& element) {
  return element.points[element.verb == PathVerb::cubic ? 2 : element.verb == PathVerb::quadratic ? 1 : 0];
}
template<class Range>
void append_ranges(std::vector<Range>& output, const Range& source, const std::vector<std::size_t>& map) {
  std::vector<Range> parts;
  for (auto i = source.first; i < std::min(source.end, map.size()); ++i) {
    const auto index = map[i];
    if (!parts.empty() && (index == parts.back().end || index + 1 == parts.back().first)) {
      parts.back().first = std::min(parts.back().first, index);
      parts.back().end = std::max(parts.back().end, index + 1);
    } else {
      auto part = source; part.first = index; part.end = index + 1; parts.push_back(std::move(part));
    }
  }
  std::ranges::sort(parts, {}, &Range::first);
  const auto first = output.size();
  for (auto& part : parts) {
    if (output.size() > first && output.back().end == part.first) output.back().end = part.end;
    else output.push_back(std::move(part));
  }
}
}

core::CanonicalPath reverse_path(const core::CanonicalPath& path) {
  auto result = path;
  std::vector<std::size_t> segments(path.elements.size()), anchors(path.elements.size());
  std::iota(segments.begin(), segments.end(), 0);
  std::iota(anchors.begin(), anchors.end(), 0);
  for (std::size_t first = 0; first < path.elements.size();) {
    if (path.elements[first].verb != PathVerb::move) { ++first; continue; }
    auto end = first + 1;
    while (end < path.elements.size() && path.elements[end].verb != PathVerb::move &&
           path.elements[end].verb != PathVerb::close) ++end;
    const auto last = end - 1;
    result.elements[first].points[0] = endpoint(path.elements[last]);
    for (auto i = first; i <= last; ++i) anchors[i] = first + last - i;
    // Shared with Extend Curve's former single-open-contour reversal: controls
    // exchange sides and the previous endpoint becomes the new segment endpoint.
    for (auto i = first + 1; i <= last; ++i) {
      auto element = path.elements[i];
      const auto start = endpoint(path.elements[i - 1]);
      if (element.verb == PathVerb::cubic) {
        std::swap(element.points[0], element.points[1]); element.points[2] = start;
      } else if (element.verb == PathVerb::quadratic) element.points[1] = start;
      else element.points[0] = start;
      segments[i] = first + end - i;
      result.elements[segments[i]] = element;
    }
    first = end;
  }
  result.cubic_sources.clear();
  for (auto source : path.cubic_sources) if (source.matches(path)) {
    source.element = segments[source.element];
    std::ranges::reverse(source.fragment);
    std::swap(source.parameter_start, source.parameter_end);
    result.cubic_sources.push_back(std::move(source));
  }
  result.selections.clear(); result.point_anchors.clear(); result.contour_sources.clear();
  for (const auto& source : path.selections)
    append_ranges(result.selections, source,
                  selection_marks_points(source.selection.key) ? anchors : segments);
  for (const auto& source : path.point_anchors) append_ranges(result.point_anchors, source, anchors);
  for (const auto& source : path.contour_sources) append_ranges(result.contour_sources, source, segments);
  return result;
}
}
