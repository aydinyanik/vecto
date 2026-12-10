#pragma once
// The camera solve's error inspector data and residual overlay in the UI (TRACK-004 T4c; motion-tracking.md
// 11.5): the shown tracker's derived SolveErrors (curves), SolveResiduals (observed positions and heat; the
// snapshot alone) and the marks of observations disabled or edited since the solve, each built once per input
// identity and kept for at most the last two snapshots (switching trackers or undoing a solve keeps both; a closed
// document or a deleted tracker drops them). Sample edits re-read only the tracks of the record pages they wrote
// (the marks); the residuals, line vertices, heat and GPU copies are never rebuilt for them. The residual lines and
// heat of the displayed frame go through the same camera view as the point cloud; residual picking (a click
// selects the residual's track) and the canvas context menu's repair actions. Visibility is view state
// (TrackingCommands::show_residuals / show_residual_heat), never saved.
#include "vecto/core/camera_solve_errors.hpp"
#include "../../renderer/tracking_overlay.hpp"
#include <QtCore/QPointF>
#include <QtCore/QString>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QMenu;
namespace vecto::core { struct EditorServices; struct CanvasProjection; }
namespace vecto::renderer { class SolveResidualBuffer; }
namespace vecto::ui::windows {
struct TrackingCanvasMarkers;
// The tracker's accepted solve's errors (null: no solve).
[[nodiscard]] std::shared_ptr<const core::SolveErrors> tracking_solve_errors(core::EditorServices&, core::Uuid tracker);
// Its residuals and the observations disabled since the solve (null residuals: no solve).
struct TrackingSolveResiduals final {
  std::shared_ptr<const core::SolveResiduals> residuals;
  std::shared_ptr<const core::SolveResidualMarks> disabled, edited;
  bool refused{}; // the residual lines did not fit the shared RAM budget (none are drawn)
};
[[nodiscard]] TrackingSolveResiduals tracking_solve_residuals(core::EditorServices&, core::Uuid tracker);
// The displayed frame's residual overlay (none when hidden or without a solved camera there).
struct TrackingResidualFrame final {
  std::shared_ptr<const renderer::SolveResidualBuffer> buffer;
  renderer::SolveResidualView view;
};
[[nodiscard]] std::optional<TrackingResidualFrame> tracking_residual_overlay(core::EditorServices&, const TrackingCanvasMarkers&,
                                                                            const core::CanvasProjection&);
// The drawn residual nearest `view` (view px) within `radius` view px on the displayed frame: its track and
// the solved frame (source PTS).
struct TrackingResidualHit final { core::Uuid track; std::int64_t pts{}; };
[[nodiscard]] std::optional<TrackingResidualHit> pick_solve_residual(core::EditorServices&, const TrackingCanvasMarkers&, const core::CanvasProjection&,
                                                                    core::Point view, double radius);
// What the canvas context menu repairs (TRACK-004 T4c): the drawn residual under `view` (or else a landmark
// of the point cloud) of the shown tracker on the displayed solved frame, with the footage (artwork over it
// claims the click, as for the landmark menu).
struct TrackingRepairHit final { core::Uuid tracker, track, footage; std::int64_t pts{}; };
[[nodiscard]] std::optional<TrackingRepairHit> tracking_repair_at(core::EditorServices&, const core::CanvasProjection&, QPointF view);
// Adds the "Observation · <track>" submenu: Disable Observation, Disable Bad Run and Disable to Track End for the
// clicked track, with the other selected tracks when it is selected; the right-click keeps the selection. (Their
// keys, D / B / Shift+D, belong to the Solve Errors dialog; the canvas menu shows none.)
void add_tracking_repair_menu(QMenu&, core::EditorServices&, const TrackingRepairHit&, std::function<void()> changed,
                              std::function<void(QString)> failed);
// The tracks a repair action on a clicked track applies to: the selection when it holds the track, else the track.
[[nodiscard]] std::vector<core::Uuid> tracking_repair_tracks(core::EditorServices&, core::Uuid tracker, core::Uuid clicked);
// Drops cached data of a closed document or a deleted tracker (the canvas calls it on every overlay build).
void release_tracking_solve_caches(core::EditorServices&);
// Bytes the inspector caches hold now (errors, residuals, marks, residual buffers; memory bounds).
[[nodiscard]] std::size_t tracking_solve_cache_bytes();
// The distinct snapshots the inspector caches hold now (memory-bound checks).
[[nodiscard]] std::vector<const core::CameraSolve*> tracking_solve_cached_solves();
} // namespace vecto::ui::windows
