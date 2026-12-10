// The 3-D content of a Motion Tracker's aligned scene (TRACK-003 T3b fix; camera_scene_content.hpp).
#include "camera_scene_content.hpp"
#include "layer_3d_authoring.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/track_constraint.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>
#include <vector>

namespace vecto::core {
namespace {
using Matrix3 = std::array<double, 9>;
Matrix3 product(const Matrix3& a, const Matrix3& b) noexcept {
  Matrix3 r{};
  for (std::size_t i = 0; i < 3; ++i)
    for (std::size_t j = 0; j < 3; ++j)
      for (std::size_t k = 0; k < 3; ++k) r[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
  return r;
}
// The rotation spatial_matrix composes from the native angles (degrees): Z after Y after X.
Matrix3 euler_rotation(double x_degrees, double y_degrees, double z_degrees) noexcept {
  const double radians = std::numbers::pi / 180;
  const double cx = std::cos(x_degrees * radians), sx = std::sin(x_degrees * radians), cy = std::cos(y_degrees * radians),
               sy = std::sin(y_degrees * radians), cz = std::cos(z_degrees * radians), sz = std::sin(z_degrees * radians);
  const Matrix3 rx{1, 0, 0, 0, cx, -sx, 0, sx, cx}, ry{cy, 0, sy, 0, 1, 0, -sy, 0, cy}, rz{cz, -sz, 0, sz, cz, 0, 0, 0, 1};
  return product(rz, product(ry, rx));
}
// A = scale * R X + origin as a 4 x 4 matrix.
SpatialMatrix frame_matrix(const SceneFrame& frame) noexcept {
  SpatialMatrix m;
  for (std::size_t r = 0; r < 3; ++r) {
    for (std::size_t c = 0; c < 3; ++c) m.m[r * 4 + c] = frame.scale * frame.rotation[r * 3 + c];
    m.m[r * 4 + 3] = frame.origin[r];
  }
  return m;
}
// The uniform scale of a similarity's linear part, or none when it is not one (shear, mirror).
std::optional<double> similarity_scale(const SpatialMatrix& m) noexcept {
  double columns[3]{};
  for (std::size_t c = 0; c < 3; ++c)
    for (std::size_t r = 0; r < 3; ++r) columns[c] += m.m[r * 4 + c] * m.m[r * 4 + c];
  const double square = (columns[0] + columns[1] + columns[2]) / 3;
  if (!(square > 1e-24) || !std::isfinite(square)) return std::nullopt;
  for (std::size_t c = 0; c < 3; ++c)
    for (std::size_t d = 0; d < 3; ++d) {
      double dot{};
      for (std::size_t r = 0; r < 3; ++r) dot += m.m[r * 4 + c] * m.m[r * 4 + d];
      if (std::abs(dot - (c == d ? square : 0.0)) > 1e-9 * square) return std::nullopt;
    }
  const auto& a = m.m;
  const double det = a[0] * (a[5] * a[10] - a[6] * a[9]) - a[1] * (a[4] * a[10] - a[6] * a[8]) + a[2] * (a[4] * a[9] - a[5] * a[8]);
  if (!(det > 0)) return std::nullopt;
  return std::sqrt(square);
}
bool same_matrix(const SpatialMatrix& a, const SpatialMatrix& b) noexcept {
  double magnitude{}, difference{};
  for (std::size_t i = 0; i < 12; ++i) {
    magnitude = std::max(magnitude, std::abs(a.m[i]));
    difference = std::max(difference, std::abs(a.m[i] - b.m[i]));
  }
  return difference <= 1e-9 * (1 + magnitude);
}
// The outermost 3-D objects under `id` (cameras and Alembic proxies excluded).
void collect_content(const Document& document, const Uuid& id, std::vector<Uuid>& content, std::size_t depth) {
  if (depth > 4096) return;
  if (camera_of(document, id)) return;
  if (const auto* group = document.find_group(id); group && group->alembic_proxy) return;
  if (const auto* transform = document.transform_of(id); transform && transform->spatial.enabled) { content.push_back(id); return; }
  if (const auto* children = document.children_of(id))
    for (const auto& child : *children) collect_content(document, child, content, depth + 1);
}
} // namespace

bool tracker_layer_3d_candidate(const Document& document, const Uuid& tracker, const Uuid& layer) {
  const auto* board = document.owning_artboard(tracker);
  const auto* owner = document.owning_artboard(layer);
  return board && owner && owner->id == board->id && document.layers_3d.find(layer);
}

Uuid ensure_tracker_layer_3d(Document& candidate, const Uuid& tracker_id) {
  const auto* tracker = candidate.motion_tracking.find(tracker_id);
  const auto* board = candidate.owning_artboard(tracker_id);
  if (!tracker || !board) return {};
  Uuid layer;
  if (!tracker->layer_3d.empty() && tracker_layer_3d_candidate(candidate, tracker_id, tracker->layer_3d)) layer = tracker->layer_3d;
  if (layer.empty())
    for (const auto& value : candidate.layers_3d.all())
      if (tracker_layer_3d_candidate(candidate, tracker_id, value.owner)) {
        layer = value.owner;
        break;
      }
  if (layer.empty()) layer = create_artboard_layer_3d(candidate, board->id);
  if (layer.empty()) return {};
  tracker = candidate.motion_tracking.find(tracker_id);
  if (tracker && tracker->layer_3d != layer) {
    auto value = *tracker;
    value.layer_3d = layer;
    if (!candidate.motion_tracking.set(std::move(value))) return {};
  }
  return layer;
}

std::optional<SolvedPlateMap> scene_plate_map(const Document& shown, double frame, const Document& authored, const Uuid& tracker_id,
                                              const MotionTrackerIntent& tracker) {
  TrackConstraintLookup lookup(shown, frame, &authored);
  const auto footage = lookup.footage(tracker_id);
  const auto world = solved_plate_placement(shown, footage);
  const Point centre{tracker.source.width / 2., tracker.source.height / 2.};
  const auto c = lookup.to_local(tracker_id, centre), x = lookup.to_local(tracker_id, {centre.x + 1, centre.y}),
             y = lookup.to_local(tracker_id, {centre.x, centre.y + 1});
  if (!world || !c || !x || !y) return std::nullopt;
  return solved_plate_map(centre, transform_point(*world, *c), transform_point(*world, *x), transform_point(*world, *y));
}

double scene_depth(const SceneCamera& camera, const ScenePoint& at) noexcept {
  const auto& m = camera.to_world;
  return (at[0] - camera.center[0]) * m[2] + (at[1] - camera.center[1]) * m[5] + (at[2] - camera.center[2]) * m[8];
}

std::optional<double> scene_card_size(const MotionTrackerIntent& tracker, double depth) noexcept {
  const double focal = tracker.solve ? tracker.solve->lens.focal : 0;
  const double plate = std::min(tracker.source.width, tracker.source.height);
  if (!(focal > 0) || !(plate > 0) || !(depth > 0) || !std::isfinite(depth)) return std::nullopt;
  return plate / 6 * depth / focal;
}

SceneCarry carry_scene_content(Document& document, const Uuid& tracker, const SceneFrame& before, const SceneFrame& after) {
  SceneCarry result;
  const auto* board = document.owning_artboard(tracker);
  const auto camera = solved_camera_of(document, tracker);
  if (!board || camera.empty() || board->output_camera != std::optional{camera}) return result;
  const auto inverse_before = inverse(frame_matrix(before));
  if (!inverse_before) return result;
  const auto delta = compose(frame_matrix(after), *inverse_before);
  bool identity = true;
  for (std::size_t i = 0; i < 12 && identity; ++i) identity = std::abs(delta.m[i] - SpatialMatrix{}.m[i]) <= 1e-12 * (1 + std::abs(delta.m[i]));
  if (identity) return result;
  std::vector<Uuid> content;
  for (const auto& child : board->children) collect_content(document, child, content, 0);
  if (content.empty()) return result;
  std::unordered_set<Uuid> animated;
  for (const auto& track : document.composed_read_animation_tracks())
    if (!track.keys.empty() && std::string_view(track.property).starts_with("transform.")) animated.insert(track.owner);
  for (const auto& id : content) {
    const auto parent = document.parent_of(id);
    SpatialMatrix parent_world;
    if (parent && !document.find_artboard(*parent)) {
      const auto placed = spatial_world(document, *parent);
      if (!placed) { ++result.stuck; continue; }
      parent_world = *placed;
    }
    const auto parent_inverse = inverse(parent_world);
    const auto local = parent_inverse ? compose(*parent_inverse, compose(delta, parent_world)) : SpatialMatrix{};
    const double scale = parent_inverse ? similarity_scale(local).value_or(0.0) : 0.0;
    auto* transform = document.mutable_transform(id);
    if (!(scale > 0) || !transform || animated.contains(id) || document.effective_lock(id, LockScope::transform)) { ++result.stuck; continue; }
    const auto old = *transform;
    Matrix3 turn{};
    for (std::size_t r = 0; r < 3; ++r)
      for (std::size_t c = 0; c < 3; ++c) turn[r * 3 + c] = local.m[r * 4 + c] / scale;
    const auto rotation = product(turn, euler_rotation(old.spatial.rotation_x, old.spatial.rotation_y, old.rotation));
    const std::array<double, 3> near{old.spatial.rotation_x, old.spatial.rotation_y, old.rotation};
    const auto euler = solved_euler(rotation, &near);
    const auto position = local.map({old.position.x, old.position.y, old.spatial.position_z});
    transform->position = {position.x, position.y};
    transform->spatial.position_z = position.z;
    transform->spatial.rotation_x = euler[0];
    transform->spatial.rotation_y = euler[1];
    transform->rotation = euler[2];
    transform->scale = {old.scale.x * scale, old.scale.y * scale};
    transform->spatial.scale_z = old.spatial.scale_z * scale;
    // Exact only for the plain channel composition (no shear compensation or input matrix): else keep it.
    if (!same_matrix(spatial_matrix(*transform), compose(local, spatial_matrix(old)))) { *transform = old; ++result.stuck; continue; }
    ++result.kept;
  }
  return result;
}

std::string scene_carry_text(const SceneCarry& carry) {
  std::string text;
  if (carry.kept) text = std::to_string(carry.kept) + (carry.kept == 1 ? " placement" : " placements") + " kept on the plate";
  if (carry.stuck) {
    if (!text.empty()) text += " · ";
    text += carry.stuck == 1 ? std::string("1 animated or locked 3-D object could not follow: place it again")
                             : std::to_string(carry.stuck) + " animated or locked 3-D objects could not follow: place them again";
  }
  return text;
}
} // namespace vecto::core
