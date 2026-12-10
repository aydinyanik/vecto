// The camera solve's point cloud on the canvas (TRACK-003 T3a-2; spec 11.3).
#include "tracking_point_cloud.hpp"
#include "tracking_canvas.hpp"
#include "../../renderer/skia_solve_cloud_overlay.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solve_point_cloud.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_surface.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace vecto::ui::windows {
namespace {
// The retained buffers of the last two snapshots shown (switching trackers or undoing a solve keeps
// both): built once per accepted snapshot, never per frame. The landmarks of tracks deleted since the
// solve are left out (review m12): which ids exist is re-checked only when the tracker's id index
// changes (records added or removed), and the buffer is rebuilt only when that changes the set.
std::shared_ptr<const renderer::PointCloudBuffer> buffer_for(const std::shared_ptr<const core::CameraSolve>& solve, const core::TrackRecords& points) {
  struct Cached final {
    std::weak_ptr<const core::CameraSolve> solve; std::weak_ptr<const void> ids; std::vector<bool> omitted;
    std::shared_ptr<const renderer::PointCloudBuffer> buffer;
  };
  const auto same = [](const auto& weak, const auto& other) { return !weak.owner_before(other) && !other.owner_before(weak); };
  thread_local std::array<Cached, 2> cache;
  const auto ids = points.id_index();
  for (auto& entry : cache)
    if (!entry.solve.expired() && entry.solve.lock() == solve && !entry.ids.expired() && same(entry.ids, ids)) return entry.buffer;
  std::vector<bool> omitted(solve->tracks.size(), false);
  for (std::size_t t = 0; t < solve->tracks.size(); ++t) omitted[t] = points.find(solve->tracks[t].track) == nullptr;
  for (auto& entry : cache)
    if (!entry.solve.expired() && entry.solve.lock() == solve && entry.omitted == omitted) { entry.ids = ids; return entry.buffer; }
  auto cloud = core::make_solve_point_cloud(solve, omitted);
  auto buffer = cloud ? std::make_shared<const renderer::PointCloudBuffer>(std::move(cloud)) : nullptr;
  cache[1] = std::move(cache[0]); cache[0] = {solve, ids, std::move(omitted), buffer};
  return buffer;
}
} // namespace

const core::SolvePointCloud& TrackingPointCloudFrame::cloud() const { return buffer->cloud(); }

const core::SolvedCamera* tracking_displayed_camera(core::EditorServices& editor, const TrackingCanvasMarkers& markers) {
  const auto& document = editor.session.displayed_document();
  const auto* tracker = document.motion_tracking.find(markers.tracker);
  if (!tracker || !tracker->solve || tracker->solve->cameras.empty()) return nullptr;
  const auto plate = core::displayed_source_plate(editor.frame.scene(), document.motion_tracking.footage(markers.tracker));
  return plate ? core::solved_camera_at(*tracker->solve, plate->frame.pts) : nullptr;
}

std::optional<renderer::PointCloudView> tracking_solve_view(const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection,
                                                            const core::CameraSolve& solve, const core::SolvedCamera& camera) {
  // Source px -> physical device px: the plate rectangle's corners through the footage placement,
  // its plate warp and the canvas view (projective; exact for the perspective plate warp).
  const double w = markers.source.x, h = markers.source.y;
  core::SurfaceQuad quad;
  const std::array<core::Point, 4> corners{core::Point{0, 0}, core::Point{w, 0}, core::Point{w, h}, core::Point{0, h}};
  for (std::size_t i = 0; i < 4; ++i) quad[i] = projection.world_to_physical(markers.to_world(corners[i]));
  const auto unit = core::surface_homography(quad);
  if (!unit || !(w > 0) || !(h > 0)) return std::nullopt;
  renderer::PointCloudView view;
  auto m = unit->coefficients;
  for (const std::size_t row : {0u, 1u, 2u}) { m[row * 3] /= w; m[row * 3 + 1] /= h; }
  if (m[6] * w / 2 + m[7] * h / 2 + m[8] < 0) for (auto& c : m) c = -c;  // positive w over the plate
  view.homography = m;
  view.plate = std::array<core::Point, 4>{quad[0], quad[1], quad[2], quad[3]};
  const auto r = core::solved_rotation_matrix(camera.rotation);
  for (std::size_t i = 0; i < 9; ++i) view.rotation[i] = float(r[i]);
  for (std::size_t i = 0; i < 3; ++i) view.center[i] = float(camera.center[i]);
  const auto& lens = solve.lens;
  view.focal = float(lens.focal); view.cx = float(lens.center.x); view.cy = float(lens.center.y);
  const bool distorted = core::tracking_lens_active(lens);
  view.k1 = distorted ? float(lens.k1) : 0.f; view.k2 = distorted ? float(lens.k2) : 0.f;
  view.k3 = distorted ? float(lens.k3) : 0.f; view.p1 = distorted ? float(lens.p1) : 0.f; view.p2 = distorted ? float(lens.p2) : 0.f;
  view.model = distorted ? std::uint8_t(lens.model) : 0;
  const double limit = distorted ? core::tracking_lens_ideal_limit(lens) : std::numeric_limits<double>::infinity();
  view.limit = std::isfinite(limit) ? float(limit * limit) : 1e30f;
  view.warning = float(core::camera_solve_warning_error(solve)); view.high = float(core::camera_solve_high_error(solve));
  return view;
}

std::optional<TrackingPointCloudFrame> tracking_point_cloud(core::EditorServices& editor, const TrackingCanvasMarkers& markers,
                                                            const core::CanvasProjection& projection) {
  if (!editor.tracking.show_point_cloud) return std::nullopt;
  const auto* camera = tracking_displayed_camera(editor, markers);
  if (!camera) return std::nullopt;
  const auto* tracker = editor.session.displayed_document().motion_tracking.find(markers.tracker);
  const auto& solve = *tracker->solve;
  auto buffer = buffer_for(tracker->solve, tracker->points);
  if (!buffer) return std::nullopt;
  auto view = tracking_solve_view(markers, projection, solve, *camera);
  if (!view) return std::nullopt;
  TrackingPointCloudFrame frame{std::move(buffer), std::move(*view)};
  const auto& m = frame.view.homography;
  const double w = markers.source.x, h = markers.source.y;
  // Level of detail by the device pixels one source pixel covers at the plate centre.
  const auto at = [&](core::Point p) { return core::ProjectiveTransform{m}.map(p); };
  const auto c0 = at({w / 2, h / 2}), c1 = at({w / 2 + 1, h / 2}), c2 = at({w / 2, h / 2 + 1});
  const double scale = c0 && c1 && c2 ? std::sqrt(std::hypot(c1->x - c0->x, c1->y - c0->y) * std::hypot(c2->x - c0->x, c2->y - c0->y)) : 1;
  const auto& cloud = frame.cloud();
  auto& view_ref = frame.view;
  view_ref.count = core::solve_point_cloud_lod(cloud.size(), w, h, scale);
  // The selected tracks' landmarks are ringed (whatever the level of detail draws).
  for (const auto id : editor.tracking.selected_tracks(markers.tracker))
    if (const auto* track = core::solved_track(solve, id)) {
      const auto record = std::size_t(track - solve.tracks.data());
      if (record < cloud.point_of_track.size() && cloud.point_of_track[record] >= 0) view_ref.selected.push_back(std::uint32_t(cloud.point_of_track[record]));
    }
  std::ranges::sort(view_ref.selected);
  return frame;
}

std::optional<core::Uuid> pick_point_cloud(core::EditorServices& editor, const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection,
                                           core::Point view_point, double radius) {
  const auto frame = tracking_point_cloud(editor, markers, projection);
  if (!frame) return std::nullopt;
  const auto& cloud = frame->cloud();
  const core::Point at{view_point.x * projection.device_scale, view_point.y * projection.device_scale};
  double best = radius * projection.device_scale; best *= best;
  std::optional<std::size_t> nearest;
  // The drawn landmarks on the plate only (the overlay clips the cloud to the plate).
  for (std::size_t i = 0; i < frame->view.count && i < cloud.size(); ++i)
    if (const auto source = renderer::point_cloud_source(cloud, i, frame->view);
        source && source->x >= 0 && source->y >= 0 && source->x < markers.source.x && source->y < markers.source.y)
      if (const auto p = renderer::point_cloud_device(cloud, i, frame->view)) {
        const double d = (p->x - at.x) * (p->x - at.x) + (p->y - at.y) * (p->y - at.y);
        if (d <= best) { best = d; nearest = i; }
      }
  if (!nearest) return std::nullopt;
  return cloud.solve->tracks[cloud.tracks[*nearest]].track;
}
} // namespace vecto::ui::windows
