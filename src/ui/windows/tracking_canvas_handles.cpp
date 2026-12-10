#include "tracking_canvas_handles.hpp"
#include "../../renderer/tracking_overlay.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
namespace {
constexpr double kHandleReach = 5; // view px
constexpr double kHandleSlop = 2; // view px around a drawn handle square
constexpr double kCentreReach = 7; // view px: a marker centre's own click reach (tracking_press)
double segment_distance(core::Point p, core::Point a, core::Point b) {
  const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
  const double t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0., 1.) : 0.;
  return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}
} // namespace
std::optional<TrackingHandleHit> hit_tracking_handle(core::EditorServices& editor, const TrackingCanvasMarkers& markers,
    const core::CanvasProjection& projection, core::Point view, bool edges) {
  const auto lod = tracking_marker_lod(editor, markers);
  const auto to_view = [&](core::Point source) { return projection.world_to_view(markers.to_world(source)); };
  std::optional<TrackingHandleHit> best;
  double nearest = kHandleReach;
  const auto consider = [&](double distance, TrackingHandleHit hit) {
    if (distance <= nearest) { nearest = distance; best = hit; }
  };
  for (const auto& marker : *markers.views) {
    const bool selected = editor.tracking.track_selected(markers.tracker, marker.id);
    if (!lod.full(selected)) continue;
    const auto& p = marker.position;
    if (marker.lost) {
      const auto corner = to_view(marker.surface ? marker.corners[1] : core::Point{p.x + marker.pattern.x, p.y - marker.pattern.y});
      const core::Point badge{corner.x + renderer::kTrackingBadgeOffset, corner.y - renderer::kTrackingBadgeOffset};
      consider(std::max(0., std::hypot(view.x - badge.x, view.y - badge.y) - renderer::kTrackingBadgeRadius), {TrackingHandleKind::badge, marker.id});
    }
    if (!selected || marker.excluded) continue; // excluded markers draw no handles
    if (marker.attach.x != 0 || marker.attach.y != 0) {
      const auto attach = to_view({p.x + marker.attach.x, p.y + marker.attach.y});
      consider(std::hypot(view.x - attach.x, view.y - attach.y), {TrackingHandleKind::attach, marker.id});
    }
    if (marker.surface) {
      // A surface has no boxes: its corner squares and region vertex dots (drawn handles win over
      // the centre crosshair). A locked surface shows no handles.
      if (edges || marker.locked) continue;
      std::array<core::Point, 4> quad{};
      double edge = std::numeric_limits<double>::infinity();
      for (std::size_t c = 0; c < 4; ++c) quad[c] = to_view(marker.corners[c]);
      for (std::size_t c = 0; c < 4; ++c) edge = std::min(edge, std::hypot(quad[(c + 1) % 4].x - quad[c].x, quad[(c + 1) % 4].y - quad[c].y));
      // A small quad: the centre wins a press nearer to it than to the handle.
      const auto centre = to_view(p);
      const double to_centre = std::hypot(view.x - centre.x, view.y - centre.y);
      const bool small = edge < 3 * 2 * renderer::kTrackingCornerHalf;
      const auto centre_wins = [&](double handle) { return small && to_centre <= kCentreReach && to_centre < handle; };
      for (int c = 0; c < 4; ++c) {
        const auto& at = quad[std::size_t(c)];
        const auto d = std::max(std::abs(view.x - at.x), std::abs(view.y - at.y));
        if (d <= renderer::kTrackingCornerHalf + kHandleSlop && !centre_wins(std::hypot(view.x - at.x, view.y - at.y)))
          consider(d, {TrackingHandleKind::corner, marker.id, c});
      }
      const auto region = core::surface_polygon_source(marker.corners, marker.surface->region, markers.lens, 1);
      for (std::size_t v = 0; v < region.size(); ++v) {
        const auto at = to_view(region[v]);
        const auto d = std::hypot(view.x - at.x, view.y - at.y);
        if (d <= renderer::kTrackingRegionRadius + kHandleSlop && !centre_wins(d)) consider(d + 1e-3, {TrackingHandleKind::region, marker.id, int(v)});
      }
      continue;
    }
    const auto centre = to_view(p);
    for (int box = 0; box < 2; ++box) {
      const auto r = box ? marker.search : marker.pattern;
      const std::array corners{to_view({p.x - r.x, p.y - r.y}), to_view({p.x + r.x, p.y - r.y}), to_view({p.x + r.x, p.y + r.y}),
          to_view({p.x - r.x, p.y + r.y})};
      // Edges in corner order: top, right, bottom, left.
      constexpr std::array<std::pair<int, double>, 4> sides{{{1, -1.}, {0, 1.}, {1, 1.}, {0, -1.}}};
      for (std::size_t i = 0; i < 4; ++i) {
        const auto& a = corners[i]; const auto& b = corners[(i + 1) % 4];
        const core::Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
        if (std::hypot(middle.x - centre.x, middle.y - centre.y) < renderer::kTrackingHandleMinOffset) continue; // not drawn
        const TrackingHandleHit hit{TrackingHandleKind::edge, marker.id, box, sides[i].first, sides[i].second};
        if (edges) consider(segment_distance(view, a, b) + box * 1e-3, hit);
        else if (std::max(std::abs(view.x - middle.x), std::abs(view.y - middle.y)) <= renderer::kTrackingHandleHalf + kHandleSlop)
          consider(std::max(std::abs(view.x - middle.x), std::abs(view.y - middle.y)) + box * 1e-3, hit);
      }
    }
  }
  return best;
}
std::optional<std::size_t> hit_tracking_surface(const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection, core::Point view) {
  std::optional<std::size_t> best;
  double smallest = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < markers.views->size(); ++i) {
    const auto& marker = (*markers.views)[i];
    if (!marker.surface) continue;
    std::array<core::Point, 4> q{};
    for (std::size_t c = 0; c < 4; ++c) q[c] = projection.world_to_view(markers.to_world(marker.corners[c]));
    // Inside a convex quad: the same side of every edge; or near an edge.
    double area{}, near = std::numeric_limits<double>::infinity();
    int positive{}, negative{};
    for (std::size_t c = 0; c < 4; ++c) {
      const auto& a = q[c]; const auto& b = q[(c + 1) % 4];
      const double cross = (b.x - a.x) * (view.y - a.y) - (b.y - a.y) * (view.x - a.x);
      positive += cross > 0; negative += cross < 0;
      area += a.x * b.y - b.x * a.y;
      near = std::min(near, segment_distance(view, a, b));
    }
    if (!(positive == 0 || negative == 0) && near > kHandleReach) continue;
    if (std::abs(area) < smallest) { smallest = std::abs(area); best = i; }
  }
  return best;
}
} // namespace vecto::ui::windows
