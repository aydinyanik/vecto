#pragma once
// The camera solve's point cloud on the canvas (TRACK-003 T3a-2; motion-tracking.md 11.3): the shown
// tracker's accepted solve, its landmarks packed once per snapshot (core::make_solve_point_cloud and
// the renderer's retained PointCloudBuffer, cached by the snapshot's identity) and drawn through the
// solved camera of the displayed source frame over the plate (placement, plate warp and canvas view as
// one homography). Clicking a landmark selects its track; the selected tracks' landmarks are ringed.
// The cloud is a view aid: its visibility (TrackingCommands::show_point_cloud) is transient view state.
#include "vecto/core/document_value_types.hpp"
#include "../../renderer/tracking_overlay.hpp"
#include <memory>
#include <optional>

namespace vecto::core { struct EditorServices; struct CanvasProjection; struct SolvePointCloud; struct CameraSolve; struct SolvedCamera; }
namespace vecto::ui::windows {
struct TrackingCanvasMarkers;
struct TrackingPointCloudFrame final {
  std::shared_ptr<const renderer::PointCloudBuffer> buffer;
  renderer::PointCloudView view;
  [[nodiscard]] const core::SolvePointCloud& cloud() const;
};
// The shown tracker's solved camera on the displayed frame (null: no published solve, or no camera there).
[[nodiscard]] const core::SolvedCamera* tracking_displayed_camera(core::EditorServices&, const TrackingCanvasMarkers&);
// The view every solve overlay draws through on the displayed frame: the camera, the solve's lens, the
// plate's source -> physical device homography and corners, and the error bands (count/selected unset).
[[nodiscard]] std::optional<renderer::PointCloudView> tracking_solve_view(const TrackingCanvasMarkers&, const core::CanvasProjection&,
                                                                          const core::CameraSolve&, const core::SolvedCamera&);
// None when hidden, without a solve or landmarks, or when the displayed frame has no solved camera.
[[nodiscard]] std::optional<TrackingPointCloudFrame> tracking_point_cloud(core::EditorServices&, const TrackingCanvasMarkers&,
                                                                          const core::CanvasProjection&);
// The track of the drawn landmark nearest `view` (view px) within `radius` view px.
[[nodiscard]] std::optional<core::Uuid> pick_point_cloud(core::EditorServices&, const TrackingCanvasMarkers&, const core::CanvasProjection&,
                                                         core::Point view, double radius);
} // namespace vecto::ui::windows
