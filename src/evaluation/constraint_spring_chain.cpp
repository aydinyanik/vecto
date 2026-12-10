#include "constraint_spring_chain.hpp"

#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto_runtime_rig/secondary_math.hpp"  // GAME-021

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {
namespace rig = vecto_runtime::rig;
constexpr double kRadians = std::numbers::pi / 180;
Point linear(const AffineTransform& m, Point v) noexcept { return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y}; }
double mix(double a, double b, double t) noexcept { return a + (b - a) * t; }
}  // namespace

SpringChainPose spring_chain_pose(const Document& sampled, std::span<const Uuid> bones, const ConstraintTag& tag) {
  SpringChainPose pose;
  if (bones.empty()) return pose;
  const auto* board = sampled.owning_artboard(bones.front());
  if (!board) return pose;
  // Document space -> simulation space: the artboard, or the root Bone's parent.
  const auto artboard = affine_from(board->transform);
  const auto parent = sampled.parent_of(bones.front());
  const auto parent_world = tag.space == ObjectConstraintSpace::local && parent ? sampled.world_matrix(*parent)
                                                                                 : std::optional{artboard};
  const auto space = parent_world ? inverse(*parent_world) : std::nullopt;
  if (!space) return pose;
  for (const auto& id : bones) {
    const auto world = sampled.world_matrix(id);
    const auto* bone = bone_of(sampled, id);
    if (!world || !bone) return {};
    const auto local = compose(*space, *world);
    pose.joints.push_back(transform_point(local, {}));
    // The Bone's rotation limit, as a bend range around its animated channel (the
    // incoming pose already holds the limit), in the orientation of its parent space.
    double low = -std::numeric_limits<double>::infinity(), high = std::numeric_limits<double>::infinity();
    if (bone->limit)
      if (const auto* transform = sampled.transform_of(id)) {
        const double lo = std::min(bone->limit_min, bone->limit_max), hi = std::max(bone->limit_min, bone->limit_max);
        double channel = transform->rotation;
        if (transform->affine)
          if (const auto parts = decompose(AffineTransform{(*transform->affine)[0], (*transform->affine)[1],
                                                           (*transform->affine)[2], (*transform->affine)[3],
                                                           (*transform->affine)[4], (*transform->affine)[5]},
                                           transform->origin))
            channel = parts->rotation;
        const double centre = (lo + hi) / 2;
        const double relative = std::clamp(centre + std::remainder(channel - bone->rest.rotation - centre, 360.0), lo, hi);
        const auto bone_parent = sampled.parent_of(id);
        const auto frame = bone_parent ? sampled.world_matrix(*bone_parent) : std::nullopt;
        const auto oriented = frame ? compose(*space, *frame) : *space;
        const double sign = oriented.a * oriented.d - oriented.b * oriented.c < 0 ? -1 : 1;
        low = sign * (lo - relative) * kRadians;
        high = sign * (hi - relative) * kRadians;
        if (low > high) std::swap(low, high);
      }
    pose.low.push_back(low);
    pose.high.push_back(high);
    if (&id == &bones.back()) {
      const double factor = sampled.rig_stretch(id).value_or(bone->stretch);
      pose.joints.push_back(transform_point(local, {bone->length * factor, 0}));
    }
  }
  const double gravity = tag.settings.gravity_angle * kRadians;
  pose.down = linear(compose(*space, artboard), {std::cos(gravity), std::sin(gravity)});
  return pose;
}

void rest_spring_chain(SpringChainState& state, const SpringChainPose& pose) {
  state.joints = state.targets = pose.joints;
  state.velocities.assign(pose.joints.size(), {});
  state.rested = !pose.joints.empty();
}

void advance_spring_chain(SpringChainState& state, const SpringChainPose& to, const ConstraintTagSettings& settings,
                          double seconds) {
  if (to.joints.size() < 2 || seconds <= 0) return;
  if (!state.rested || state.joints.size() != to.joints.size()) return rest_spring_chain(state, to);
  const auto n = to.joints.size() - 1;  // segments; joint j ends segment j - 1
  // GAME-021: the substep math is shared with the game runtime (runtime/rig secondary_math).
  rig::ChainSettings chain;
  chain.frequency_root = settings.chain_frequency_root;
  chain.frequency_tip = settings.chain_frequency_tip;
  chain.damping_root = settings.chain_damping_root;
  chain.damping_tip = settings.chain_damping_tip;
  chain.gravity_root = settings.chain_gravity_root;
  chain.gravity_tip = settings.chain_gravity_tip;
  chain.max_angle_root = settings.chain_max_angle_root;
  chain.max_angle_tip = settings.chain_max_angle_tip;
  chain.drag = settings.drag;
  chain.stretch = settings.chain_stretch;
  std::vector<rig::ChainSegment> segments(n);
  const double fastest = rig::chain_segments(chain, segments);
  const auto substeps = rig::secondary_substeps(seconds, fastest);
  const double h = seconds / substeps;
  const auto& from = state.targets;
  std::vector<rig::Vec2> p(n + 1), v(n + 1), q(n + 1), start(n + 1);
  for (std::size_t j = 0; j <= n; ++j) {
    p[j] = {state.joints[j].x, state.joints[j].y};
    v[j] = {state.velocities[j].x, state.velocities[j].y};
  }
  for (int k = 1; k <= int(substeps); ++k) {
    const double share = double(k) / substeps;
    for (std::size_t j = 0; j <= n; ++j)
      q[j] = {mix(from[j].x, to.joints[j].x, share), mix(from[j].y, to.joints[j].y, share)};
    rig::spring_chain_substep(p, v, start, q, segments, to.low, to.high, {to.down.x, to.down.y}, chain, h);
  }
  for (std::size_t j = 0; j <= n; ++j) {
    state.joints[j] = {p[j].x, p[j].y};
    state.velocities[j] = {v[j].x, v[j].y};
  }
  state.targets = to.joints;
}

void spring_chain_offsets(const SpringChainState& state, std::vector<double>& rotations, std::vector<double>& stretches) {
  rotations.clear();
  stretches.clear();
  if (!state.rested || state.joints.size() < 2 || state.targets.size() != state.joints.size()) return;
  for (std::size_t i = 0; i + 1 < state.joints.size(); ++i) {
    double rotation = 0, stretch = 1;
    const auto& joints = state.joints;
    const auto& targets = state.targets;
    rig::spring_chain_offset({joints[i].x, joints[i].y}, {joints[i + 1].x, joints[i + 1].y}, {targets[i].x, targets[i].y},
                             {targets[i + 1].x, targets[i + 1].y}, rotation, stretch);
    rotations.push_back(rotation);
    stretches.push_back(stretch);
  }
}
}  // namespace vecto::core
