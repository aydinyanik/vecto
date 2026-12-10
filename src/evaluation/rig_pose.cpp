#include "rig_pose_solver.hpp"

#include "vecto/core/attachment.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto_runtime_rig/rig_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <ranges>

namespace vecto::core {
namespace {
// GAME-020: the scalar math lives in runtime/rig, shared with the game runtime.
namespace rig = vecto_runtime::rig;
constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kEpsilon = 1e-9;

rig::Vec2 vec(Point p) noexcept { return {p.x, p.y}; }
Point point_of(rig::Vec2 v) noexcept { return {v.x, v.y}; }
rig::Frame frame_of(const AffineTransform& m) noexcept { return {m.a, m.b, m.c, m.d, m.tx, m.ty}; }
AffineTransform affine_of(const rig::Frame& m) noexcept { return {m.a, m.b, m.c, m.d, m.tx, m.ty}; }
rig::BoneLimit limit_of(const BoneIntent& bone) noexcept {
  return {bone.limit, bone.limit_min, bone.limit_max, bone.rest.rotation};
}
rig::IkSettings ik_settings(const IkChainSettings& ik) noexcept {
  return {ik.soft_reach, ik.max_stretch, ik.stretch_distribution, ik.min_compression, ik.stretch};
}

AffineTransform matrix_of(const std::array<double, 6>& m) noexcept { return {m[0], m[1], m[2], m[3], m[4], m[5]}; }
AffineTransform translation(Point p) noexcept { AffineTransform m; m.tx = p.x; m.ty = p.y; return m; }
AffineTransform rotation_about(Point pivot, double radians) noexcept {
  return affine_of(rig::rotation_about(vec(pivot), radians));
}
double wrap(double radians) noexcept { return rig::wrap_radians(radians); }
double angle_of(Point v) noexcept { return std::atan2(v.y, v.x); }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
double length(Point v) noexcept { return std::hypot(v.x, v.y); }
Point linear(AffineTransform m, Point v) noexcept { return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y}; }

// The rotation channel as authored (affine overrides decompose to it).
double channel_rotation(const TransformIntent& t) noexcept {
  if (t.affine) if (const auto d = decompose(matrix_of(*t.affine), t.origin)) return d->rotation;
  return t.rotation;
}
// Clamp a channel rotation (degrees) to the bone limit around its rest angle.
double limited(const BoneIntent& bone, double degrees) noexcept {
  return rig::limited_rotation(limit_of(bone), degrees);
}
bool similarity(AffineTransform m, double& mirror) noexcept { return rig::similarity(frame_of(m), mirror); }

}  // namespace

bool has_rig(const Document& doc) noexcept {
  return std::ranges::any_of(doc.groups(), [](const GroupIntent& g) { return g.bone.has_value(); });
}

RigPoseSolver::RigPoseSolver(ConstraintFrame& frame) : frame_(frame), doc_(frame.doc) {
  for (const auto& group : doc_.groups()) {
    if (!group.bone) continue;
    for (auto node = doc_.parent_of(group.id); node; node = doc_.parent_of(*node)) {
      const auto* parent = doc_.find_group(*node);
      if (!parent || !bone_ancestors_.insert(parent->id).second) break;
    }
  }
}

void RigPoseSolver::add_chain(const std::vector<Uuid>& bones) { chain_bones_.insert(bones.begin(), bones.end()); }

void RigPoseSolver::apply_bones() {
  // Limits first, then manual stretch frames: a parent's stretch places its child
  // pivots after the child's limit rotated it about its own pivot.
  for (const auto& group : doc_.groups())
    if (group.bone && !chain_bones_.contains(group.id)) limit_bone(group);
  for (const auto& group : doc_.groups())
    if (group.bone) stretch_children(group, group.bone->stretch);
}

// Groups between a chain's root and end Bone, as one matrix in root space.
std::optional<AffineTransform> RigPoseSolver::between(const Uuid& root, const Uuid& end) const {
  std::vector<AffineTransform> path;
  for (auto node = doc_.parent_of(end); node && *node != root; node = doc_.parent_of(*node)) {
    if (path.size() > 4096) return std::nullopt;
    path.push_back(frame_.local(*node));
  }
  AffineTransform result;
  for (auto it = path.rbegin(); it != path.rend(); ++it) result = compose(result, *it);
  return result;
}

// Stretch frame of a Bone with total factor `lambda`: carried artwork scales
// (lambda, lambda^-a) in bone space; Bones only move their pivot. Groups that
// hold Bones are passed through, so the Bones inside are never sheared.
void RigPoseSolver::stretch_children(const GroupIntent& group, double lambda) {
  auto [total, fresh] = frame_.rig_stretch.try_emplace(group.id, 1.0);
  total->second *= lambda;
  if (std::abs(lambda - 1) <= kEpsilon) return;
  const AffineTransform stretch{lambda, 0, 0, bone_width_response(*group.bone, lambda)};
  stretch_within(group.children, {}, stretch, 0);
}

void RigPoseSolver::stretch_within(const std::vector<Uuid>& children, AffineTransform space, AffineTransform stretch,
                                   int depth) {
  const auto space_inverse = inverse(space);
  if (!space_inverse || depth > 4096) return;
  for (const auto& child : children) {
    if (!doc_.transform_of(child)) continue;
    const auto child_local = frame_.local(child);
    if (bone_of(doc_, child)) {
      const auto pivot = transform_point(compose(space, child_local), {});
      frame_.prepend(child, translation(linear(*space_inverse, sub(transform_point(stretch, pivot), pivot))));
    } else if (const auto* group = doc_.find_group(child); group && bone_ancestors_.contains(group->id)) {
      stretch_within(group->children, compose(space, child_local), stretch, depth + 1);
    } else {
      frame_.prepend(child, compose(*space_inverse, compose(stretch, space)));
    }
  }
}

void RigPoseSolver::limit_bone(const GroupIntent& group) {
  const auto& bone = *group.bone;
  const auto* t = doc_.transform_of(group.id);
  if (!bone.limit || !t) return;
  const double direct = channel_rotation(*t), clamped = limited(bone, direct);
  if (std::abs(clamped - direct) <= kEpsilon) return;
  const auto local = attachment_local_matrix(doc_, group.id);
  frame_.prepend(group.id, rotation_about(transform_point(local, {}), (clamped - direct) / kDegrees));
}

void RigPoseSolver::direct_chain(RigChainResult& chain) const {
  chain.direct = true;
  chain.rotations.clear();
  chain.stretches.assign(chain.bones.size(), 1.0);
  for (const auto& id : chain.bones) {
    const auto* t = doc_.transform_of(id);
    chain.rotations.push_back(t ? channel_rotation(*t) : 0.0);
  }
}

void RigPoseSolver::limited_chain(RigChainResult& chain) {
  direct_chain(chain);
  for (std::size_t i = 0; i < chain.bones.size(); ++i) {
    const auto* group = doc_.find_group(chain.bones[i]);
    if (!group || !group->bone) continue;
    limit_bone(*group);
    chain.rotations[i] = limited(*group->bone, chain.rotations[i]);
  }
}

void RigPoseSolver::offset_chain(std::span<const double> rotations, std::span<const double> stretches,
                                 double orientation, double strength, RigChainResult& chain) {
  const auto n = chain.bones.size();
  std::vector<const GroupIntent*> groups;
  for (const auto& id : chain.bones) {
    const auto* group = doc_.find_group(id);
    if (!group || !group->bone) { chain.problem = "The chain needs a root and an end Bone"; return; }
    groups.push_back(group);
  }
  if (n == 0 || strength <= 0 || rotations.size() != n || stretches.size() != n) return direct_chain(chain);
  // A segment's artboard angle: to the next Bone's pivot, or along the end Bone.
  const auto segment = [&](std::size_t i) -> std::optional<double> {
    const auto world = frame_.world(chain.bones[i]);
    const auto next = i + 1 < n ? frame_.world(chain.bones[i + 1]) : world;
    if (!world || !next) return std::nullopt;
    const auto from = transform_point(*world, {});
    return angle_of(sub(i + 1 < n ? transform_point(*next, {}) : transform_point(*world, {1, 0}), from));
  };
  std::vector<double> incoming(n);
  for (std::size_t i = 0; i < n; ++i) {
    const auto angle = segment(i);
    if (!angle) { chain.problem = "Rig chain has a singular parent space"; return; }
    incoming[i] = *angle;
  }
  chain.rotations.assign(n, 0);
  chain.stretches.assign(n, 1);
  for (std::size_t i = 0; i < n; ++i) {
    const auto& id = chain.bones[i];
    const auto current = segment(i);
    const auto parent = frame_.parent_world(id);
    if (!current || !parent) { chain.problem = "Rig chain has a singular parent space"; return; }
    // A turn in the artboard is the opposite turn in a mirrored parent space.
    const double sign = parent->a * parent->d - parent->b * parent->c < 0 ? -1 : 1;
    const double delta = sign * wrap(incoming[i] + orientation * strength * rotations[i] / kDegrees - *current);
    // About the pivot the parent's turn and stretch have already placed.
    frame_.prepend(id, rotation_about(transform_point(attachment_local_matrix(doc_, id), {}), delta));
    const auto* t = doc_.transform_of(id);
    chain.rotations[i] = limited(*groups[i]->bone, t ? channel_rotation(*t) : 0) + delta * kDegrees;
    chain.stretches[i] = 1 + strength * (stretches[i] - 1);
    stretch_children(*groups[i], chain.stretches[i]);
  }
  if (const auto end = frame_.world(chain.bones.back())) {
    const auto& bone = *groups.back()->bone;
    chain.tip = chain.target = transform_point(*end, {bone.length * bone.stretch * chain.stretches.back(), 0});
  }
}

void RigPoseSolver::solve_chain(const Uuid& root, const IkChainSettings& ik, double strength, RigChainResult& chain) {
  if (chain.bones.size() < 2 || chain.bones.front() != root || chain.bones.back() != ik.end_bone) {
    chain.problem = "The chain needs a root and an end Bone";
    return;
  }
  if (chain.bones.size() == 2) solve_pair(ik, strength, chain);
  else solve_even_bend(ik, strength, chain);
  if (chain.problem.empty()) follow_end(ik, strength, chain);
}

// End-rotation follow: each child Bone of the end Bone turns toward the End Target's
// world rotation plus the offset, by Follow × Strength, within its own limits.
void RigPoseSolver::follow_end(const IkChainSettings& ik, double strength, RigChainResult& chain) {
  const double share = std::clamp(ik.end_follow, 0.0, 1.0) * strength;
  const auto* end = doc_.find_group(ik.end_bone);
  const auto target = share > 0 && end ? frame_.world(ik.end_target) : std::nullopt;
  if (!target) return;
  const auto angle = [](const AffineTransform& m) { return std::atan2(m.b, m.a) * kDegrees; };
  const double goal = angle(*target) + ik.end_offset;
  for (const auto& child : end->children) {
    const auto* group = doc_.find_group(child);
    if (!group || !group->bone) continue;
    const auto world = frame_.world(child);
    const auto parent = frame_.parent_world(child);
    const auto parent_inverse = parent ? inverse(*parent) : std::nullopt;
    if (!world || !parent_inverse) continue;
    // The child's current local frame (its channel plus earlier mappings) in its parent's space.
    const auto local = compose(*parent_inverse, *world);
    const double sign = parent->a * parent->d - parent->b * parent->c < 0 ? -1 : 1;
    // In the channel's own winding, so baked keys never jump by a turn (rig::follow_rotation).
    const double base = channel_rotation(*doc_.transform_of(child));
    const auto turn = rig::follow_rotation(limit_of(*group->bone), base, angle(local), angle(*world), goal, sign, share);
    frame_.prepend(child, rotation_about(transform_point(local, {}), (turn.turned - turn.current) / kDegrees));
    chain.followers.push_back(child);
    chain.follower_rotations.push_back(turn.turned);
  }
}

// Two Bones: closed form.
void RigPoseSolver::solve_pair(const IkChainSettings& ik, double strength, RigChainResult& chain) {
  const auto& root = chain.bones.front();
  const auto* root_group = doc_.find_group(root);
  const auto* end_group = doc_.find_group(ik.end_bone);
  if (!root_group || !root_group->bone || !end_group || !end_group->bone) {
    chain.problem = "The chain needs a root and an end Bone";
    return;
  }
  const auto& bone = *root_group->bone;
  const auto& end = *end_group->bone;
  const auto parent = frame_.parent_world(root);
  const auto target_world = frame_.world(ik.end_target);
  const auto parent_inverse = parent ? inverse(*parent) : std::nullopt;
  const auto local_root = attachment_local_matrix(doc_, root);
  double mirror = 1;
  if (!parent_inverse || !target_world) { chain.problem = "Rig chain has a singular parent space"; return; }
  if (!similarity(local_root, mirror)) { chain.problem = "Chain root needs uniform scale without shear"; return; }
  const auto to_p = [&](Point world) { return transform_point(*parent_inverse, world); };
  const auto target_point = [&](const Uuid& id, AffineTransform world) {
    return to_p(transform_point(world, doc_.transform_of(id)->origin));
  };
  // P-space geometry at the Direct pose; manual stretch frames already placed the end pivot.
  const Point p0 = transform_point(local_root, {});
  const auto mid = between(root, ik.end_bone);
  const auto mid_inverse = mid ? inverse(*mid) : std::nullopt;
  if (!mid_inverse) { chain.problem = "Groups between the chain bones have a singular transform"; return; }
  const double mid_mirror = mid->a * mid->d - mid->b * mid->c < 0 ? -1 : 1;
  const auto local_end = compose(*mid, attachment_local_matrix(doc_, ik.end_bone));
  const Point elbow0 = transform_point(local_root, transform_point(local_end, {}));
  const Point tip0 = transform_point(local_root, transform_point(local_end, {end.length * end.stretch, 0}));
  const double a = length(sub(elbow0, p0)), b = length(sub(tip0, elbow0));
  const Point t = target_point(ik.end_target, *target_world);
  if (a < kEpsilon || b < kEpsilon) { chain.problem = "Chain bones need non-zero length"; return; }
  const Point to_target = sub(t, p0);
  const double d = length(to_target);
  const double gamma = d > kEpsilon ? angle_of(to_target) : angle_of(sub(elbow0, p0));
  const auto settings = ik_settings(ik);
  auto [reach, lambda] = rig::soft_reach(settings, d, a + b);
  // Stretch Distribution splits the extra length between the bones.
  double lambda_root = 1, lambda_end = 1;
  rig::two_bone_stretch(settings, a, b, lambda, lambda_root, lambda_end);
  double la = a * lambda_root, lb = b * lambda_end;
  // Bend side in P-space: Bend Target side, else the rest bend, else +1.
  double side = 1;
  if (!ik.bend_target.text().empty()) {
    if (const auto bend_world = frame_.world(ik.bend_target)) {
      const auto v = sub(target_point(ik.bend_target, *bend_world), p0);
      side = rig::bend_target_side(vec(to_target), vec(v), side);
    }
  } else {
    // A straight rest falls back to the Direct pose's bend.
    side = rig::two_bone_rest_side(end.rest.rotation, channel_rotation(*doc_.transform_of(ik.end_bone)), mirror);
  }
  if (ik.flip_bend) side = -side;
  // Squash past the bend limit: with Stretch on and a limited end bone, a target
  // closer than the limited bend can reach compresses both bones instead.
  if (const auto squash = rig::two_bone_squash(settings, limit_of(end), vec(p0), vec(elbow0), vec(tip0),
                                               channel_rotation(*doc_.transform_of(ik.end_bone)), mirror * mid_mirror,
                                               side, reach, la, lb)) {
    lambda_root *= *squash; lambda_end *= *squash; la *= *squash; lb *= *squash;
  }
  const double alpha1 = rig::two_bone_root_angle(la, lb, reach, gamma, side);
  const double w = strength;
  // Root: P-space rotation of segment 1, blended along the shortest arc, limited.
  const double root_direct = channel_rotation(*doc_.transform_of(root));
  double delta_root = w * wrap(alpha1 - angle_of(sub(elbow0, p0)));
  const double root_final = limited(bone, root_direct + delta_root * kDegrees);
  delta_root = (root_final - root_direct) / kDegrees;
  frame_.prepend(root, rotation_about(p0, delta_root));
  const double root_blend = 1 + w * (lambda_root - 1), end_blend = 1 + w * (lambda_end - 1);
  stretch_children(*root_group, root_blend);
  // End bone: aim from the actual (rotated, stretched) elbow at the solve point.
  const auto root_now = attachment_local_matrix(doc_, root);
  const auto end_now = compose(*mid, attachment_local_matrix(doc_, ik.end_bone));
  const Point elbow = transform_point(root_now, transform_point(end_now, {}));
  const Point tip = transform_point(root_now, transform_point(end_now, {end.length * end.stretch, 0}));
  const Point goal = {p0.x + std::cos(gamma) * reach, p0.y + std::sin(gamma) * reach};
  const double aim = length(sub(goal, elbow)) > kEpsilon ? angle_of(sub(goal, elbow)) : angle_of(sub(tip, elbow));
  const double delta_p = w * wrap(aim - angle_of(sub(tip, elbow)));
  const double end_direct = channel_rotation(*doc_.transform_of(ik.end_bone));
  const double end_mirror = mirror * mid_mirror;
  const double end_final = limited(end, end_direct + end_mirror * delta_p * kDegrees);
  const double delta_end = (end_final - end_direct) / kDegrees * end_mirror;
  // Rotation about the elbow in root space, mapped into the end Bone's parent space.
  frame_.prepend(ik.end_bone, compose(*mid_inverse, compose(rotation_about(transform_point(end_now, {}), mirror * delta_end), *mid)));
  stretch_children(*end_group, end_blend);
  const auto end_final_local = compose(*mid, attachment_local_matrix(doc_, ik.end_bone));
  const Point tip_final = transform_point(root_now, transform_point(end_final_local, {end.length * end.stretch * end_blend, 0}));
  chain.rotations = {root_final, end_final};
  chain.stretches = {root_blend, end_blend};
  chain.tip = transform_point(*parent, tip_final);
  chain.target = transform_point(*parent, t);
  chain.residual = length(sub(chain.tip, chain.target));
}
// Three or more Bones: every joint adds the same bend `theta` on top of its rest
// angle and limits clamp each joint, so a curled rest shape is kept. A 1-D search
// on `theta` meets the reach, then the root aims the shape at the target.
// O(bones) per probe, a few hundred probes per solve.
void RigPoseSolver::solve_even_bend(const IkChainSettings& ik, double strength, RigChainResult& chain) {
  const auto& ids = chain.bones;
  const auto n = ids.size();
  std::vector<const GroupIntent*> groups;
  for (const auto& id : ids) {
    const auto* group = doc_.find_group(id);
    if (!group || !group->bone) { chain.problem = "The chain needs a root and an end Bone"; return; }
    groups.push_back(group);
  }
  const auto bone = [&](std::size_t i) -> const BoneIntent& { return *groups[i]->bone; };
  const auto& root = ids.front();
  const auto parent = frame_.parent_world(root);
  const auto target_world = frame_.world(ik.end_target);
  const auto parent_inverse = parent ? inverse(*parent) : std::nullopt;
  double mirror = 1;
  if (!parent_inverse || !target_world) { chain.problem = "Rig chain has a singular parent space"; return; }
  if (!similarity(attachment_local_matrix(doc_, root), mirror)) {
    chain.problem = "Chain root needs uniform scale without shear";
    return;
  }
  const auto target_point = [&](const Uuid& id, AffineTransform world) {
    return transform_point(*parent_inverse, transform_point(world, doc_.transform_of(id)->origin));
  };
  // P-space (the root's parent) geometry of the Direct pose: each Bone's frame,
  // the orientation sign of the space its channel rotates in, and the joints.
  const auto frames = [&]() -> std::optional<std::vector<AffineTransform>> {
    std::vector<AffineTransform> result{attachment_local_matrix(doc_, root)};
    for (std::size_t i = 1; i < n; ++i) {
      const auto mid = between(ids[i - 1], ids[i]);
      if (!mid) return std::nullopt;
      result.push_back(compose(compose(result.back(), *mid), attachment_local_matrix(doc_, ids[i])));
    }
    return result;
  };
  const auto direct_frames = frames();
  if (!direct_frames) { chain.problem = "Groups between the chain bones have a singular transform"; return; }
  std::vector<double> sign(n, 1.0), lengths(n), direct(n), rest_turn(n, 0.0), scale(n, 1.0);
  std::vector<Point> joints(n + 1);
  for (std::size_t i = 0; i < n; ++i) {
    joints[i] = transform_point((*direct_frames)[i], {});
    direct[i] = channel_rotation(*doc_.transform_of(ids[i]));
    if (i > 0) {
      const auto space = compose((*direct_frames)[i - 1], between(ids[i - 1], ids[i]).value_or(AffineTransform{}));
      sign[i] = space.a * space.d - space.b * space.c < 0 ? -1 : 1;
    }
  }
  joints[n] = transform_point(direct_frames->back(), {bone(n - 1).length * bone(n - 1).stretch, 0});
  double rest_total = 0, direct_total = 0;
  for (std::size_t i = 0; i < n; ++i) {
    lengths[i] = length(sub(joints[i + 1], joints[i]));
    if (lengths[i] < kEpsilon) { chain.problem = "Chain bones need non-zero length"; return; }
    if (i == 0) continue;
    const double turn = wrap(angle_of(sub(joints[i + 1], joints[i])) - angle_of(sub(joints[i], joints[i - 1])));
    rest_turn[i] = wrap(turn - sign[i] * (direct[i] - bone(i).rest.rotation) / kDegrees);
    rest_total += rest_turn[i];
    direct_total += turn;
  }
  const Point t = target_point(ik.end_target, *target_world);
  const Point to_target = sub(t, joints[0]);
  const double d = length(to_target);
  const double gamma = d > kEpsilon ? angle_of(to_target) : angle_of(sub(joints[n], joints[0]));
  // Bend side in P-space: Bend Target side, else the rest bend, else the Direct bend, else +1.
  // Joints turn against `side`, so the chain bulges toward it.
  double side = 1;
  if (!ik.bend_target.empty()) {
    if (const auto bend_world = frame_.world(ik.bend_target)) {
      const auto v = sub(target_point(ik.bend_target, *bend_world), joints[0]);
      side = rig::bend_target_side(vec(to_target), vec(v), side);
    }
  } else if (std::abs(rest_total) > 1e-6) {
    side = rest_total > 0 ? -1 : 1;
  } else if (std::abs(direct_total) > 1e-6) {
    side = direct_total > 0 ? -1 : 1;
  }
  if (ik.flip_bend) side = -side;
  // The even-bend search (rig::even_bend): theta meets the reach after soft reach,
  // stretch and the squash past the joint limits.
  std::vector<rig::BoneLimit> limits;
  for (std::size_t i = 0; i < n; ++i) limits.push_back(limit_of(bone(i)));
  const rig::EvenBendChain bend_chain{lengths, rest_turn, sign, limits, scale};
  const auto bent = rig::even_bend(ik_settings(ik), bend_chain, side, d);
  const double theta = bent.theta;
  const Point solved = point_of(bent.tip);
  const double w = strength;
  chain.rotations.assign(n, 0);
  chain.stretches.assign(n, 1);
  for (std::size_t i = 0; i < n; ++i) {
    double final_rotation;
    if (i == 0) {
      // The root aims the solved shape along the target direction.
      const double delta = w * wrap(gamma - angle_of(solved) - angle_of(sub(joints[1], joints[0])));
      final_rotation = limited(bone(0), direct[0] + delta * kDegrees);
      frame_.prepend(root, rotation_about(joints[0], (final_rotation - direct[0]) / kDegrees));
    } else {
      const double channel = rig::even_bend_channel(limits[i], sign[i], side, theta);
      final_rotation = limited(bone(i), direct[i] + w * std::remainder(channel - direct[i], 360.0));
      // About the pivot the parent's rotation and stretch have already placed.
      const auto pivot = transform_point(attachment_local_matrix(doc_, ids[i]), {});
      frame_.prepend(ids[i], rotation_about(pivot, (final_rotation - direct[i]) / kDegrees));
    }
    chain.rotations[i] = final_rotation;
    chain.stretches[i] = 1 + w * (scale[i] - 1);
    stretch_children(*groups[i], chain.stretches[i]);
  }
  const auto posed = frames();
  const Point tip = posed ? transform_point(posed->back(), {bone(n - 1).length * bone(n - 1).stretch * chain.stretches.back(), 0})
                          : joints[n];
  chain.tip = transform_point(*parent, tip);
  chain.target = transform_point(*parent, t);
  chain.residual = length(sub(chain.tip, chain.target));
}
}  // namespace vecto::core
