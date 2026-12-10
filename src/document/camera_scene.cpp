// Scene alignment of a camera solve (TRACK-003 T3b; motion-tracking.md 4.9, 11.3).
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/tracking_lens.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
using Vec = std::array<double, 3>;
Vec sub(const Vec& a, const Vec& b) noexcept { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec cross(const Vec& a, const Vec& b) noexcept { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double dot(const Vec& a, const Vec& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double norm(const Vec& a) noexcept { return std::sqrt(dot(a, a)); }
Vec scaled(const Vec& a, double s) noexcept { return {a[0] * s, a[1] * s, a[2] * s}; }
std::optional<Vec> unit(const Vec& a) noexcept {
  const double n = norm(a);
  if (!(n > 1e-12) || !std::isfinite(n)) return std::nullopt;
  return scaled(a, 1 / n);
}
Vec mul(const std::array<double, 9>& m, const Vec& v) noexcept {
  return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
// Rows -> a row-major matrix.
std::array<double, 9> rows(const Vec& a, const Vec& b, const Vec& c) noexcept { return {a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2]}; }
// Columns -> a row-major matrix.
std::array<double, 9> columns(const Vec& a, const Vec& b, const Vec& c) noexcept { return {a[0], b[0], c[0], a[1], b[1], c[1], a[2], b[2], c[2]}; }
constexpr double kMinimumSine = 0.0174524;  // sin(1 degree): picks closer to collinear/parallel are refused

const SolvedTrack* landmark(const CameraSolve& solve, const Uuid& track, SolvedTrackState state) {
  if (track.empty()) return nullptr;
  const auto* found = solved_track(solve, track);
  return found && found->state == state ? found : nullptr;
}
SolvedTrackState kind_of(const CameraSolve& solve) {
  return solve.outcome == CameraSolveOutcome::rotation_only ? SolvedTrackState::direction : SolvedTrackState::landmark;
}
// Mean solved camera centre (the side of the ground the cameras stand on): derived once per snapshot
// by index_camera_solve (review m10); an unindexed snapshot sums its cameras here.
Vec mean_center(const CameraSolve& solve) {
  if (solve.euler.size() == solve.cameras.size()) return solve.center_mean;
  Vec sum{};
  for (const auto& camera : solve.cameras) for (std::size_t i = 0; i < 3; ++i) sum[i] += camera.center[i];
  return solve.cameras.empty() ? sum : scaled(sum, 1. / double(solve.cameras.size()));
}
std::optional<std::array<double, 9>> ground_rotation(const CameraSolve& solve, const Vec& o, const Vec& x, const Vec& p) {
  const auto a = sub(x, o), b = sub(p, o);
  const auto along = unit(a);
  const auto normal = unit(cross(a, b));
  if (!along || !normal || norm(cross(a, b)) < kMinimumSine * norm(a) * norm(b)) return std::nullopt;
  const auto up = dot(sub(mean_center(solve), o), *normal) >= 0 ? *normal : scaled(*normal, -1);
  const auto down = scaled(up, -1);
  return rows(*along, down, cross(*along, down));
}
std::optional<std::array<double, 9>> direction_rotation(const Vec& up_pick, const Vec& forward_pick) {
  const auto forward = unit(forward_pick);
  if (!forward) return std::nullopt;
  const auto up = unit(sub(up_pick, scaled(*forward, dot(up_pick, *forward))));
  if (!up || norm(cross(forward_pick, up_pick)) < kMinimumSine * norm(forward_pick) * norm(up_pick)) return std::nullopt;
  const auto down = scaled(*up, -1);
  return rows(cross(down, *forward), down, *forward);
}
} // namespace

std::string_view scene_orientation_name(SceneOrientation value) noexcept {
  switch (value) {
    case SceneOrientation::none: return "none";
    case SceneOrientation::ground: return "ground";
    case SceneOrientation::directions: return "directions";
  }
  return {};
}
std::optional<SceneOrientation> scene_orientation_of_name(std::string_view name) noexcept {
  for (const auto value : {SceneOrientation::none, SceneOrientation::ground, SceneOrientation::directions})
    if (scene_orientation_name(value) == name) return value;
  return std::nullopt;
}

bool valid_camera_scene_alignment(const CameraSceneAlignment& a) noexcept {
  const bool picks = a.orientation == SceneOrientation::none ? a.axis.empty() && a.plane.empty() && a.basis.empty()
                                                              : !a.axis.empty() && !a.plane.empty() &&
                                                                    (a.orientation == SceneOrientation::ground) == !a.basis.empty();
  const bool pair = a.distance == 0 ? a.distance_a.empty() && a.distance_b.empty()
                                    : !a.distance_a.empty() && !a.distance_b.empty() && a.distance_a != a.distance_b;
  return picks && pair && std::isfinite(a.distance) && a.distance >= 0 && a.distance <= 1e9 && std::isfinite(a.anchor.x) &&
         std::isfinite(a.anchor.y) && std::abs(a.anchor.x) <= 1e9 && std::abs(a.anchor.y) <= 1e9 &&
         scene_orientation_name(a.orientation).size() > 0 && (a.orientation != SceneOrientation::directions || a.origin.empty());
}

void remap_camera_scene_alignment(CameraSceneAlignment& a, const std::unordered_map<Uuid, Uuid>& renewed) {
  for (Uuid* id : {&a.origin, &a.basis, &a.axis, &a.plane, &a.distance_a, &a.distance_b})
    if (const auto found = renewed.find(*id); found != renewed.end()) *id = found->second;
}

SceneFrame camera_scene_frame(const CameraSolve& solve, const CameraSceneAlignment& a) {
  SceneFrame frame;
  frame.scale = solve.scene_scale;
  frame.origin = solve.scene_origin;
  if (!camera_solve_published(solve.outcome)) return frame;
  const auto state = kind_of(solve);
  const auto missing = [&](std::string_view what) {
    if (!frame.note.empty()) frame.note += "; ";
    frame.note += std::string(what) + " is not a landmark of this solve";
  };
  // Orientation.
  const SolvedTrack* ground{};  // the ground's basis pick (the plane runs through it)
  if (a.orientation == SceneOrientation::ground && state == SolvedTrackState::landmark) {
    const auto* o = landmark(solve, a.basis, state);
    const auto* x = landmark(solve, a.axis, state);
    const auto* p = landmark(solve, a.plane, state);
    if (const auto r = o && x && p ? ground_rotation(solve, o->position, x->position, p->position) : std::nullopt) {
      frame.rotation = *r; frame.orientation = SceneOrientation::ground;
      ground = o;
    } else missing("A ground pick");
  } else if (a.orientation == SceneOrientation::directions && state == SolvedTrackState::direction) {
    const auto* up = landmark(solve, a.plane, state);
    const auto* forward = landmark(solve, a.axis, state);
    if (const auto r = up && forward ? direction_rotation(up->position, forward->position) : std::nullopt) {
      frame.rotation = *r; frame.orientation = SceneOrientation::directions;
    } else missing("A direction pick");
  } else if (a.orientation != SceneOrientation::none) {
    missing("The alignment");
  }
  // Scale (depth solves only: directions have no length).
  if (a.distance > 0 && state == SolvedTrackState::landmark) {
    const auto* p = landmark(solve, a.distance_a, state);
    const auto* q = landmark(solve, a.distance_b, state);
    const double d = p && q ? norm(sub(p->position, q->position)) : 0;
    if (d > 1e-12) { frame.scale = a.distance / d; frame.scaled = true; } else missing("A known-distance pick");
  }
  // Translation: the origin landmark on the anchor, else the gauge camera where the default frame put it (the solver
  // world's origin, fixed by construction also when its frame is not published; WRAP-A fix #9): the scene turns and
  // scales about it, so frame.origin keeps the default scene_origin.
  const auto* origin = state == SolvedTrackState::landmark ? landmark(solve, a.origin, state) : nullptr;
  if (!a.origin.empty() && !origin) missing("The origin");
  if (origin) {
    const auto placed = mul(frame.rotation, origin->position);
    frame.origin = {a.anchor.x - frame.scale * placed[0], a.anchor.y - frame.scale * placed[1], -frame.scale * placed[2]};
    frame.origin_picked = true;
    frame.anchor = {a.anchor.x, a.anchor.y, 0};
  }
  // The ground plane runs through the ground picks whatever the origin is (Set Origin Here on a raised
  // landmark moves the origin, never the ground; review M1).
  if (ground) frame.ground = scene_point(frame, ground->position)[1];
  return frame;
}

ScenePoint scene_point(const SceneFrame& frame, const std::array<double, 3>& world) noexcept {
  const auto r = mul(frame.rotation, world);
  return {frame.scale * r[0] + frame.origin[0], frame.scale * r[1] + frame.origin[1], frame.scale * r[2] + frame.origin[2]};
}

std::array<double, 3> scene_direction(const SceneFrame& frame, const std::array<double, 3>& world) noexcept {
  const auto r = mul(frame.rotation, world);
  return unit(r).value_or(r);
}

SceneCamera scene_camera(const SceneFrame& frame, const SolvedCamera& camera) noexcept {
  SceneCamera result;
  result.center = scene_point(frame, camera.center);
  // camera -> artboard = R_frame R_camera^T.
  const auto r = solved_rotation_matrix(camera.rotation);
  for (std::size_t row = 0; row < 3; ++row)
    for (std::size_t col = 0; col < 3; ++col) {
      double sum{};
      for (std::size_t k = 0; k < 3; ++k) sum += frame.rotation[row * 3 + k] * r[col * 3 + k];
      result.to_world[row * 3 + col] = sum;
    }
  return result;
}

std::optional<ScenePoint> scene_landmark(const CameraSolve& solve, const SceneFrame& frame, Uuid track, double distance) {
  if (!camera_solve_published(solve.outcome)) return std::nullopt;
  const auto state = kind_of(solve);
  const auto* found = landmark(solve, track, state);
  if (!found) return std::nullopt;
  if (state == SolvedTrackState::landmark) return scene_point(frame, found->position);
  // A direction: from the camera (all rotation-only centres are the origin of the solver world).
  const auto eye = scene_point(frame, {0, 0, 0});
  const auto d = scene_direction(frame, found->position);
  return ScenePoint{eye[0] + distance * d[0], eye[1] + distance * d[1], eye[2] + distance * d[2]};
}

std::string scene_unusable_reason(const CameraSolve* solve, bool depth) {
  if (!solve) return "Solve the camera first (Camera Track)";
  if (!camera_solve_published(solve->outcome))
    return std::string(camera_solve_outcome_label(solve->outcome)) + ": the scene needs a solved camera (repair the tracks or supply a known lens, then solve again)";
  if (depth && solve->outcome == CameraSolveOutcome::rotation_only) return "A rotation-only camera has no depth: pick Up and Forward directions instead";
  return {};
}

std::optional<CameraSceneAlignment> scene_ground_alignment(const CameraSolve& solve, CameraSceneAlignment base, Uuid origin, Uuid axis, Uuid plane,
                                                           Point anchor, std::string& problem) {
  problem = scene_unusable_reason(&solve, true);
  if (!problem.empty()) return std::nullopt;
  const auto* o = landmark(solve, origin, SolvedTrackState::landmark);
  const auto* x = landmark(solve, axis, SolvedTrackState::landmark);
  const auto* p = landmark(solve, plane, SolvedTrackState::landmark);
  if (!o || !x || !p) { problem = "Pick three landmarks of the point cloud"; return std::nullopt; }
  if (origin == axis || origin == plane || axis == plane) { problem = "Pick three different landmarks"; return std::nullopt; }
  if (!ground_rotation(solve, o->position, x->position, p->position)) {
    problem = "The three landmarks lie on one line: pick a third ground landmark off the line";
    return std::nullopt;
  }
  base.orientation = SceneOrientation::ground;
  base.origin = base.basis = origin; base.axis = axis; base.plane = plane; base.anchor = anchor;
  return base;
}

std::optional<CameraSceneAlignment> scene_direction_alignment(const CameraSolve& solve, CameraSceneAlignment base, Uuid up, Uuid forward,
                                                              std::string& problem) {
  problem = scene_unusable_reason(&solve, false);
  if (!problem.empty()) return std::nullopt;
  if (solve.outcome != CameraSolveOutcome::rotation_only) { problem = "A camera with depth is aligned by three ground landmarks"; return std::nullopt; }
  const auto* u = landmark(solve, up, SolvedTrackState::direction);
  const auto* f = landmark(solve, forward, SolvedTrackState::direction);
  if (!u || !f) { problem = "Pick two directions of the point cloud"; return std::nullopt; }
  if (up == forward || !direction_rotation(u->position, f->position)) {
    problem = "Up and Forward point the same way: pick Up above the Forward landmark";
    return std::nullopt;
  }
  base.orientation = SceneOrientation::directions;
  base.axis = forward; base.plane = up; base.origin = {}; base.basis = {};
  return base;
}

std::optional<CameraSceneAlignment> scene_origin_alignment(const CameraSolve& solve, CameraSceneAlignment base, Uuid origin, Point anchor,
                                                           std::string& problem) {
  problem = scene_unusable_reason(&solve, true);
  if (!problem.empty()) return std::nullopt;
  if (!landmark(solve, origin, SolvedTrackState::landmark)) { problem = "Pick a landmark of the point cloud"; return std::nullopt; }
  // The ground's own picks (basis, X, plane) keep the orientation; only the origin moves.
  base.origin = origin; base.anchor = anchor;
  return base;
}

std::optional<CameraSceneAlignment> scene_distance_alignment(const CameraSolve& solve, CameraSceneAlignment base, Uuid a, Uuid b, double distance,
                                                             std::string& problem) {
  problem = scene_unusable_reason(&solve, true);
  if (!problem.empty()) return std::nullopt;
  const auto* p = landmark(solve, a, SolvedTrackState::landmark);
  const auto* q = landmark(solve, b, SolvedTrackState::landmark);
  if (!p || !q || a == b) { problem = "Pick two different landmarks of the point cloud"; return std::nullopt; }
  if (!(norm(sub(p->position, q->position)) > 1e-12)) { problem = "The two landmarks coincide"; return std::nullopt; }
  if (!std::isfinite(distance) || !(distance > 0) || distance > 1e9) { problem = "Enter a distance above zero"; return std::nullopt; }
  base.distance_a = a; base.distance_b = b; base.distance = distance;
  return base;
}

std::optional<double> scene_landmark_distance(const CameraSolve& solve, const SceneFrame& frame, Uuid a, Uuid b) {
  const auto p = scene_landmark(solve, frame, a, 0), q = scene_landmark(solve, frame, b, 0);
  if (!p || !q || solve.outcome != CameraSolveOutcome::camera_and_depth) return std::nullopt;
  return std::hypot((*p)[0] - (*q)[0], (*p)[1] - (*q)[1], (*p)[2] - (*q)[2]);
}

std::array<double, 9> scene_card_on_ground(ScenePoint eye, ScenePoint at) noexcept {
  // Normal down into the ground (+Y: the card's front faces up, toward the camera above it); the
  // card's own down axis points back toward the camera, so its top edge lies farther away.
  const Vec normal{0, 1, 0};
  const auto away = unit(Vec{at[0] - eye[0], 0, at[2] - eye[2]}).value_or(Vec{0, 0, 1});
  const auto down = scaled(away, -1);
  return columns(cross(down, normal), down, normal);
}

std::array<double, 9> scene_card_facing(const SceneCamera& camera, ScenePoint at, bool level) noexcept {
  const auto& m = camera.to_world;
  if (!level) return m;  // parallel to the image plane: the camera's own axes
  const Vec forward{m[2], m[5], m[8]};
  auto away = unit(Vec{at[0] - camera.center[0], 0, at[2] - camera.center[2]});
  if (!away) away = unit(Vec{forward[0], 0, forward[2]});
  const auto normal = away.value_or(Vec{0, 0, 1});
  const Vec down{0, 1, 0};
  return columns(cross(down, normal), down, normal);
}

std::optional<ScenePoint> scene_ground_point(const CameraSolve& solve, const SceneFrame& frame, const SolvedCamera& camera, Point source,
                                               double ground_y) noexcept {
  const auto ideal = tracking_lens_active(solve.lens) ? tracking_lens_undistort(solve.lens, source) : std::optional<Point>{source};
  if (!ideal || !(solve.lens.focal > 0)) return std::nullopt;
  const Vec ray_camera{(ideal->x - solve.lens.center.x) / solve.lens.focal, (ideal->y - solve.lens.center.y) / solve.lens.focal, 1};
  const auto view = scene_camera(frame, camera);
  const auto ray = mul(view.to_world, ray_camera);
  if (std::abs(ray[1]) < 1e-12) return std::nullopt;
  const double t = (ground_y - view.center[1]) / ray[1];
  if (!(t > 0) || !std::isfinite(t)) return std::nullopt;
  return ScenePoint{view.center[0] + t * ray[0], ground_y, view.center[2] + t * ray[2]};
}

std::optional<double> scene_ground_height(const SceneFrame& frame) noexcept {
  return frame.orientation == SceneOrientation::ground ? frame.ground : std::nullopt;
}
} // namespace vecto::core
