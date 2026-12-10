#pragma once
// Track target sampling on the canvas (docs/features/motion-tracking.md 4.5): while a Track
// constraint's target picker is armed (TrackingCommands::sampling), the canvas shows the markers
// of every visible tracker, whatever is selected, and a click picks the nearest one.
#include "vecto/core/motion_tracking.hpp"

#include <QtCore/QPoint>
#include <optional>

namespace vecto::core { struct EditorServices; }
namespace vecto::renderer { struct TrackingOverlay; }
namespace vecto::ui::windows {
class ProductCanvas;
// The markers of every visible tracker (or only of the sampling tracker) on the displayed frame:
// dots in a dense session, plain pattern boxes otherwise (no handles: nothing is edited here).
void build_tracking_sampling_overlay(core::EditorServices&, renderer::TrackingOverlay&);
// The track whose marker lies nearest `global` within a few pixels, among the sampled trackers.
[[nodiscard]] std::optional<core::TrackRef> tracking_track_at_global(core::EditorServices&, const ProductCanvas&, QPoint global);
}  // namespace vecto::ui::windows
