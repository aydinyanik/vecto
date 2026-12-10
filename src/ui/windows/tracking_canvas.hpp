#pragma once
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/tracking_plate_warp.hpp"
#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
namespace vecto::core { struct EditorServices; class Document; struct SourceImageDomain; struct CanvasProjection; struct TrackingMarkerView; }
namespace vecto::renderer { struct TrackingOverlay; }
namespace vecto::ui::windows {
class ProductCanvas;
// Production placement path, shared by canvas input and its coordinate regression. `writes`: the
// frame's graph writes (a perspective-stabilized plate's warp is graph-written).
std::optional<core::Point> tracking_view_to_source(const core::Document&, core::Uuid footage,
    const core::SourceImageDomain&, const core::CanvasProjection&, core::Point view,
    std::span<const core::AnimationSample> writes = {});
// Production click dispatch reports exclusively through tracking status.
core::ActionResult place_tracking_point(core::EditorServices&, const core::CanvasProjection&, core::Point view);
// Decoded, oriented source pixels <-> centered local footage rectangle (shared with followers).
using core::tracking_source_to_local;
using core::tracking_local_to_source;
// Above this many markers, unselected tracks draw as dots (level of detail).
inline constexpr std::size_t kTrackingDenseMarkers = 48;
// In a dense session, at most this many unselected surfaces also draw their quad's edges.
inline constexpr std::size_t kTrackingDenseSurfaces = 64;
// The markers of the tracker whose markers the canvas shows (the selected tracker, or the
// tracker of the selected footage) on the displayed frame, with source -> world mapping (through a
// perspective-stabilized footage's plate warp, tracking_plate_warp.hpp, so the overlay and its
// handles sit on the displayed plate).
struct TrackingCanvasMarkers final {
  core::Uuid tracker;
  std::vector<core::TrackingMarkerView>* views{}; // reused storage
  core::AffineTransform world; // footage world matrix
  core::TrackingPlateWarp plate; // the footage's plate warp on the displayed frame
  core::Point source, object; // source pixel size, footage object size
  core::TrackingLens lens; // the tracker's known lens: a surface's interior (centre, grid, region) maps through it
  [[nodiscard]] core::Point to_world(core::Point source_pixels) const;
};
std::optional<TrackingCanvasMarkers> tracking_canvas_markers(core::EditorServices&, bool tracker_selected_only);
// Level of detail: which markers draw full boxes. Every marker of a small session; otherwise
// the selected ones while few are selected. Selected full markers also show their handles.
struct TrackingMarkerLod final {
  bool dense{}, selected_boxes{true};
  [[nodiscard]] bool full(bool selected) const noexcept { return !dense || (selected && selected_boxes); }
};
[[nodiscard]] TrackingMarkerLod tracking_marker_lod(core::EditorServices&, const TrackingCanvasMarkers&);
// An uncommitted marker edit the overlay previews (source px), applied to the selected markers.
struct TrackingEditPreview final {
  core::Point move; // marker drag (correction)
  core::Point attach; // attach point drag
  int box{-1}, axis{}; // edge drag: box 0 pattern / 1 search, axis 0 x / 1 y
  double extent{}; // the dragged half extent's change
  // A surface handle drag (that one surface): corner `corner` (a key) or region vertex `vertex`
  // (a region edit) moves by `handle` source px.
  core::Uuid track{};
  int corner{-1}, vertex{-1};
  core::Point handle{};
};
// Builds the batched overlay: full boxes for selected markers (and every marker of a small
// session), dots otherwise; the edit preview applies to the selected markers.
void build_tracking_overlay(core::EditorServices&, const TrackingCanvasMarkers&, const TrackingEditPreview&, renderer::TrackingOverlay&);
// Uniform screen-space buckets over marker view positions: constant-time click hits and
// box queries that visit only the covered cells.
class TrackingHitGrid final {
 public:
  void build(std::vector<core::Point> points, double cell = 24);
  [[nodiscard]] std::optional<std::size_t> nearest(core::Point, double radius) const;
  [[nodiscard]] std::vector<std::size_t> inside(core::Point a, core::Point b) const;
  [[nodiscard]] const std::vector<core::Point>& points() const noexcept { return points_; }
 private:
  [[nodiscard]] std::int64_t key(std::int64_t x, std::int64_t y) const noexcept { return x * 1000003 + y; }
  std::vector<core::Point> points_;
  std::vector<std::pair<std::int64_t, std::uint32_t>> cells_; // sorted (cell key, point)
  double cell_{24};
};
// The marker a press at `view` (view px) hits, as a left click picks it: the nearest marker centre within
// 7 px, else a surface by its quad (hit_tracking_surface). Index into the marker views.
[[nodiscard]] std::optional<std::size_t> hit_tracking_marker(const TrackingCanvasMarkers&, const core::CanvasProjection&, core::Point view);
// The marker whose ring (the drawn selection ring around its centre, kTrackingMarkerRingRadius view px) holds `view`:
// a right-click there opens the marker's menu; anywhere else, the plate's ordinary menu (dense markers at fit cover
// most of the plate within the 7 px pick radius).
inline constexpr double kTrackingMarkerRingRadius = 5;
[[nodiscard]] std::optional<std::size_t> hit_tracking_marker_ring(const TrackingCanvasMarkers&, const core::CanvasProjection&, core::Point view);
// Marker drag and box selection on the canvas. Installed as the canvas's event filter
// while the gesture lasts so it owns the moves and the release.
class TrackingCanvasGesture final : public QObject {
 public:
  enum class Mode { drag, box, resize, attach, corner, region };
  TrackingCanvasGesture(ProductCanvas&, Mode, core::Uuid tracker, QPointF start, bool additive);
  [[nodiscard]] Mode mode() const noexcept { return mode_; }
  [[nodiscard]] core::Uuid tracker() const noexcept { return tracker_; }
  [[nodiscard]] QPointF start() const noexcept { return start_; }
  [[nodiscard]] QPointF current() const noexcept { return current_; }
  [[nodiscard]] core::Point delta() const noexcept { return delta_; }
  [[nodiscard]] bool moved() const noexcept { return moved_; }
  [[nodiscard]] bool additive() const noexcept { return additive_; }
  void set_delta(core::Point value) noexcept { delta_ = value; }
  // Edge resize: which box edge the gesture drags (sign: +1 right/bottom, -1 left/top).
  void set_edge(int box, int axis, double sign) noexcept { box_ = box; axis_ = axis; sign_ = sign; }
  [[nodiscard]] TrackingEditPreview preview() const noexcept;
  // Surface handle drags: the surface and its corner (Mode::corner) or region vertex (Mode::region).
  void set_handle(core::Uuid track, int index) noexcept { handle_track_ = track; handle_ = index; }
  // The unselected marker or point-cloud landmark a box gesture started on: a click without moving selects its track.
  void set_clicked(core::Uuid id) noexcept { clicked_ = id; }
  [[nodiscard]] core::Uuid clicked() const noexcept { return clicked_; }
  bool eventFilter(QObject*, QEvent*) override;
 private:
  ProductCanvas& canvas_;
  Mode mode_;
  core::Uuid tracker_;
  QPointF start_, current_;
  bool additive_{}, moved_{};
  core::Point delta_{};
  core::Uuid clicked_;
  int box_{-1}, axis_{};
  double sign_{1};
  core::Uuid handle_track_;
  int handle_{-1};
};
}
