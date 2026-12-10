// GAME-021: Spring, Delay and Spring Chain tags as stateful constraint entries
// (include/vecto/application/game_character_secondary_motion.hpp). Vecto steps their history
// one frame at a time from the playback start, on rig::secondary_substeps substeps; the game
// steps rig::secondary_step_rate forward. A tag is Live only where both take the same step at
// the artboard's frame rate, so a game running at that frame rate reproduces Vecto's motion.
#include "vecto/application/game_character_secondary_motion.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto_runtime/constraint_stateful.hpp"
#include "vecto_runtime_rig/secondary_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

namespace vecto::application {
namespace {
using core::ConstraintTag;
using core::Document;
using core::ObjectConstraintKind;
using core::Uuid;
namespace runtime = vecto_runtime;
namespace rig = vecto_runtime::rig;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

std::string number_text(double value) {
  char buffer[32];
  std::snprintf(buffer, sizeof buffer, "%g", value);
  return buffer;
}

std::uint32_t kind_value(runtime::ConstraintKind kind) { return static_cast<std::uint32_t>(kind); }

std::uint32_t channel_flags(const ConstraintTag& tag) {
  const auto mask = core::constraint_written_channels(tag);
  std::uint32_t flags = 0;
  if (mask.position_x) flags |= runtime::kConstraintPositionX;
  if (mask.position_y) flags |= runtime::kConstraintPositionY;
  if (mask.rotation) flags |= runtime::kConstraintRotation;
  if (mask.scale_x) flags |= runtime::kConstraintScaleX;
  if (mask.scale_y) flags |= runtime::kConstraintScaleY;
  return flags;
}

rig::ChainSettings chain_settings(const core::ConstraintTagSettings& settings) {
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
  return chain;
}

// Whether `tag` on `owner` moves with another history tag: one above it in its own stack, on
// an ancestor, or a Spring Chain posing the owner or an ancestor. Vecto's Delay reads its
// incoming pose without those results; the program's order would give it them.
bool below_history(const Document& document, const Uuid& owner, const ConstraintTag& tag) {
  std::vector<Uuid> line;
  std::size_t depth{};
  for (auto cursor = std::optional{owner}; cursor && depth < 4096; cursor = document.parent_of(*cursor), ++depth)
    line.push_back(*cursor);
  for (const auto& stack : document.object_constraints.all()) {
    for (const auto& other : stack.tags) {
      if (&other == &tag) break;
      if (!other.enabled || !core::constraint_kind_has_history(other.kind)) continue;
      if (std::ranges::find(line, stack.owner) != line.end()) return true;
      if (other.kind != ObjectConstraintKind::spring_chain) continue;
      for (const auto& bone : core::constraint_chain_bones(document, stack.owner, other))
        if (std::ranges::find(line, bone) != line.end()) return true;
    }
  }
  return false;
}

// The step Vecto takes for `omega` at the owner's artboard frame rate, against the game's.
std::string step_problem(const Document& document, const Uuid& owner, double omega) {
  const auto* board = document.owning_artboard(owner);
  const double fps = board ? board->timeline.fps : document.timeline().fps;
  if (!(fps > 0)) return "The artboard has no frame rate.";
  const double vecto_rate = rig::secondary_substeps(1 / fps, omega) * fps;
  const double game_rate = rig::secondary_step_rate(omega);
  if (std::abs(vecto_rate - game_rate) <= 1e-6 * game_rate) return {};
  return "At " + number_text(fps) + " fps Vecto steps this tag every 1/" + number_text(vecto_rate) +
         " s and a game every 1/" + number_text(game_rate) +
         " s, so the motion would differ. Use a frame rate that divides 240 (24, 30 or 60 fps) and a Frequency of "
         "at most 9.5 Hz.";
}

std::string chain(const Document& document, const ConstraintTag& tag, const Uuid& owner,
                  const std::function<std::optional<std::size_t>(const Uuid&)>& node_of, const GameCharacterPlan& plan,
                  GameCharacterConstraint& entry) {
  const auto bones = core::constraint_chain_bones(document, owner, tag);
  if (bones.empty() || bones.front() != owner) return "The chain needs a root and an end Bone.";
  for (std::size_t i = 0; i < bones.size(); ++i) {
    const auto node = node_of(bones[i]);
    if (!node || plan.nodes[*node].kind != GameCharacterNodeKind::bone)
      return "A Bone of this chain is not exported. Include every Bone of the chain.";
    if (i > 0 && document.parent_of(bones[i]) != bones[i - 1])
      return "Groups between the chain's Bones export in a later version. Parent the Bones directly.";
    const auto* transform = document.transform_of(bones[i]);
    if (!transform || transform->origin.x != 0 || transform->origin.y != 0)
      return in_quotes(document.name_of(bones[i])) + " has a moved pivot. Reset the Bone's pivot to its joint.";
  }
  // A Bone belongs to at most one IK Chain or Spring Chain.
  for (const auto& stack : document.object_constraints.all())
    for (const auto& other : stack.tags) {
      if (&other == &tag || !other.enabled || !core::constraint_kind_is_chain(other.kind)) continue;
      for (const auto& bone : core::constraint_chain_bones(document, stack.owner, other))
        if (std::ranges::find(bones, bone) != bones.end()) return "Another chain already owns these Bones.";
    }
  std::vector<rig::ChainSegment> segments(bones.size());
  const double fastest = rig::chain_segments(chain_settings(tag.settings), segments);
  if (auto problem = step_problem(document, owner, fastest); !problem.empty()) return problem;
  const auto& s = tag.settings;
  entry.kind = kind_value(runtime::ConstraintKind::spring_chain);
  entry.end_bone = node_of(bones.back());
  if (tag.space == core::ObjectConstraintSpace::local) entry.flags |= runtime::kConstraintLocal;
  namespace p = runtime::stateful_param;
  entry.params[p::frequency_root] = s.chain_frequency_root;
  entry.params[p::frequency_tip] = s.chain_frequency_tip;
  entry.params[p::damping_root] = s.chain_damping_root;
  entry.params[p::damping_tip] = s.chain_damping_tip;
  entry.params[p::gravity_root] = s.chain_gravity_root;
  entry.params[p::gravity_tip] = s.chain_gravity_tip;
  entry.params[p::max_angle_root] = s.chain_max_angle_root;
  entry.params[p::max_angle_tip] = s.chain_max_angle_tip;
  entry.params[p::gravity_angle] = s.gravity_angle;
  entry.params[p::drag] = s.drag;
  entry.params[p::stretch] = s.chain_stretch;
  entry.params[p::pre_roll] = s.pre_roll;
  return {};
}
}  // namespace

std::string compile_game_character_secondary_motion(
    const Document& document, const ConstraintTag& tag, const Uuid& owner, std::size_t owner_node,
    const std::function<std::optional<std::size_t>(const Uuid&)>& node_of, const GameCharacterPlan& plan,
    GameCharacterConstraint& entry) {
  if (tag.settings.loop && tag.kind != ObjectConstraintKind::delay)
    return "Loop on a Spring or Spring Chain exports in a later version. Turn Loop off: in a game the motion "
           "starts at rest, after the Pre-roll.";
  if (tag.kind == ObjectConstraintKind::delay && below_history(document, owner, tag))
    return "A Delay that moves with another Spring, Delay or Spring Chain exports in a later version. Move it out "
           "from under the other tag.";
  entry.owner = owner_node;
  namespace p = runtime::stateful_param;
  switch (tag.kind) {
    case ObjectConstraintKind::spring: {
      if (auto problem = step_problem(document, owner, 2 * std::numbers::pi * tag.settings.frequency); !problem.empty())
        return problem;
      entry.kind = kind_value(runtime::ConstraintKind::spring);
      entry.flags = channel_flags(tag);
      entry.params[p::frequency] = tag.settings.frequency;
      entry.params[p::damping] = tag.settings.damping;
      entry.params[p::max_distance] = tag.settings.max_distance;
      entry.params[p::max_angle] = tag.settings.max_angle;
      return {};
    }
    case ObjectConstraintKind::delay:
      entry.kind = kind_value(runtime::ConstraintKind::delay);
      entry.flags = channel_flags(tag);
      entry.params[p::delay] = tag.settings.delay;
      return {};
    default:
      return chain(document, tag, owner, node_of, plan, entry);
  }
}

}  // namespace vecto::application
