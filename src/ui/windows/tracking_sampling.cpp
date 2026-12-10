#include "tracking_sampling.hpp"

#include "product_canvas.hpp"
#include "tracking_canvas.hpp"
#include "../../renderer/tracking_overlay.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/node_graph_commands.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace vecto::ui::windows {
namespace {
// Pick radius around a marker, view pixels.
constexpr double kPickRadius = 9;

struct SampledTracker final {
  TrackingCanvasMarkers markers;
  std::vector<core::TrackingMarkerView> views;
};
// Every visible tracker shown on the displayed frame (the sampling tracker alone when set).
std::vector<SampledTracker>& sampled_trackers(core::EditorServices& editor) {
  thread_local std::vector<SampledTracker> trackers;
  trackers.clear();
  const auto& document = editor.session.displayed_document();
  const auto only = editor.tracking.sampling_tracker();
  for (const auto& tracker : document.motion_tracking.all()) {
    if (!only.empty() && tracker.owner != only) continue;
    const auto footage = document.motion_tracking.footage(tracker.owner);
    const auto* image = document.raster.find_image(footage);
    const auto world = document.world_matrix(footage);
    if (!image || !world || !tracker.source.width || !tracker.source.height) continue;
    auto& sampled = trackers.emplace_back();
    const auto inputs = editor.tracking.analysis_inputs(tracker.owner);
    core::displayed_tracking_markers(document, editor.frame.scene(), editor.tracking.progress(), tracker, sampled.views,
                                     editor.tracking.exclusion(tracker.owner).get(), &inputs);
    sampled.markers = {tracker.owner, nullptr, *world, core::tracking_plate_warp(document, footage, editor.node_graphs.graph_evaluation().writes),
                       {double(tracker.source.width), double(tracker.source.height)},
                       {image->width, image->height}, tracker.lens};
    if (sampled.views.empty()) trackers.pop_back();
  }
  for (auto& sampled : trackers) sampled.markers.views = &sampled.views;
  return trackers;
}
}  // namespace

void build_tracking_sampling_overlay(core::EditorServices& editor, renderer::TrackingOverlay& overlay) {
  overlay.points.clear(); overlay.states.clear(); overlay.markers.clear(); overlay.selected_points.clear();
  const auto& trackers = sampled_trackers(editor);
  std::size_t total{};
  for (const auto& sampled : trackers) total += sampled.views.size();
  const bool dense = total > kTrackingDenseMarkers;
  overlay.surfaces.clear();
  const bool surfaces_only = editor.tracking.surface_sampling();
  for (const auto& sampled : trackers)
    for (const auto& view : sampled.views) {
      if (surfaces_only && !view.surface) continue;
      // Surfaces show their quad (picked anywhere inside it), never only a centre marker.
      if (view.surface) {
        renderer::TrackingSurface quad;
        for (std::size_t i = 0; i < 4; ++i) quad.corners[i] = sampled.markers.to_world(view.corners[i]);
        quad.state = view.lost ? renderer::TrackingMarkerState::lost : view.excluded ? renderer::TrackingMarkerState::excluded
                     : view.disabled ? renderer::TrackingMarkerState::disabled : view.older ? renderer::TrackingMarkerState::older
                                     : renderer::TrackingMarkerState::tracked;
        quad.outline = dense; quad.grid = !dense && surfaces_only;
        overlay.surfaces.push_back(std::move(quad));
        if (surfaces_only) continue;
      }
      const auto state = view.lost ? renderer::TrackingMarkerState::lost : view.excluded ? renderer::TrackingMarkerState::excluded
                         : view.disabled ? renderer::TrackingMarkerState::disabled : view.older ? renderer::TrackingMarkerState::older
                                         : renderer::TrackingMarkerState::tracked;
      if (dense) {
        overlay.points.push_back(sampled.markers.to_world(view.position));
        overlay.states.push_back(state);
        continue;
      }
      renderer::TrackingMarker marker;
      const auto p = view.position;
      marker.center = sampled.markers.to_world(p);
      marker.lost = view.lost; marker.older = view.older; marker.disabled = view.disabled; marker.excluded = view.excluded;
      const auto box = [&](core::TrackingExtent r) {
        return std::array<core::Point, 4>{sampled.markers.to_world({p.x - r.x, p.y - r.y}), sampled.markers.to_world({p.x + r.x, p.y - r.y}),
                                          sampled.markers.to_world({p.x + r.x, p.y + r.y}), sampled.markers.to_world({p.x - r.x, p.y + r.y})};
      };
      marker.pattern = box(view.pattern); marker.search = box(view.search);
      marker.attach = sampled.markers.to_world({p.x + view.attach.x, p.y + view.attach.y});
      marker.attached = !view.excluded && (view.attach.x != 0 || view.attach.y != 0);
      overlay.markers.push_back(marker);
    }
}

std::optional<core::TrackRef> tracking_track_at_global(core::EditorServices& editor, const ProductCanvas& canvas, QPoint global) {
  const auto local = canvas.mapFromGlobal(global);
  if (!canvas.rect().contains(local)) return std::nullopt;
  std::optional<core::TrackRef> best;
  double nearest = kPickRadius * kPickRadius;
  const bool surfaces_only = editor.tracking.surface_sampling();
  // A click inside a surface's quad picks it (the smallest such quad: nested surfaces stay
  // pickable); a marker within the pick radius still wins.
  std::optional<core::TrackRef> inside;
  double smallest = std::numeric_limits<double>::infinity();
  for (const auto& sampled : sampled_trackers(editor))
    for (const auto& view : sampled.views) {
      if (!view.surface) continue;
      std::array<QPointF, 4> quad;
      for (std::size_t i = 0; i < 4; ++i) quad[i] = canvas.view_point_for_world(sampled.markers.to_world(view.corners[i]));
      double area{};
      int sign{};
      bool contained = true;
      for (std::size_t i = 0; i < 4; ++i) {
        const auto& a = quad[i]; const auto& b = quad[(i + 1) % 4];
        area += a.x() * b.y() - b.x() * a.y();
        const double cross = (b.x() - a.x()) * (local.y() - a.y()) - (b.y() - a.y()) * (local.x() - a.x());
        const int side = cross > 0 ? 1 : cross < 0 ? -1 : 0;
        if (side && sign && side != sign) contained = false;
        if (side) sign = side;
      }
      if (contained && std::abs(area) / 2 < smallest) {
        smallest = std::abs(area) / 2;
        inside = core::TrackRef{sampled.markers.tracker, view.id};
      }
    }
  if (surfaces_only) return inside;
  for (const auto& sampled : sampled_trackers(editor))
    for (const auto& view : sampled.views) {
      // The attach point is what a follower follows; the marker centre picks as well.
      for (const auto source : {view.position, core::Point{view.position.x + view.attach.x, view.position.y + view.attach.y}}) {
        const auto at = canvas.view_point_for_world(sampled.markers.to_world(source));
        const double dx = at.x() - local.x(), dy = at.y() - local.y(), distance = dx * dx + dy * dy;
        if (distance <= nearest) {
          nearest = distance;
          best = core::TrackRef{sampled.markers.tracker, view.id};
        }
      }
    }
  return best ? best : inside;
}
}  // namespace vecto::ui::windows
