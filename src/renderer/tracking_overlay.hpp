#pragma once
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
namespace vecto::renderer {
// older: still valid, tracked before a later key (a subtle tint); excluded: the track's Enabled
// was off on this frame (a faint dashed box, never drawn like a loss).
enum class TrackingMarkerState : std::uint8_t { tracked, lost, older, disabled, excluded };
// A full marker: pattern and search boxes plus its center symbol (world space).
struct TrackingMarker final {
  core::Point center;
  std::array<core::Point, 4> pattern, search;
  core::Point attach; // attach point (world space)
  bool lost{}, older{}, disabled{}, excluded{};
  bool locked{}; // a selected locked marker shows a small lock glyph
  bool selected{}; // selected markers also show their search box
  bool handles{}; // edge handles on both boxes and the attach handle (editable selected marker)
  bool attached{}; // the attach point is offset from the center: drawn with a leader line
  bool badge{}; // a lost marker's loss badge (click: go to the loss)
  bool surface{}; // a surface's centre: no pattern/search boxes (`pattern` holds its corners for the badge and lock)
  friend bool operator==(const TrackingMarker&, const TrackingMarker&) = default;
};
// A surface track on the displayed frame (world space): its corner quad and edges, the tracking
// region outline (dashed), the exclusion (dashed, loss hue) and an optional interior grid. Selected
// editable surfaces show corner handles (squares) and region vertex handles (dots).
struct TrackingSurface final {
  std::array<core::Point, 4> corners{};
  std::vector<core::Point> region{}, exclusion{};
  TrackingMarkerState state{TrackingMarkerState::tracked};
  bool selected{}, handles{}, grid{};
  bool outline{}; // level of detail: the quad's edges only
  // Under a known lens (world space): curves[0] the plane's curved boundary, the rest its interior
  // grid lines; empty draws the straight quad and the projective grid.
  std::vector<std::vector<core::Point>> curves{};
  friend bool operator==(const TrackingSurface&, const TrackingSurface&) = default;
};
// Surface corner handles: squares of this half size (view px); region vertices: dots of this radius.
inline constexpr double kTrackingCornerHalf = 4, kTrackingRegionRadius = 3.5;
// Where a marker's loss badge sits: beyond the pattern box's top-right corner (device px offset).
inline constexpr double kTrackingBadgeOffset = 9, kTrackingBadgeRadius = 5.5;
// Box edge handles: squares of this half size (view px) at the edge midpoints, drawn and
// hittable only where the square lies at least kTrackingHandleMinOffset from the marker
// centre. Closer squares would crowd the crosshair and cover its drag area (small boxes at fit
// zoom): their edges are then resized by zooming in, and the centre stays draggable.
inline constexpr double kTrackingHandleHalf = 2.75, kTrackingHandleMinOffset = 12;
// A camera solve's packed point cloud (skia_solve_cloud_overlay.cpp): built once per accepted
// snapshot, uploaded once per GPU context, drawn through a frame's solved camera.
class PointCloudBuffer;
// The displayed frame's view of a point cloud (TRACK-003 T3a-2): the solved camera (world -> camera
// rotation, centre), the solve's lens (circular Brown k1/k2, `limit`: the ideal radius where its
// monotone branch ends), the source px -> physical device px homography (footage placement, plate
// warp and canvas view), the plate's corners in device px (the cloud is clipped to the plate), the
// level-of-detail prefix, the error bands' thresholds (source px: warning above `warning`, high above
// `high`) and the selected tracks' landmarks (cloud point indices, ringed). Colours come from the
// canvas palette at draw time.
struct PointCloudView final {
  std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
  std::array<float, 3> center{};
  float focal{1000}, cx{}, cy{}, k1{}, k2{}, limit{1e9f};
  // The rest of the solve's lens (TRACK-004; lens_model.hpp): its model (core::LensModelKind) and higher terms.
  float k3{}, p1{}, p2{};
  std::uint8_t model{};
  std::array<double, 9> homography{1, 0, 0, 0, 1, 0, 0, 0, 1};
  std::optional<std::array<core::Point, 4>> plate;
  std::size_t count{};
  float warning{.75f}, high{1};
  std::vector<std::uint32_t> selected;
  friend bool operator==(const PointCloudView&, const PointCloudView&) = default;
};
// A camera solve's residuals (TRACK-004 T4c; skia_solve_residual_overlay.hpp): built once per snapshot and
// tracked samples, drawn for the displayed frame through the same camera, lens and homography as the cloud.
class SolveResidualBuffer;
struct SolveResidualView final {
  PointCloudView camera;      // the displayed frame's camera, lens, homography, plate and error bands
  std::uint32_t frame{};      // its camera in the solve
  bool lines{}, heat{};       // residual lines on this frame; the residual heat over the plate
  float magnify{20};          // a residual line is this many times longer than the error it shows
  friend bool operator==(const SolveResidualView&, const SolveResidualView&) = default;
};
// Point tracking markers of the displayed frame. Dense sessions draw unselected tracks as
// batched dots (level of detail) from contiguous arrays; full boxes only where useful.
struct TrackingOverlay final {
  std::vector<core::Point> points; // world-space centers of dot markers
  std::vector<TrackingMarkerState> states; // one per point
  std::vector<core::Point> selected_points; // dots that are selected (many selected in a dense session): ringed
  std::vector<TrackingMarker> markers;
  std::vector<TrackingSurface> surfaces; // drawn under the markers
  std::vector<core::Point> picks; // Surface Track: the corners picked so far (world space)
  std::shared_ptr<const PointCloudBuffer> cloud; // the solve's landmarks (drawn under everything else)
  PointCloudView cloud_view;
  std::shared_ptr<const SolveResidualBuffer> residuals; // the solve's residuals and heat (under the cloud)
  SolveResidualView residual_view;
  [[nodiscard]] bool empty() const noexcept { return points.empty() && markers.empty() && surfaces.empty() && picks.empty() && !cloud && !residuals; }
  friend bool operator==(const TrackingOverlay&, const TrackingOverlay&) = default;
};
} // namespace vecto::renderer
