#pragma once
// Hit testing of a selected marker's edit handles on the canvas: its loss badge, its attach
// point and the edges of its pattern and search boxes (view coordinates).
#include "tracking_canvas.hpp"
#include <optional>

namespace vecto::core { struct CanvasProjection; }
namespace vecto::ui::windows {
// corner / region: a selected editable surface's corner handle or region vertex (index in `box`).
enum class TrackingHandleKind : std::uint8_t { badge, attach, edge, corner, region };
struct TrackingHandleHit final {
  TrackingHandleKind kind{};
  core::Uuid track;
  int box{}, axis{}; // edge: box 0 pattern / 1 search, axis 0 x / 1 y; corner/region: the index
  double sign{1}; // edge: +1 right/bottom, -1 left/top (the half extent follows sign * motion)
  friend bool operator==(const TrackingHandleHit&, const TrackingHandleHit&) = default;
};
// The press order on a marker: `edges` false is the pass before the marker centre's own hit:
// badges of lost full markers, offset attach points of selected markers and the drawn edge
// handle squares of selected full markers (a drawn handle always wins over the crosshair).
// `edges` true is the pass after the centre: the rest of each box edge whose handle is drawn.
// Edges whose handle is not drawn (it would crowd the crosshair, renderer::kTrackingHandleMinOffset)
// are not hit at all. Nearest first within a few pixels; pattern before search.
// A selected surface smaller on screen than about three corner handles keeps its centre reachable:
// a press nearer its centre than to a corner or region vertex is left to the centre's own hit.
[[nodiscard]] std::optional<TrackingHandleHit> hit_tracking_handle(core::EditorServices&, const TrackingCanvasMarkers&,
    const core::CanvasProjection&, core::Point view, bool edges);
// The surface pressed by its body: inside its quad or within a few pixels of an edge (the smallest
// such quad first, so a surface inside another stays reachable). Index into the marker views.
[[nodiscard]] std::optional<std::size_t> hit_tracking_surface(const TrackingCanvasMarkers&, const core::CanvasProjection&, core::Point view);
} // namespace vecto::ui::windows
