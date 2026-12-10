// GAME-020: validation of the constraint program, chunk CNST (runtime/spec/format.md,
// section "Constraints"), and names of its enumerations.

#include "constraint_validate.hpp"

#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime/constraint_stateful.hpp"  // GAME-021
#include "vecto_runtime/controls_format.hpp"  // GAME-022

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime {

std::string_view constraint_kind_name(ConstraintKind kind) noexcept {
  switch (kind) {
    case ConstraintKind::bone_limit:
      return "bone_limit";
    case ConstraintKind::parent:
      return "parent";
    case ConstraintKind::transform:
      return "transform";
    case ConstraintKind::ik_chain:
      return "ik_chain";
    case ConstraintKind::aim:
      return "aim";
    case ConstraintKind::limit:
      return "limit";
    case ConstraintKind::distance:
      return "distance";
    // GAME-021: the stateful kinds.
    case ConstraintKind::spring:
      return "spring";
    case ConstraintKind::delay:
      return "delay";
    case ConstraintKind::spring_chain:
      return "spring_chain";
  }
  // GAME-022: Path Follow (controls_format.hpp).
  if (static_cast<std::uint32_t>(kind) == kConstraintKindPathFollow) {
    return "path_follow";
  }
  return {};
}

std::string_view constraint_axis_name(std::uint32_t axis) noexcept {
  switch (axis) {
    case 0:
      return "x_positive";
    case 1:
      return "x_negative";
    case 2:
      return "y_positive";
    case 3:
      return "y_negative";
    default:
      return {};
  }
}

namespace {

class ConstraintValidator final {
 public:
  ConstraintValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    const std::uint32_t count = character_.constraint_count();
    if (count > 0 && (character_.required_features() & feature::constraints) == 0) {
      return fail("the file holds constraints but does not list feature constraints in required_features");
    }
    if (character_.has_constraint_chunk() && character_.bone_rest_count() != character_.node_count()) {
      return fail("CNST must hold one bone rest rotation per node");
    }
    for (std::uint32_t node = 0; node < character_.bone_rest_count(); ++node) {
      const float rest = character_.bone_rest(node);
      if (!std::isfinite(rest)) {
        return fail("CNST: the bone rest rotation of node " + std::to_string(node) + " is not finite");
      }
      if (!is_bone(node) && std::bit_cast<std::uint32_t>(rest) != 0) {
        return fail("CNST: the rest rotation of node " + std::to_string(node) + ", not a bone, must be 0");
      }
    }
    std::vector<std::string_view> ids;
    std::uint32_t next_target = 0;
    for (std::uint32_t index = 0; index < count; ++index) {
      const ConstraintRecord record = character_.constraint(index);
      if (!entry(index, record, next_target)) {
        return false;
      }
      ids.push_back(character_.string(record.id));
      next_target += record.target_count;
    }
    if (next_target != character_.constraint_target_count()) {
      return fail("CNST holds target records that no constraint uses");
    }
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end()) {
      return fail("two constraints share an id");
    }
    return tracks();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  bool node_ref(std::uint32_t value) const noexcept {
    return value < character_.node_count();
  }

  bool is_bone(std::uint32_t node) const noexcept {
    return character_.node(node).kind == static_cast<std::uint32_t>(NodeKind::bone);
  }

  // Whether `node` is `ancestor` or lies below it.
  bool inside(std::uint32_t node, std::uint32_t ancestor) const noexcept {
    for (std::uint32_t at = node; at != kNone; at = character_.node(at).parent) {
      if (at == ancestor) {
        return true;
      }
    }
    return false;
  }

  bool entry(std::uint32_t index, const ConstraintRecord& record, std::uint32_t next_target) {
    std::string where = "constraint " + std::to_string(index);
    if (record.name < character_.string_count()) {
      where += " '" + std::string(character_.string(record.name)) + "'";
    }
    if (record.id >= character_.string_count() || character_.string(record.id).empty() ||
        record.name >= character_.string_count() || character_.string(record.name).empty()) {
      return fail(where + ": id and name must be non-empty strings");
    }
    // GAME-021: Spring, Delay and Spring Chain (constraint_stateful.cpp).
    if (is_stateful_constraint(record.kind)) {
      if (!node_ref(record.owner) || record.first_target != next_target ||
          !(record.strength >= 0 && record.strength <= 1) ||
          !std::all_of(std::begin(record.params), std::end(record.params),
                       [](float value) { return std::isfinite(value); })) {
        return fail(where + ": needs a valid owner, a strength in [0, 1], finite params and no targets");
      }
      const std::string problem = stateful_constraint_problem(character_, record);
      return problem.empty() || fail(where + ": " + problem);
    }
    if (record.kind >= kConstraintKindCount && record.kind != kConstraintKindPathFollow) {  // GAME-022
      return fail(where + ": kind is not a known value");
    }
    if (!node_ref(record.owner)) {
      return fail(where + ": owner is not a valid node index");
    }
    if ((record.flags & ~kConstraintFlagMask) != 0) {
      return fail(where + ": flags hold unknown bits");
    }
    if (!(record.strength >= 0 && record.strength <= 1)) {
      return fail(where + ": strength must lie in [0, 1]");
    }
    for (const float value : record.params) {
      if (!std::isfinite(value)) {
        return fail(where + ": params must be finite");
      }
    }
    if (record.first_target != next_target ||
        static_cast<std::uint64_t>(record.first_target) + record.target_count > character_.constraint_target_count()) {
      return fail(where + ": targets must be the next unused target records");
    }
    const auto kind = static_cast<ConstraintKind>(record.kind);
    const bool chain = kind == ConstraintKind::ik_chain;
    if (!chain && (record.end_bone != kNone || record.end_target != kNone || record.bend_target != kNone)) {
      return fail(where + ": only an IK Chain names an end Bone and targets");
    }
    const bool axis_kind = kind == ConstraintKind::aim || record.kind == kConstraintKindPathFollow;  // GAME-022
    if (!axis_kind ? record.axis != 0 : record.axis > 3) {
      return fail(where + ": axis is not valid for this kind");
    }
    const bool targeted = kind != ConstraintKind::bone_limit && kind != ConstraintKind::limit && !chain;
    if (targeted ? record.target_count == 0 : record.target_count != 0) {
      return fail(where + (targeted ? ": needs at least one target" : ": takes no target records"));
    }
    for (std::uint32_t target = 0; target < record.target_count; ++target) {
      if (!target_record(where, record, character_.constraint_target(record.first_target + target))) {
        return false;
      }
    }
    switch (kind) {
      case ConstraintKind::bone_limit:
        if (!is_bone(record.owner) || (character_.node(record.owner).flags & kNodeFlagLimit) == 0) {
          return fail(where + ": a bone limit belongs to a bone with its limit on");
        }
        return true;
      case ConstraintKind::ik_chain:
        return ik_chain(where, record);
      case ConstraintKind::distance: {
        const float* p = record.params;
        if (p[constraint_param::distance] < 0 || p[constraint_param::distance_min] < 0 ||
            p[constraint_param::distance_max] < 0) {
          return fail(where + ": distances must not be negative");
        }
        return true;
      }
      default:
        return true;
    }
  }

  bool target_record(const std::string& where, const ConstraintRecord& record, const ConstraintTargetRecord& target) {
    if (!node_ref(target.node)) {
      return fail(where + ": a target is not a valid node index");
    }
    if (inside(target.node, record.owner)) {
      return fail(where + ": a target lies inside its owner");
    }
    if (!(target.weight >= 0 && target.weight <= 1000) || !std::isfinite(target.offset_x) ||
        !std::isfinite(target.offset_y) || !std::isfinite(target.offset_rotation) ||
        !std::isfinite(target.offset_scale_x) || !std::isfinite(target.offset_scale_y)) {
      return fail(where + ": a target's weight must lie in [0, 1000] and its offsets must be finite");
    }
    return true;
  }

  bool ik_chain(const std::string& where, const ConstraintRecord& record) {
    if (!is_bone(record.owner) || !node_ref(record.end_bone) || !node_ref(record.end_target) ||
        (record.bend_target != kNone && !node_ref(record.bend_target))) {
      return fail(where + ": an IK Chain needs a root bone, an end bone and an end target");
    }
    std::uint32_t bones = 1;
    std::uint32_t at = record.end_bone;
    for (; at != record.owner; at = character_.node(at).parent, ++bones) {
      if (at == kNone || !is_bone(at) || bones > 64) {
        return fail(where + ": the end bone must lie below the root through bones only, at most 64 bones");
      }
    }
    if (bones < 2) {
      return fail(where + ": the end bone must lie below the root bone");
    }
    if (inside(record.end_target, record.owner) ||
        (record.bend_target != kNone && inside(record.bend_target, record.owner))) {
      return fail(where + ": the targets must not lie inside the chain");
    }
    const float* p = record.params;
    if (!(p[constraint_param::soft_reach] >= 0 && p[constraint_param::soft_reach] <= 1) ||
        !(p[constraint_param::max_stretch] >= 1 && p[constraint_param::max_stretch] <= 100) ||
        !(p[constraint_param::stretch_distribution] >= -1 && p[constraint_param::stretch_distribution] <= 1) ||
        !(p[constraint_param::min_compression] >= 0.05f && p[constraint_param::min_compression] <= 1) ||
        !(p[constraint_param::end_follow] >= 0 && p[constraint_param::end_follow] <= 1)) {
      return fail(where + ": an IK Chain setting is out of range");
    }
    for (std::uint32_t index = constraint_param::end_offset + 1; index < kConstraintParamCount; ++index) {
      if (p[index] != 0) {
        return fail(where + ": unused params must be 0");
      }
    }
    return true;
  }

  // Strength tracks: their keys lie in [0, 1].
  bool tracks() {
    for (std::uint32_t index = 0; index < character_.track_count(); ++index) {
      const TrackRecord track = character_.track(index);
      if (track.target_kind != kConstraintTargetKind) {
        continue;
      }
      if (track.channel == kConstraintChannelProgress) {
        continue;  // GAME-022: Path Follow progress keys hold any number
      }
      for (std::uint32_t key = 0; key < track.key_count; ++key) {
        const float value = character_.key(track.first_key + key).value;
        if (!(value >= 0 && value <= 1)) {
          return fail("track " + std::to_string(index) + ": strength keys must lie in [0, 1]");
        }
      }
    }
    return true;
  }

  const Character& character_;
  LoadStatus& status_;
};

}  // namespace

bool valid_constraint_track(const Character& character, const TrackRecord& track) noexcept {
  // GAME-022: a Path Follow entry also has a progress track.
  if (track.target < character.constraint_count() && track.channel == kConstraintChannelProgress) {
    return character.constraint(track.target).kind == kConstraintKindPathFollow;
  }
  return track.target < character.constraint_count() && track.channel == kConstraintChannelStrength;
}

bool validate_constraints(const Character& character, LoadStatus& status) {
  return ConstraintValidator(character, status).run();
}

}  // namespace vecto_runtime
