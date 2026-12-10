#include "vecto/core/editor_core.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "object_intent_edit.hpp"
#include "solved_channel_edits.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {
ActionResult CameraCommands::stream_spatial_move(SpatialPoint board_delta) {
  if (!editor_.session_.transaction) return {false,"3D move requires an active transaction"};
  if (!std::isfinite(board_delta.x) || !std::isfinite(board_delta.y) || !std::isfinite(board_delta.z))
    return {false,"3D move must be finite"};
  const auto& before=editor_.session_.transaction->before.document;
  auto& cache=editor_.session_.transaction->sampled_before;
  if (!cache || cache->first!=editor_.timeline_.current_frame)
    cache.emplace(editor_.timeline_.current_frame,sampled_document_at_frame(before,editor_.timeline_.current_frame,before.mutation_revision(),{}));
  const Document& sampled=cache->second;
  Document candidate=editor_.session_.document;
  auto roots=before.hierarchy_roots(editor_.session_.transaction->captured_targets);
  // A Solved Camera's solved position stays the solve's (solved_channel_edits.hpp): the rest moves.
  drop_solved_targets(editor_,roots,{kTransformPositionX,kTransformPositionY,"transform.position.z"});
  for (const auto& id:roots) {
    const auto* transform=sampled.transform_of(id);
    if (!transform || candidate.effective_lock(id,LockScope::transform) || candidate.effective_lock(id,LockScope::full_branch))
      return {false,"Selected transform is unavailable or locked"};
    const auto parent=sampled.parent_of(id);
    const auto parent_world=parent?spatial_world(sampled,*parent):std::optional{SpatialMatrix{}};
    const auto input=parent_world?inverse(compose(*parent_world,spatial_matrix(transform_input_matrix(*transform)))):std::nullopt;
    if (!input) return {false,"Selected parent space is singular"};
    const auto end=input->map(board_delta),origin=input->map({});
    std::array delta{end.x-origin.x,end.y-origin.y,end.z-origin.z};
    if (!transform->spatial.enabled && std::abs(delta[2])>1e-8)
      return {false,"Enable 3D on the selected object to move it out of its parent plane"};
    const std::array start{transform->position.x,transform->position.y,transform->spatial.position_z};
    constexpr std::array<std::string_view,3> properties{kTransformPositionX,kTransformPositionY,"transform.position.z"};
    for (unsigned i=0;i<3;++i) {
      const auto* track=before.find_container_animation_track(id,properties[i]);
      if (std::abs(delta[i])<1e-9) {
        delta[i]=0;
        const auto* current=candidate.find_container_animation_track(id,properties[i]);
        if (!current || (track && *current==*track)) continue;
        if (!track) {
          const auto track_id=current->id;
          if (!candidate.delete_animation_track(track_id)) return {false,"Unable to restore an unmoved channel"};
          continue;
        }
      }
      if (auto refusal=selected_layer_channel_refusal(before,id,properties[i]); !refusal.empty())
        return {false,std::move(refusal)};
      if (!animation_edit_keys(before,id,properties[i],editor_.timeline_.auto_key)) continue;
      if (!candidate.upsert_animation_key(id,std::string(properties[i]),editor_.timeline_.current_frame,start[i]+delta[i],editor_.timeline_.default_interpolation))
        return {false,"Animated 3D move failed atomically"};
      delta[i]=0;
    }
    if (replace_object_transform(candidate,before,id,[&](TransformIntent& value) {
      value.position.x+=delta[0]; value.position.y+=delta[1]; value.spatial.position_z+=delta[2];
      if (value.affine) { (*value.affine)[4]+=delta[0]; (*value.affine)[5]+=delta[1]; }
    })!=TransformReplace::replaced) return {false,"3D move failed atomically"};
  }
  editor_.session_.transaction->position_feedback_excluded=true;
  editor_.evaluation_.defer_playback_retention();
  editor_.session_.document=std::move(candidate);
  editor_.evaluate();
  return {true,{}};
}
namespace {
using Linear = std::array<double, 9>; // Row-major 3 x 3.
Linear linear_part(const SpatialMatrix& value) {
  const auto& m = value.m;
  return {m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
}
Linear multiply(const Linear& a, const Linear& b) {
  Linear result{};
  for (unsigned r = 0; r < 3; ++r)
    for (unsigned c = 0; c < 3; ++c)
      for (unsigned k = 0; k < 3; ++k) result[r * 3 + c] += a[r * 3 + k] * b[k * 3 + c];
  return result;
}
// Rz Ry Rx S, as spatial_matrix(TransformIntent) composes the authored channels.
Linear authored_linear(const std::array<double, 3>& degrees, const std::array<double, 3>& scale) {
  constexpr double radians = std::numbers::pi / 180;
  const double cx = std::cos(degrees[0] * radians), sx = std::sin(degrees[0] * radians);
  const double cy = std::cos(degrees[1] * radians), sy = std::sin(degrees[1] * radians);
  const double cz = std::cos(degrees[2] * radians), sz = std::sin(degrees[2] * radians);
  const Linear rx{1, 0, 0, 0, cx, -sx, 0, sx, cx};
  const Linear ry{cy, 0, sy, 0, 1, 0, -sy, 0, cy};
  const Linear rz{cz, -sz, 0, sz, cz, 0, 0, 0, 1};
  const Linear s{scale[0], 0, 0, 0, scale[1], 0, 0, 0, scale[2]};
  return multiply(rz, multiply(ry, multiply(rx, s)));
}
struct Decomposed final {
  std::array<double, 3> euler{}, scale{};
};
// Rotation and per-axis scale of `value`, keeping the X and Y scale signs of `start_scale`
// (a flipped object stays flipped on the same axis). Shear is dropped (Gram-Schmidt in X, Y, Z
// order). None when an axis collapses.
std::optional<Decomposed> decompose_linear(const Linear& value, const std::array<double, 3>& start_scale,
                                           const std::array<double, 3>& near) {
  using Vector = std::array<double, 3>;
  const auto column = [&](unsigned c) { return Vector{value[c], value[3 + c], value[6 + c]}; };
  const auto dot = [](const Vector& a, const Vector& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  const auto cross = [](const Vector& a, const Vector& b) {
    return Vector{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
  };
  const auto c0 = column(0), c1 = column(1), c2 = column(2);
  const double length_x = std::sqrt(dot(c0, c0));
  if (!(length_x > 1e-12)) return std::nullopt;
  Decomposed result;
  result.scale[0] = start_scale[0] < 0 ? -length_x : length_x;
  Vector r0{c0[0] / result.scale[0], c0[1] / result.scale[0], c0[2] / result.scale[0]};
  const double along = dot(r0, c1);
  Vector r1{c1[0] - along * r0[0], c1[1] - along * r0[1], c1[2] - along * r0[2]};
  const double length_y = std::sqrt(dot(r1, r1));
  if (!(length_y > 1e-12)) return std::nullopt;
  result.scale[1] = start_scale[1] < 0 ? -length_y : length_y;
  for (auto& v : r1) v /= result.scale[1];
  const auto r2 = cross(r0, r1);
  result.scale[2] = dot(r2, c2);
  if (!(std::abs(result.scale[2]) > 1e-12)) return std::nullopt;
  const std::array<double, 9> rotation{r0[0], r1[0], r2[0], r0[1], r1[1], r2[1], r0[2], r1[2], r2[2]};
  result.euler = solved_euler(rotation, &near);
  return result;
}
} // namespace

ActionResult CameraCommands::stream_spatial_transform(SpatialPoint pivot, const SpatialMatrix& linear) {
  auto& transaction = editor_.session_.transaction;
  if (!transaction) return {false, "3D Rotate and Scale require an active transaction"};
  if (!std::ranges::all_of(linear.m, [](double value) { return std::isfinite(value); }) ||
      !std::isfinite(pivot.x) || !std::isfinite(pivot.y) || !std::isfinite(pivot.z))
    return {false, "3D Rotate and Scale must be finite"};
  const auto& before = transaction->before.document;
  auto& cache = transaction->sampled_before;
  if (!cache || cache->first != editor_.timeline_.current_frame)
    cache.emplace(editor_.timeline_.current_frame,
                  sampled_document_at_frame(before, editor_.timeline_.current_frame, before.mutation_revision(), {}));
  const Document& sampled = cache->second;
  constexpr std::array<std::string_view, 9> properties{
      kTransformPositionX, kTransformPositionY, "transform.position.z",
      "transform.rotation.x", "transform.rotation.y", kTransformRotation,
      kTransformScaleX, kTransformScaleY, "transform.scale.z"};
  auto roots = before.hierarchy_roots(transaction->captured_targets);
  // A Solved Camera's solved pose stays the solve's (solved_channel_edits.hpp): the rest turns.
  drop_solved_targets(editor_, roots, {properties[0], properties[1], properties[2], properties[3],
                                       properties[4], properties[5], properties[6], properties[7], properties[8]});
  // About the pivot, in artboard space.
  SpatialMatrix about = linear;
  about.m[3] = about.m[7] = about.m[11] = 0;
  about.m[12] = about.m[13] = about.m[14] = 0;
  about.m[15] = 1;
  const auto moved = about.map(pivot);
  about.m[3] = pivot.x - moved.x;
  about.m[7] = pivot.y - moved.y;
  about.m[11] = pivot.z - moved.z;
  // An orthonormal `linear` turns; anything else scales.
  const auto part = linear_part(linear);
  const auto product = multiply(part, Linear{part[0], part[3], part[6], part[1], part[4], part[7], part[2], part[5], part[8]});
  bool turn = true;
  for (unsigned i = 0; i < 9; ++i) turn = turn && std::abs(product[i] - (i % 4 == 0 ? 1.0 : 0.0)) < 1e-9;
  std::vector<PropertyEdit> edits;
  std::vector<std::vector<Uuid>> owners;
  for (const auto& id : roots) {
    const auto* transform = sampled.transform_of(id);
    if (!transform || editor_.session_.document.effective_lock(id, LockScope::transform) ||
        editor_.session_.document.effective_lock(id, LockScope::full_branch))
      return {false, "Selected transform is unavailable or locked"};
    const auto parent = sampled.parent_of(id);
    const auto parent_world = parent ? spatial_world(sampled, *parent) : std::optional{SpatialMatrix{}};
    const auto space = parent_world ? std::optional{compose(*parent_world,
        spatial_matrix(transform_input_matrix(*transform)))} : std::nullopt;
    const auto input = space ? inverse(*space) : std::nullopt;
    if (!input) return {false, "Selected parent space is singular"};
    // The board-space edit as seen from the object's position space.
    const auto local = compose(*input, compose(about, *space));
    const auto& spatial = transform->spatial;
    const bool three_d = spatial.enabled;
    const std::array<double, 3> start_position{transform->position.x, transform->position.y,
                                               three_d ? spatial.position_z : 0.0};
    const std::array<double, 3> start_euler{three_d ? spatial.rotation_x : 0.0,
                                            three_d ? spatial.rotation_y : 0.0, transform->rotation};
    const std::array<double, 3> start_scale{transform->scale.x, transform->scale.y, three_d ? spatial.scale_z : 1.0};
    auto sample = std::ranges::find(transaction->spatial_samples, id,
                                    &Transaction::SpatialTransformSample::owner);
    if (sample == transaction->spatial_samples.end()) {
      transaction->spatial_samples.push_back({id, start_euler, 0});
      sample = std::prev(transaction->spatial_samples.end());
    }
    const auto edited = multiply(linear_part(local), authored_linear(start_euler, start_scale));
    // A turn takes the nearest Rotation and Scale; a scale keeps Rotation and takes the new length
    // of each local axis (shear an artboard axis scale would add to a rotated object is dropped).
    auto decomposed = turn ? decompose_linear(edited, start_scale, sample->euler) : std::optional<Decomposed>{};
    if (!turn) {
      decomposed.emplace();
      decomposed->euler = start_euler;
      for (unsigned c = 0; c < 3; ++c) {
        const double length = std::hypot(edited[c], edited[3 + c], edited[6 + c]);
        if (!(length > 1e-12)) { decomposed.reset(); break; }
        decomposed->scale[c] = start_scale[c] < 0 ? -length : length;
      }
    }
    if (!decomposed) return {false, "3D Scale cannot collapse an object to zero size"};
    const auto position = local.map({start_position[0], start_position[1], start_position[2]});
    const std::array<double, 9> start{start_position[0], start_position[1], start_position[2],
                                      start_euler[0], start_euler[1], start_euler[2],
                                      start_scale[0], start_scale[1], start_scale[2]};
    const std::array<double, 9> values{position.x, position.y, position.z,
                                       decomposed->euler[0], decomposed->euler[1], decomposed->euler[2],
                                       decomposed->scale[0], decomposed->scale[1], decomposed->scale[2]};
    if (!std::ranges::all_of(values, [](double value) { return std::isfinite(value); }))
      return {false, "3D Rotate and Scale must be finite"};
    if (!three_d) {
      // Only Z, X and Y channels in the object's own plane exist without its 3D switch.
      constexpr double tolerance = 1e-6;
      if (std::abs(values[2]) > tolerance || std::abs(values[3]) > tolerance ||
          std::abs(values[4]) > tolerance || std::abs(values[8] - 1) > tolerance)
        return {false, "Enable 3D on the selected object to rotate or scale it out of its parent plane"};
    }
    sample->euler = decomposed->euler;
    for (unsigned i = 0; i < values.size(); ++i) {
      const unsigned bit = 1U << i;
      // Unchanged channels stay unkeyed; one this gesture changed is written back, even to its start.
      if (std::abs(values[i] - start[i]) <= 1e-9 && !(sample->edited & bit)) continue;
      if (!three_d && (i == 2 || i == 3 || i == 4 || i == 8)) continue;
      sample->edited |= bit;
      edits.push_back({std::string(properties[i]), values[i]});
      owners.push_back({id});
    }
  }
  if (edits.empty()) return {true, {}};
  transaction->position_feedback_excluded = true;
  editor_.evaluation_.defer_playback_retention();
  return editor_.apply_edits(edits, transaction->captured_targets, &owners);
}
} // namespace vecto::core
