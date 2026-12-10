// Camera gizmos of the 3-D view (camera_gizmo_overlay.hpp).
#include "camera_gizmo_overlay.hpp"

#include "canvas_label_cache.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/length_unit.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spatial_viewport.hpp"

#include <QtCore/QSet>

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {
using core::SpatialPoint;
using Segment = std::array<SpatialPoint, 2>;

SpatialPoint mix(SpatialPoint a, SpatialPoint b, double t) noexcept {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

// The body in units of the gizmo's scale, in the camera's own space: Y down, +Z forward, the lens
// (the projection centre) at the origin. `half` is the frame's half size normalised to its longer
// side, so the hood's mouth has the frame's shape.
std::vector<Segment> body_segments(double half_x, double half_y) {
  std::vector<Segment> lines;
  const auto box = [&](std::array<double, 2> back, std::array<double, 2> front, double z0, double z1) {
    const std::array<SpatialPoint, 4> rear{{{-back[0], -back[1], z0}, {back[0], -back[1], z0},
                                            {back[0], back[1], z0}, {-back[0], back[1], z0}}};
    const std::array<SpatialPoint, 4> fore{{{-front[0], -front[1], z1}, {front[0], -front[1], z1},
                                            {front[0], front[1], z1}, {-front[0], front[1], z1}}};
    for (std::size_t i = 0; i < 4; ++i) {
      const auto next = (i + 1) % 4;
      lines.push_back({rear[i], rear[next]});
      lines.push_back({fore[i], fore[next]});
      lines.push_back({rear[i], fore[i]});
    }
  };
  // The body: a box set back from the lens.
  box({1.0, 0.72}, {1.0, 0.72}, -3.4, -1.1);
  // The lens hood: narrow where it meets the body, opening forward to the frame's proportions.
  box({0.42, 0.36}, {0.95 * half_x, 0.95 * half_y}, -1.1, 0.0);
  // The carry handle on top (-Y is up): two low arches joined across, which says which way is up
  // without a marker that competes with the frame.
  for (const double x : {-0.32, 0.32}) {
    const SpatialPoint a{x, -0.72, -2.85}, b{x, -1.12, -2.6}, c{x, -1.12, -1.75}, d{x, -0.72, -1.5};
    lines.push_back({a, b});
    lines.push_back({b, c});
    lines.push_back({c, d});
  }
  lines.push_back(Segment{SpatialPoint{-0.32, -1.12, -2.6}, SpatialPoint{0.32, -1.12, -2.6}});
  lines.push_back(Segment{SpatialPoint{-0.32, -1.12, -1.75}, SpatialPoint{0.32, -1.12, -1.75}});
  return lines;
}

// "Focus 2.5 m" / "Focus 45 cm": the focus distance as the camera's inspector sets it (centimetres).
QString focus_text(double centimeters) {
  if (centimeters >= 100) return QStringLiteral("Focus %1 m").arg(centimeters / 100, 0, 'g', 3);
  return QStringLiteral("Focus %1 cm").arg(centimeters, 0, 'g', 3);
}

// Shortest distance from `p` to the segment a-b.
double segment_distance(core::Point p, core::Point a, core::Point b) noexcept {
  const double dx = b.x - a.x, dy = b.y - a.y;
  const double length = dx * dx + dy * dy;
  const double t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0, 1.0) : 0.0;
  return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}
} // namespace

renderer::CameraGizmoOverlay camera_gizmo(const core::CameraView& camera, const core::CameraView& view,
                                          const core::AffineTransform& board_to_world) {
  renderer::CameraGizmoOverlay result;
  const auto to_world = core::inverse(camera.world_to_view);
  const auto [orthographic, fx, fy, cx, cy] = core::camera_intrinsics(camera);
  if (!to_world || !(camera.width > 0) || !(camera.height > 0) || !(fx > 0) || !(fy > 0)) return result;

  // The frame: at the depth where one board pixel images one pixel (perspective), or half again the
  // frame's height away (orthographic, whose frame keeps its size at every depth).
  const double depth = orthographic ? 1.5 * camera.height / fy : fx;
  const auto at = [&](double u, double v, double z) -> SpatialPoint {
    if (orthographic) return {(u - cx) / fx, (v - cy) / fy, z};
    return {(u - cx) * z / fx, (v - cy) * z / fy, z};
  };
  const auto rectangle = [&](double z) {
    return std::array<SpatialPoint, 4>{at(0, 0, z), at(camera.width, 0, z), at(camera.width, camera.height, z),
                                       at(0, camera.height, z)};
  };
  const auto frame = rectangle(depth);
  const double frame_width = std::abs(frame[1].x - frame[0].x);
  const double frame_height = std::abs(frame[3].y - frame[0].y);
  const double longer = std::max(frame_width, frame_height);
  if (!(longer > 0) || !std::isfinite(longer)) return result;
  // The body is a fixed share of the frame, so the two keep their proportions at every scene scale.
  const double scale = 0.055 * longer;

  // Clipped to the view's depth range, then drawn where the view draws a 3-D point.
  const double near = view.clip_depth ? std::max(view.near_depth(), 0.5) * (1 + 1e-9) + 1e-9 : -1e300;
  const double far = view.clip_depth ? view.far_depth() * (1 - 1e-9) : 1e300;
  const auto project = [&](SpatialPoint local_a, SpatialPoint local_b) -> std::optional<std::array<core::Point, 2>> {
    auto a = to_world->map(local_a);
    auto b = to_world->map(local_b);
    const double za = view.world_to_view.map(a).z;
    const double zb = view.world_to_view.map(b).z;
    if ((za < near && zb < near) || (za > far && zb > far)) return {};
    // Where the segment crosses depth `limit` (only asked when it does, so za != zb).
    const auto start = a;
    const auto end = b;
    const auto cut = [&](double limit) { return mix(start, end, (limit - za) / (zb - za)); };
    if (za < near) a = cut(near);
    else if (za > far) a = cut(far);
    if (zb < near) b = cut(near);
    else if (zb > far) b = cut(far);
    const auto pa = core::project_spatial_view_point(view, a);
    const auto pb = core::project_spatial_view_point(view, b);
    if (!pa || !pb) return {};
    return std::array{core::transform_point(board_to_world, *pa), core::transform_point(board_to_world, *pb)};
  };
  const auto add = [&](std::vector<std::array<core::Point, 2>>& lines, SpatialPoint a, SpatialPoint b) {
    if (const auto drawn = project(a, b)) lines.push_back(*drawn);
  };

  for (const auto& line : body_segments(frame_width / longer, frame_height / longer))
    add(result.body, {line[0].x * scale, line[0].y * scale, line[0].z * scale},
        {line[1].x * scale, line[1].y * scale, line[1].z * scale});
  for (std::size_t i = 0; i < 4; ++i) {
    const auto lens = orthographic ? SpatialPoint{frame[i].x, frame[i].y, 0} : SpatialPoint{};
    add(result.frustum, lens, frame[i]);
    add(result.frustum, frame[i], frame[(i + 1) % 4]);
  }

  // The focus plane, at the focus distance in front of the lens; beyond the frame the frustum's
  // edges continue to it, dashed like the plane.
  result.focus_distance = camera.lens.focus_distance;
  const double focus = core::length_to_pixels(camera.lens.focus_distance, core::LengthUnit::centimeters);
  if (focus > 0 && std::isfinite(focus)) {
    const auto plane = rectangle(focus);
    for (std::size_t i = 0; i < 4; ++i) {
      add(result.focus, plane[i], plane[(i + 1) % 4]);
      if (focus > depth) add(result.focus, frame[i], plane[i]);
    }
    // The label sits on the middle of the plane's top edge, which stays in view longer than a corner.
    const auto top = at(camera.width / 2, 0, focus);
    if (const auto drawn = project(top, top)) result.focus_anchor = (*drawn)[0];
    // The crosshair at the plane's centre, a small share of the plane on each side.
    const auto centre = at(camera.width / 2, camera.height / 2, focus);
    const double reach = 0.07 * std::max(std::abs(plane[1].x - plane[0].x), std::abs(plane[3].y - plane[0].y));
    add(result.crosshair, {centre.x - reach, centre.y, focus}, {centre.x + reach, centre.y, focus});
    add(result.crosshair, {centre.x, centre.y - reach, focus}, {centre.x, centre.y + reach, focus});
    if (const auto drawn = project(centre, centre)) result.focus_center = (*drawn)[0];
  }
  return result;
}

std::vector<CameraGizmo> camera_gizmos(
    const core::Document& document, const core::EvaluatedScene& scene, const core::EditorCameraView* editor_camera,
    const std::function<std::optional<core::CameraView>(const core::Uuid&)>& board_view) {
  std::vector<CameraGizmo> result;
  for (const auto& group : document.groups()) {
    if (!group.camera) continue;
    const auto* board = document.owning_artboard(group.id);
    if (!board) continue;
    const bool output = board->output_camera == group.id;
    // The output camera is what the canvas looks through unless a free view is open on its board.
    if (output && !(editor_camera && editor_camera->artboard == board->id)) continue;
    const auto view = board_view(board->id);
    if (!view) continue;

    std::optional<core::CameraView> camera;
    if (output) {
      // As this frame evaluated it, graph writes included (a Solved Camera's pose and focal length).
      for (const auto& [id, published] : scene.output_cameras)
        if (id == board->id && published) camera = *published;
      if (!camera && scene.layers_3d)
        for (const auto& layer : scene.layers_3d->layers)
          if (layer.key.artboard == board->id && layer.camera) camera = *layer.camera;
    }
    if (!camera) {
      const auto world = core::spatial_world(document, group.id);
      const auto world_to_view = world ? core::inverse(*world) : std::nullopt;
      if (!world_to_view) continue;
      camera = core::CameraView{*group.camera, *world_to_view, board->width, board->height};
    }
    // A view standing where the camera stands (camera navigation locked to it) sees nothing of it.
    const auto same = std::ranges::equal(camera->world_to_view.m, view->world_to_view.m,
                                         [](double a, double b) { return std::abs(a - b) <= 1e-6 * (1 + std::abs(a)); });
    if (same) continue;
    const auto board_to_world = core::affine_from(board->transform);
    auto drawn = camera_gizmo(*camera, *view, board_to_world);
    drawn.camera = group.id;
    if (drawn.body.empty() && drawn.frustum.empty() && drawn.focus.empty()) continue;
    result.push_back({std::move(drawn), *camera, *view, board_to_world});
  }
  return result;
}

void append_camera_gizmos(renderer::CanvasOverlay& overlay, std::vector<CameraGizmo> gizmos, std::span<const core::Uuid> selected,
                          std::optional<core::Uuid> active, double device_scale) {
  // Label images in the interface theme, shared by every canvas; a fresh cache now and then keeps
  // the focus distances a long session passes through from piling up.
  static CanvasLabelCache labels;
  static QSet<QString> texts;
  for (auto& entry : gizmos) {
    auto& gizmo = entry.drawn;
    gizmo.selected = std::ranges::find(selected, gizmo.camera) != selected.end();
    gizmo.focus_handle_active = gizmo.selected && active == gizmo.camera;
    if (gizmo.focus_anchor) {
      const auto text = focus_text(gizmo.focus_distance);
      if (!texts.contains(text) && texts.size() >= 64) {
        labels = CanvasLabelCache{};
        texts.clear();
      }
      texts.insert(text);
      overlay.labels.push_back({*gizmo.focus_anchor, {4, -22}, labels.image(text, device_scale)});
    }
    overlay.camera_gizmos.push_back(std::move(gizmo));
  }
}

std::optional<CameraGizmoHit> camera_gizmo_at(std::span<const CameraGizmo> gizmos, const core::CanvasProjection& projection,
                                              core::Point view) {
  // The body takes a generous margin; the long field-of-view lines a tighter one, so artwork they
  // cross stays easy to click.
  std::optional<CameraGizmoHit> best;
  double nearest = 0;
  for (const auto& entry : gizmos) {
    const auto& gizmo = entry.drawn;
    const auto test = [&](const std::vector<std::array<core::Point, 2>>& lines, double reach, bool body) {
      for (const auto& line : lines) {
        const double distance = segment_distance(view, projection.world_to_view(line[0]), projection.world_to_view(line[1]));
        // A body hit beats any line hit; among equals the nearest wins.
        if (distance > reach) continue;
        if (best && (best->body && !body)) continue;
        if (best && best->body == body && distance >= nearest) continue;
        best = CameraGizmoHit{gizmo.camera, body};
        nearest = distance;
      }
    };
    test(gizmo.body, 6, true);
    test(gizmo.frustum, 3, false);
    test(gizmo.focus, 3, false);
    test(gizmo.crosshair, 3, false);
  }
  return best;
}

const CameraGizmo* focus_handle_at(std::span<const CameraGizmo> gizmos, std::span<const core::Uuid> selected,
                                   const core::CanvasProjection& projection, core::Point view) {
  // A little wider than the drawn disc, so the handle is easy to take.
  const CameraGizmo* best = nullptr;
  double nearest = 8;
  for (const auto& gizmo : gizmos) {
    if (!gizmo.drawn.focus_center || std::ranges::find(selected, gizmo.drawn.camera) == selected.end()) continue;
    const auto centre = projection.world_to_view(*gizmo.drawn.focus_center);
    const double distance = std::hypot(view.x - centre.x, view.y - centre.y);
    if (distance <= nearest) {
      best = &gizmo;
      nearest = distance;
    }
  }
  return best;
}

std::optional<double> focus_distance_at(const FocusHandleDrag& drag, core::Point world) {
  const auto to_world = core::inverse(drag.pose.world_to_view);
  const auto to_board = core::inverse(drag.board_to_world);
  const auto camera = core::camera_intrinsics(drag.pose);
  const auto seen = core::camera_intrinsics(drag.view);
  if (!to_world || !to_board || !(camera.fx > 0) || !(camera.fy > 0) || !(seen.fx > 0) || !(seen.fy > 0)) return {};
  // The ray through the frame's centre, as view-space points A + z B at camera depth z.
  const double u = drag.pose.width / 2 - camera.cx;
  const double v = drag.pose.height / 2 - camera.cy;
  const SpatialPoint origin = camera.orthographic ? SpatialPoint{u / camera.fx, v / camera.fy, 0} : SpatialPoint{};
  const SpatialPoint ahead = camera.orthographic ? SpatialPoint{origin.x, origin.y, 1}
                                                 : SpatialPoint{u / camera.fx, v / camera.fy, 1};
  const auto in_view = [&](SpatialPoint p) { return drag.view.world_to_view.map(to_world->map(p)); };
  const auto a = in_view(origin);
  const auto tip = in_view(ahead);
  const SpatialPoint b{tip.x - a.x, tip.y - a.y, tip.z - a.z};
  // Where the view draws depth z of that ray (ideal artboard pixels; free views carry no lens).
  const auto screen = [&](double z) -> std::optional<core::Point> {
    const SpatialPoint q{a.x + z * b.x, a.y + z * b.y, a.z + z * b.z};
    if (seen.orthographic) return core::Point{seen.fx * q.x + seen.cx, seen.fy * q.y + seen.cy};
    if (!(q.z > 1e-9)) return std::nullopt;
    return core::Point{seen.fx * q.x / q.z + seen.cx, seen.fy * q.y / q.z + seen.cy};
  };
  // The pointer, moved onto the axis as drawn: through the current focus and a point beyond it.
  const double current = std::max(core::length_to_pixels(drag.pose.lens.focus_distance, core::LengthUnit::centimeters), 1.0);
  const auto p1 = screen(current);
  const auto p2 = screen(current * 1.5);
  if (!p1 || !p2) return {};
  const auto target = core::transform_point(*to_board, world);
  const double dx = p2->x - p1->x;
  const double dy = p2->y - p1->y;
  const double length = dx * dx + dy * dy;
  if (!(length > 1e-12)) return {};  // seen end-on: the axis is a point
  const double t = ((target.x - p1->x) * dx + (target.y - p1->y) * dy) / length;
  const core::Point on{p1->x + t * dx, p1->y + t * dy};
  // The depth drawn there, solved on the axis's longer screen direction.
  const bool horizontal = std::abs(dx) >= std::abs(dy);
  const double pixel = horizontal ? on.x - seen.cx : on.y - seen.cy;
  const double f = horizontal ? seen.fx : seen.fy;
  const double a_axis = horizontal ? a.x : a.y;
  const double b_axis = horizontal ? b.x : b.y;
  double depth = 0;
  if (seen.orthographic) {
    if (std::abs(b_axis) < 1e-12) return {};
    depth = (pixel / f - a_axis) / b_axis;
  } else {
    const double denominator = f * b_axis - pixel * b.z;
    if (std::abs(denominator) < 1e-12) return {};
    depth = (pixel * a.z - f * a_axis) / denominator;
    if (!(a.z + depth * b.z > 0)) return {};
  }
  if (!(depth > 0) || !std::isfinite(depth)) return {};
  return std::clamp(core::length_from_pixels(depth, core::LengthUnit::centimeters), 0.01, 1e8);
}
} // namespace vecto::ui::windows
