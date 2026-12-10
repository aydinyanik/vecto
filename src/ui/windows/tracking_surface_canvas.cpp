#include "tracking_surface_canvas.hpp"
#include "../../renderer/tracking_overlay.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_plate_warp.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include <algorithm>

namespace vecto::ui::windows {
core::SurfaceQuad previewed_surface(const core::TrackingMarkerView& view, bool editable, const TrackingEditPreview& preview,
    core::Point source, const core::TrackingLens& lens) {
  auto quad = view.corners;
  if (!editable) return quad;
  const auto& d = preview.move;
  if (d.x != 0 || d.y != 0) {
    const auto moved = core::translated_surface(quad, d);
    if (core::surface_quad_usable(moved, source.x, source.y, lens)) quad = moved;
  }
  if (preview.track == view.id && preview.corner >= 0 && preview.corner < 4) {
    auto moved = quad;
    auto& corner = moved[std::size_t(preview.corner)];
    corner = {corner.x + preview.handle.x, corner.y + preview.handle.y};
    if (core::surface_quad_usable(moved, source.x, source.y, lens)) quad = moved;
  }
  return quad;
}
std::vector<core::Point> previewed_region(const core::TrackingMarkerView& view, const core::SurfaceQuad& quad, bool editable,
    const TrackingEditPreview& preview, const core::TrackingLens& lens) {
  auto region = core::surface_polygon_source(quad, view.surface->region, lens, 1);
  if (editable && preview.track == view.id && preview.vertex >= 0 && std::size_t(preview.vertex) < region.size()) {
    auto& vertex = region[std::size_t(preview.vertex)];
    vertex = {vertex.x + preview.handle.x, vertex.y + preview.handle.y};
  }
  return region;
}
renderer::TrackingSurface tracking_surface_overlay(core::EditorServices& editor, const TrackingCanvasMarkers& markers,
    const core::TrackingMarkerView& view, bool selected, bool editable, bool outline, const TrackingEditPreview& preview) {
  renderer::TrackingSurface surface;
  const auto quad = previewed_surface(view, editable, preview, markers.source, markers.lens);
  for (std::size_t i = 0; i < 4; ++i) surface.corners[i] = markers.to_world(quad[i]);
  // A known lens bends the plane in raw pixels: its edges and grid are curves (the same mapping
  // consumers and the pinned render use).
  if (core::tracking_lens_active(markers.lens)) {
    auto& boundary = surface.curves.emplace_back();
    for (const auto& p : core::surface_polygon_source(quad, {{0, 0}, {1, 0}, {1, 1}, {0, 1}}, markers.lens, 16)) boundary.push_back(markers.to_world(p));
    for (const auto& line : core::surface_grid_curves(quad, 4, markers.lens)) {
      auto& curve = surface.curves.emplace_back();
      for (const auto& p : line) curve.push_back(markers.to_world(p));
    }
  }
  surface.state = view.lost ? renderer::TrackingMarkerState::lost : view.excluded ? renderer::TrackingMarkerState::excluded :
      view.disabled ? renderer::TrackingMarkerState::disabled : view.older ? renderer::TrackingMarkerState::older :
      renderer::TrackingMarkerState::tracked;
  surface.selected = selected; surface.outline = outline;
  if (outline) return surface;
  surface.handles = editable; surface.grid = editor.tracking.surface_grid;
  // The region and exclusion show for the selected surfaces (their editable job settings).
  if (selected) {
    for (const auto& p : previewed_region(view, quad, editable, preview, markers.lens)) surface.region.push_back(markers.to_world(p));
    for (const auto& p : core::surface_polygon_source(quad, view.surface->exclusion, markers.lens, 1)) surface.exclusion.push_back(markers.to_world(p));
  }
  return surface;
}
void append_tracking_surface_picks(core::EditorServices& editor, renderer::TrackingOverlay& overlay) {
  overlay.picks.clear();
  if (!editor.tracking.surface_armed() || editor.tracking.surface_picks().empty()) return;
  const auto& document = editor.session.displayed_document();
  const auto* tracker = document.motion_tracking.find(editor.tracking.armed_tracker());
  const auto footage = editor.tracking.armed_footage();
  const auto* image = footage ? document.raster.find_image(*footage) : nullptr;
  const auto world = footage ? document.world_matrix(*footage) : std::nullopt;
  const auto plate = footage ? core::displayed_source_plate(editor.frame.scene(), *footage) : std::nullopt;
  // Picks of another frame are stale (the next poll clears them): nothing to draw.
  if (!tracker || !image || !world || !plate || !(plate->frame == editor.tracking.surface_picks_frame())) return;
  const core::Point source{double(plate->domain.width), double(plate->domain.height)}, object{image->width, image->height};
  const auto warp = core::tracking_plate_warp(document, *footage, editor.node_graphs.graph_evaluation().writes);
  for (const auto& p : editor.tracking.surface_picks()) {
    const auto local = core::tracking_source_to_local(p, source, object);
    overlay.picks.push_back(core::transform_point(*world, warp.to_displayed(local).value_or(local)));
  }
}
core::ActionResult commit_tracking_surface_handle(core::EditorServices& editor, core::Uuid tracker, const TrackingEditPreview& preview) {
  const auto markers = tracking_canvas_markers(editor, true);
  if (!markers || markers->tracker != tracker) return {false, "Select the Motion Tracker"};
  const auto view = std::ranges::find(*markers->views, preview.track, &core::TrackingMarkerView::id);
  if (view == markers->views->end() || !view->surface) return {false, "The surface is not shown on this frame"};
  if (preview.corner >= 0) {
    const auto quad = previewed_surface(*view, true, preview, markers->source, markers->lens);
    if (quad == view->corners) return {false, "Keep the surface corners convex and near the footage"};
    return editor.tracking.key_surfaces(tracker, {{view->id, quad}});
  }
  if (preview.vertex < 0) return {true, {}};
  // Only the dragged vertex changes; the others keep their exact UV.
  const auto region = previewed_region(*view, view->corners, true, preview, markers->lens);
  auto uv = view->surface->region;
  const auto mapped = std::size_t(preview.vertex) < region.size() ?
      core::surface_uv(view->corners, region[std::size_t(preview.vertex)], markers->lens) : std::nullopt;
  if (!mapped || uv.size() != region.size()) return {false, "That region vertex cannot be placed on the surface"};
  uv[std::size_t(preview.vertex)] = *mapped;
  return editor.tracking.edit_surfaces(tracker, {{view->id, std::move(uv), std::nullopt, std::nullopt}}, "Edit Tracking Region");
}
} // namespace vecto::ui::windows
