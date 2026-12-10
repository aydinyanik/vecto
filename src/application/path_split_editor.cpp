#include "vecto/core/editor_core.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/path_point_animation.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) {
  return {false, "Split by Connectivity: " + std::move(message)};
}

struct Bounds final {
  double min_x{INFINITY}, min_y{INFINITY}, max_x{-INFINITY}, max_y{-INFINITY};
  void add(Point p) noexcept {
    min_x = std::min(min_x, p.x); min_y = std::min(min_y, p.y);
    max_x = std::max(max_x, p.x); max_y = std::max(max_y, p.y);
  }
  [[nodiscard]] bool overlaps(const Bounds& other, double eps) const noexcept {
    return min_x <= other.max_x + eps && other.min_x <= max_x + eps &&
        min_y <= other.max_y + eps && other.min_y <= max_y + eps;
  }
  [[nodiscard]] bool contains(const Bounds& other, double eps) const noexcept {
    return min_x <= other.min_x + eps && min_y <= other.min_y + eps &&
        max_x + eps >= other.max_x && max_y + eps >= other.max_y;
  }
};

struct Polyline final {
  std::vector<Point> points;
  Bounds bounds;
  bool closed{};
  double area{};  // Signed shoelace area of the implicitly closed polyline.
  [[nodiscard]] std::size_t segment_count() const noexcept {
    if (points.size() < 2) return 0;
    return closed ? points.size() : points.size() - 1;
  }
  [[nodiscard]] std::pair<Point, Point> segment(std::size_t i) const noexcept {
    return {points[i], points[(i + 1) % points.size()]};
  }
};

Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }
double dot(Point a, Point b) noexcept { return a.x * b.x + a.y * b.y; }

double point_line_distance(Point p, Point a, Point b) noexcept {
  const auto ab = sub(b, a);
  const double length = std::hypot(ab.x, ab.y);
  if (length == 0.0) return std::hypot(p.x - a.x, p.y - a.y);
  return std::abs(cross(ab, sub(p, a))) / length;
}

double point_segment_distance(Point p, Point a, Point b) noexcept {
  const auto ab = sub(b, a);
  const double length2 = dot(ab, ab);
  const double t = length2 == 0.0 ? 0.0 : std::clamp(dot(sub(p, a), ab) / length2, 0.0, 1.0);
  return std::hypot(p.x - (a.x + ab.x * t), p.y - (a.y + ab.y * t));
}

bool segments_touch(Point a, Point b, Point c, Point d, double eps) noexcept {
  const double d1 = cross(sub(b, a), sub(c, a)), d2 = cross(sub(b, a), sub(d, a));
  const double d3 = cross(sub(d, c), sub(a, c)), d4 = cross(sub(d, c), sub(b, c));
  if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return true;
  return point_segment_distance(a, c, d) <= eps || point_segment_distance(b, c, d) <= eps ||
      point_segment_distance(c, a, b) <= eps || point_segment_distance(d, a, b) <= eps;
}

// Flattens one contour in curve-local space. Handles are relative vectors; the
// tolerance scales with the contour so tiny and huge artwork split alike.
Polyline flatten(const PathContourIntent& contour) {
  Polyline line;
  const auto& anchors = contour.anchors;
  if (anchors.empty()) return line;
  Bounds hull;
  for (const auto& anchor : anchors) {
    hull.add(anchor.position);
    if (anchor.incoming) hull.add(add(anchor.position, *anchor.incoming));
    if (anchor.outgoing) hull.add(add(anchor.position, *anchor.outgoing));
  }
  const double tolerance = std::max(std::hypot(hull.max_x - hull.min_x, hull.max_y - hull.min_y) * 1e-3, 1e-9);
  line.points.push_back(anchors.front().position);
  const std::size_t segments = contour.closed ? anchors.size() : anchors.size() - 1;
  for (std::size_t i = 0; i < segments; ++i) {
    const auto& from = anchors[i];
    const auto& to = anchors[(i + 1) % anchors.size()];
    const Point p0 = from.position, p3 = to.position;
    const Point p1 = add(p0, from.outgoing.value_or(Point{}));
    const Point p2 = add(p3, to.incoming.value_or(Point{}));
    const double deviation = std::max(point_line_distance(p1, p0, p3), point_line_distance(p2, p0, p3));
    const int steps = deviation <= tolerance ? 1 : std::clamp(static_cast<int>(std::ceil(std::sqrt(deviation / tolerance))), 2, 64);
    for (int step = 1; step <= steps; ++step) {
      const double t = static_cast<double>(step) / steps, u = 1.0 - t;
      const double b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
      line.points.push_back({b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
                             b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y});
    }
  }
  if (contour.closed && line.points.size() > 1) line.points.pop_back();  // The last point repeats the first.
  line.closed = contour.closed && line.points.size() > 2;
  for (std::size_t i = 0; i < line.points.size(); ++i) {
    line.bounds.add(line.points[i]);
    line.area += cross(line.points[i], line.points[(i + 1) % line.points.size()]) * 0.5;
  }
  return line;
}

bool polylines_touch(const Polyline& a, const Polyline& b, double eps) {
  if (a.points.size() == 1 || b.points.size() == 1) {
    const auto& point = a.points.size() == 1 ? a : b;
    const auto& other = a.points.size() == 1 ? b : a;
    if (other.points.size() == 1) return std::hypot(point.points[0].x - other.points[0].x, point.points[0].y - other.points[0].y) <= eps;
    for (std::size_t i = 0; i < other.segment_count(); ++i) {
      const auto [p, q] = other.segment(i);
      if (point_segment_distance(point.points[0], p, q) <= eps) return true;
    }
    return false;
  }
  // Only segments inside the other contour's bounds can touch it.
  const auto nearby = [eps](const Polyline& line, const Bounds& bounds) {
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < line.segment_count(); ++i) {
      const auto [p, q] = line.segment(i);
      Bounds segment; segment.add(p); segment.add(q);
      if (segment.overlaps(bounds, eps)) result.push_back(i);
    }
    return result;
  };
  const auto near_a = nearby(a, b.bounds), near_b = nearby(b, a.bounds);
  for (const auto i : near_a) {
    const auto [p, q] = a.segment(i);
    Bounds first; first.add(p); first.add(q);
    for (const auto j : near_b) {
      const auto [r, s] = b.segment(j);
      Bounds second; second.add(r); second.add(s);
      if (first.overlaps(second, eps) && segments_touch(p, q, r, s, eps)) return true;
    }
  }
  return false;
}

// Nonzero winding of a closed polyline around `p`.
int winding(const Polyline& line, Point p) noexcept {
  int result{};
  for (std::size_t i = 0; i < line.points.size(); ++i) {
    const auto [a, b] = line.segment(i);
    if (a.y <= p.y) {
      if (b.y > p.y && cross(sub(b, a), sub(p, a)) > 0) ++result;
    } else if (b.y <= p.y && cross(sub(b, a), sub(p, a)) < 0) {
      --result;
    }
  }
  return result;
}

struct DisjointSets final {
  std::vector<std::size_t> parent;
  explicit DisjointSets(std::size_t count) : parent(count) { std::iota(parent.begin(), parent.end(), 0); }
  std::size_t find(std::size_t i) noexcept {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  }
  void join(std::size_t a, std::size_t b) noexcept {
    a = find(a); b = find(b);
    if (a != b) parent[std::max(a, b)] = std::min(a, b);
  }
};

// Groups contours into visually connected islands: contours that cross or
// touch, plus every contour lying in a filled region of its innermost
// enclosing contour (holes, and overlaps under nonzero winding). An island
// inside a hole stays separate. Islands are ordered by their first contour.
std::vector<std::vector<std::size_t>> path_contour_islands(const PathIntent& path) {
  const auto count = path.contours.size();
  std::vector<Polyline> lines;
  lines.reserve(count);
  Bounds all;
  for (const auto& contour : path.contours) {
    lines.push_back(flatten(contour));
    if (!lines.back().points.empty()) { all.add({lines.back().bounds.min_x, lines.back().bounds.min_y}); all.add({lines.back().bounds.max_x, lines.back().bounds.max_y}); }
  }
  const double eps = std::isfinite(all.min_x) ? std::max(std::hypot(all.max_x - all.min_x, all.max_y - all.min_y) * 1e-7, 1e-9) : 1e-9;
  std::vector<std::size_t> order;
  for (std::size_t i = 0; i < count; ++i) if (!lines[i].points.empty()) order.push_back(i);
  std::ranges::sort(order, {}, [&](std::size_t i) { return lines[i].bounds.min_x; });

  DisjointSets sets(count);
  for (std::size_t k = 0; k < order.size(); ++k)
    for (std::size_t m = k + 1; m < order.size() && lines[order[m]].bounds.min_x <= lines[order[k]].bounds.max_x + eps; ++m) {
      const auto i = order[k], j = order[m];
      if (sets.find(i) != sets.find(j) && lines[i].bounds.overlaps(lines[j].bounds, eps) && polylines_touch(lines[i], lines[j], eps))
        sets.join(i, j);
    }
  // A contour joins its innermost container when the region around it is filled.
  std::vector<std::pair<std::size_t, std::size_t>> joins;
  for (const auto i : order) {
    const Point sample = lines[i].points.front();
    int total{}, crossings{};
    std::optional<std::size_t> innermost;
    for (const auto j : order) {
      if (lines[j].bounds.min_x > lines[i].bounds.min_x + eps) break;
      if (j == i || !lines[j].closed || sets.find(i) == sets.find(j) || !lines[j].bounds.contains(lines[i].bounds, eps)) continue;
      const int w = winding(lines[j], sample);
      if (w == 0) continue;
      total += w; crossings += std::abs(w);
      if (!innermost || std::abs(lines[j].area) < std::abs(lines[*innermost].area)) innermost = j;
    }
    if (innermost && (path.even_odd ? crossings % 2 == 1 : total != 0)) joins.emplace_back(i, *innermost);
  }
  for (const auto& [i, j] : joins) sets.join(i, j);

  std::vector<std::vector<std::size_t>> islands;
  std::unordered_map<std::size_t, std::size_t> island_of_root;
  for (std::size_t i = 0; i < count; ++i) {
    if (lines[i].points.empty()) continue;
    const auto [found, inserted] = island_of_root.try_emplace(sets.find(i), islands.size());
    if (inserted) islands.emplace_back();
    islands[found->second].push_back(i);
  }
  // Empty contours draw nothing; they stay with the first island.
  if (islands.empty()) return {};
  for (std::size_t i = 0; i < count; ++i) if (lines[i].points.empty()) islands.front().push_back(i);
  std::ranges::sort(islands.front());
  return islands;
}

}  // namespace

// Splits each selected curve into one curve per island. The first island keeps
// the source object; the others become full duplicates (appearance, effects,
// tags, children) that keep the source transform, so nothing moves on canvas.
// Contours keep their IDs, so point animation follows its anchors.
ActionResult PathCommands::split_selected_curves() {
  auto& session = editor_.session_;
  if (!session.document_open || session.transaction || session.text_edit)
    return failure("finish the active edit first");
  Document candidate = session.document;
  std::vector<Uuid> selection;
  std::size_t split{}, created{};
  for (const auto& id : session.selection.ordered) {
    selection.push_back(id);
    const auto* found = candidate.find_path(id);
    if (!found) continue;
    const auto islands = path_contour_islands(*found);
    if (islands.size() < 2) continue;
    if (candidate.effective_lock(id, LockScope::hierarchy) || candidate.effective_lock(id, LockScope::transform) ||
        candidate.effective_lock(id, LockScope::selection))
      return failure("a selected curve is locked");
    const PathIntent source = *found;
    const auto* board = candidate.owning_artboard(id);
    const auto parent = candidate.parent_of(id);
    const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
    if (!board || !siblings) return failure("the curve's place is unavailable");
    const HierarchyTarget target{board->id, parent,
        static_cast<std::size_t>(std::ranges::find(*siblings, id) - siblings->begin()) + 1};

    std::unordered_map<std::string, std::size_t> island_of_anchor;
    for (std::size_t k = 0; k < islands.size(); ++k)
      for (const auto contour : islands[k])
        for (const auto& anchor : source.contours[contour].anchors) island_of_anchor.emplace(anchor.id.text(), k);
    const auto track_island = [&](const AnimationTrack& track) -> std::optional<std::size_t> {
      if (!track.property.starts_with(kPathPointAnimationPrefix)) return std::nullopt;
      const auto anchor = std::string_view(track.property).substr(kPathPointAnimationPrefix.size(), 36);
      const auto island = island_of_anchor.find(std::string(anchor));
      return island == island_of_anchor.end() ? std::nullopt : std::optional{island->second};
    };
    // Point tracks of the other islands leave with their anchors.
    std::vector<std::vector<AnimationTrack>> moved(islands.size());
    std::erase_if(candidate.mutable_animation_tracks(), [&](AnimationTrack& track) {
      if (track.owner != id) return false;
      const auto island = track_island(track);
      if (!island || *island == 0) return false;
      moved[*island].push_back(std::move(track));
      return true;
    });
    const auto contours_of = [&](std::size_t island) {
      std::vector<PathContourIntent> contours;
      for (const auto contour : islands[island]) contours.push_back(source.contours[contour]);
      return contours;
    };
    auto first = source;
    first.contours = contours_of(0);
    if (!candidate.replace_path(id, std::move(first))) return failure("the curve could not be split");

    // Doubling keeps the copy count logarithmic for traced artwork with thousands of islands.
    std::vector<Uuid> pieces{id};
    while (pieces.size() < islands.size()) {
      const auto count = std::min(pieces.size(), islands.size() - pieces.size());
      const auto copies = candidate.hierarchy.duplicate_hierarchy({pieces.begin(), pieces.begin() + static_cast<std::ptrdiff_t>(count)}, target);
      if (copies.size() != count) return failure("the split curves could not be created");
      pieces.insert(pieces.end(), copies.begin(), copies.end());
    }
    for (std::size_t k = 1; k < islands.size(); ++k) {
      const auto& piece = pieces[k];
      std::erase_if(candidate.mutable_animation_tracks(), [&](const AnimationTrack& track) {
        return track.owner == piece && track.property.starts_with(kPathPointAnimationPrefix);
      });
      auto value = *candidate.find_path(piece);
      value.contours = contours_of(k);
      if (!candidate.replace_path(piece, std::move(value))) return failure("the split curves could not be created");
      // The duplicate's named tags were copied from the first piece's pruned list; give
      // each the source members on this island (contours keep their anchor IDs).
      if (!source.point_selection_tags.empty()) {
        auto tags = candidate.find_path(piece)->point_selection_tags;
        for (std::size_t t = 0; t < tags.size() && t < source.point_selection_tags.size(); ++t) {
          tags[t].members.clear();
          for (const auto& member : source.point_selection_tags[t].members) {
            const auto island = island_of_anchor.find(member.text());
            if (island != island_of_anchor.end() && island->second == k) tags[t].members.push_back(member);
          }
        }
        if (!candidate.replace_point_selection_tags(piece, std::move(tags)))
          return failure("the split curves could not be created");
      }
      for (auto& track : moved[k]) {
        track.owner = piece;
        candidate.mutable_animation_tracks().push_back(std::move(track));
      }
      selection.push_back(piece);
    }
    ++split;
    created += islands.size() - 1;
  }
  if (split == 0) return failure("select a curve with separate, unconnected parts");
  if (!candidate.finite()) return failure("the split curves would invalidate the document");

  editor_.motion.end_motion_audition();
  const auto before = editor_.snapshot();
  session.document = std::move(candidate);
  session.selection.ordered = std::move(selection);
  editor_.repair_selection();
  editor_.evaluate();
  editor_.push_history("Split by Connectivity", before);
  return {true, std::to_string(split) + " curve(s) split into " + std::to_string(split + created) + " curves"};
}

}  // namespace vecto::core
