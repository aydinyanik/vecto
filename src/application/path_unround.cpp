#include "path_unround.hpp"

#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vecto::core {
namespace {

double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }

std::optional<PathAnchorIntent> sharp_intersection(const PathAnchorIntent& first,
                                                  const PathAnchorIntent& last,
                                                  bool restore_live_radius) {
  if (first.corner_radius || last.corner_radius || !first.outgoing || !last.incoming)
    return std::nullopt;
  const double first_length = std::hypot(first.outgoing->x, first.outgoing->y);
  const double last_length = std::hypot(last.incoming->x, last.incoming->y);
  if (first_length <= 1.0e-12 || last_length <= 1.0e-12) return std::nullopt;
  // Both arc handles point toward the missing corner. Intersect rays, not infinite
  // lines: a crossing behind an endpoint is not a recoverable rounded corner.
  const Point a{first.outgoing->x / first_length, first.outgoing->y / first_length};
  const Point b{last.incoming->x / last_length, last.incoming->y / last_length};
  const double determinant = cross(a, b);
  if (std::abs(determinant) <= 1.0e-8) return std::nullopt;
  const Point delta{last.position.x - first.position.x, last.position.y - first.position.y};
  const double along_first = cross(delta, b) / determinant;
  const double along_last = cross(delta, a) / determinant;
  const double tolerance = std::hypot(delta.x, delta.y) * 1.0e-9;
  if (along_first <= tolerance || along_last <= tolerance) return std::nullopt;
  const Point position{first.position.x + a.x * along_first, first.position.y + a.y * along_first};
  if (!std::isfinite(position.x) || !std::isfinite(position.y)) return std::nullopt;

  auto merged = first;
  if (restore_live_radius) {
    // A circular fillet has equal tangent distances from the sharp corner.
    // Radius = tangent distance * tan(interior angle / 2), at any corner angle.
    const double distance = (along_first + along_last) * 0.5;
    if (std::abs(along_first - along_last) > distance * 1.0e-4) return std::nullopt;
    const double cosine = std::clamp(a.x * b.x + a.y * b.y, -1.0, 1.0);
    const double radius = distance * std::abs(determinant) / (1.0 + cosine);
    const double sweep = std::acos(-cosine);
    const double handle = 4.0 / 3.0 * radius * std::tan(sweep * 0.25);
    // Do not invent a live radius for an ellipse or an arbitrary bowed Bezier.
    if (!std::isfinite(radius) || radius <= 0.0 ||
        std::abs(first_length - handle) > handle * 1.0e-3 ||
        std::abs(last_length - handle) > handle * 1.0e-3) return std::nullopt;
    merged.corner_radius = radius;
  }
  merged.position = position;
  // Handles are stored as offsets. Rebase the surviving outer handles so their
  // actual control points stay put when the endpoints meet at the corner.
  if (first.incoming)
    merged.incoming = Point{first.position.x + first.incoming->x - position.x,
                            first.position.y + first.incoming->y - position.y};
  merged.outgoing = last.outgoing;
  if (last.outgoing)
    merged.outgoing = Point{last.position.x + last.outgoing->x - position.x,
                            last.position.y + last.outgoing->y - position.y};
  merged.type = merged.incoming || merged.outgoing ? PathPointType::corner : PathPointType::sharp;
  return merged;
}

}  // namespace

bool unround_path_corners(PathIntent& path, std::span<const std::pair<Uuid, Uuid>> selected_nodes,
                         bool restore_live_radius) {
  std::unordered_map<Uuid, std::unordered_set<Uuid>> selection;
  for (const auto& [contour, anchor] : selected_nodes) selection[contour].insert(anchor);
  bool changed = false;
  for (auto& contour : path.contours) {
    const auto selected = selection.find(contour.id);
    const auto count = contour.anchors.size();
    if (selected == selection.end() || selected->second.size() < 2 || count < 3) continue;
    std::vector<std::optional<PathAnchorIntent>> replacements(count);
    std::vector<bool> removed(count);
    bool contour_changed = false;
    for (std::size_t i = 0; i < contour.segments.size(); ++i) {
      const auto next = (i + 1) % count;
      // Both adjoining segments must exist. Closed contours also work across the seam.
      if (!contour.closed && (i == 0 || next + 1 == count)) continue;
      if (removed[i] || replacements[i] || removed[next] || replacements[next] ||
          !selected->second.contains(contour.anchors[i].id) ||
          !selected->second.contains(contour.anchors[next].id)) continue;
      auto merged = sharp_intersection(contour.anchors[i], contour.anchors[next], restore_live_radius);
      if (!merged) continue;
      replacements[i] = std::move(merged);
      removed[next] = true;
      contour_changed = true;
    }
    if (!contour_changed) continue;
    PathContourIntent result;
    result.id = contour.id;
    result.closed = contour.closed;
    result.anchors.reserve(count);
    result.segments.reserve(contour.segments.size());
    for (std::size_t i = 0; i < count; ++i) {
      if (removed[i]) continue;
      result.anchors.push_back(replacements[i] ? std::move(*replacements[i]) : std::move(contour.anchors[i]));
      // Keep the adjoining segment identities; discard only the rounding segment.
      const auto outgoing = replacements[i] ? (i + 1) % count : i;
      if (outgoing < contour.segments.size()) result.segments.push_back(contour.segments[outgoing]);
    }
    contour = std::move(result);
    changed = true;
  }
  return changed;
}

}  // namespace vecto::core
