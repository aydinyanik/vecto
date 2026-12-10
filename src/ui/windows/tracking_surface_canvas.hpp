#pragma once
// Surface tracks on the canvas: their overlay (quad, region, exclusion, grid, handles) with the
// live edit preview, the Surface Track picks, and committing corner and region-vertex drags.
#include "tracking_canvas.hpp"
#include "vecto/core/tracking_surface.hpp"
#include "vecto/core/tracking_lens.hpp"

namespace vecto::renderer { struct TrackingSurface; }
namespace vecto::ui::windows {
// The surface's corners as shown with the preview applied (source px): a whole-surface drag
// translates them, a corner drag of this surface moves that corner; an edit that would leave the
// quad unusable keeps the shown corners (as on commit).
[[nodiscard]] core::SurfaceQuad previewed_surface(const core::TrackingMarkerView&, bool editable, const TrackingEditPreview&,
    core::Point source_size, const core::TrackingLens& lens = {});
// Its region in source px with a region-vertex drag of this surface applied (vertices mapped through
// the tracker's lens).
[[nodiscard]] std::vector<core::Point> previewed_region(const core::TrackingMarkerView&, const core::SurfaceQuad&, bool editable,
    const TrackingEditPreview&, const core::TrackingLens& lens = {});
// The overlay entry of a surface view (world space).
[[nodiscard]] renderer::TrackingSurface tracking_surface_overlay(core::EditorServices&, const TrackingCanvasMarkers&,
    const core::TrackingMarkerView&, bool selected, bool editable, bool outline, const TrackingEditPreview&);
// Surface Track picking: the corners picked so far, in world space (empty unless picking).
void append_tracking_surface_picks(core::EditorServices&, renderer::TrackingOverlay&);
// Commits a corner drag (a surface key) or a region-vertex drag (a region edit); one undo step.
core::ActionResult commit_tracking_surface_handle(core::EditorServices&, core::Uuid tracker, const TrackingEditPreview&);
} // namespace vecto::ui::windows
