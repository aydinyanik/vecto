// GAME-020: compiles a Game Character's constraint tags into the runtime's constraint program
// (include/vecto/application/game_character_constraints.hpp). The order is the one Vecto's
// constraint pass (src/evaluation/object_constraint_pass.cpp) solves in: Bone limits first,
// then each owner after its ancestors, each tag after its targets, top to bottom per owner.
#include "vecto/application/game_character_constraints.hpp"

#include "vecto/application/game_character_export.hpp"
#include "vecto/application/game_character_secondary_motion.hpp"  // GAME-021
#include "vecto/application/game_character_bake.hpp"  // GAME-040
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto_runtime/constraint_format.hpp"
#include "vecto_runtime_tools/character_data.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace vecto::application {
namespace {
using core::AffineTransform;
using core::ConstraintTag;
using core::Document;
using core::ObjectConstraintKind;
using core::Point;
using core::Uuid;
using Status = GameCharacterStatus;
namespace runtime = vecto_runtime;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

AffineTransform translation(Point offset) { return {1, 0, 0, 1, offset.x, offset.y}; }

std::uint32_t kind_value(runtime::ConstraintKind kind) { return static_cast<std::uint32_t>(kind); }

class Compiler final {
 public:
  Compiler(const Document& document, const Uuid& root, const std::set<std::string>& excluded, GameCharacterPlan& plan)
      : doc_(document), root_(root), excluded_(excluded), plan_(plan) {}

  void run() {
    for (std::size_t index = 0; index < plan_.nodes.size(); ++index) node_index_[plan_.nodes[index].id.text()] = index;
    for (std::size_t index = 0; index < plan_.parts.size(); ++index) part_index_[plan_.parts[index].id.text()] = index;
    for (const auto& stack : doc_.object_constraints.all()) stacks_.emplace(stack.owner, &stack);
    character_space();
    order();
    chain_bones();
    bone_limits();
    for (const auto& [owner, tag] : order_) compile(*owner, *tag);
    plan_.constraints.bone_rests.assign(plan_.nodes.size(), 0.0);
    for (std::size_t index = 0; index < plan_.nodes.size(); ++index)
      if (plan_.nodes[index].kind == GameCharacterNodeKind::bone)
        plan_.constraints.bone_rests[index] = plan_.nodes[index].bone.rest.rotation;
  }

 private:
  // --- Order: the constraint pass's dependency walk, every stack of the document -----

  void order() {
    for (const auto& stack : doc_.object_constraints.all()) (void)solve(stack.owner);
  }

  bool resolve(const Uuid& node) {
    bool complete = true;
    std::size_t depth{};
    for (auto cursor = std::optional{node}; cursor && depth < 4096; cursor = doc_.parent_of(*cursor), ++depth)
      if (stacks_.contains(*cursor)) complete &= solve(*cursor);
    return complete;
  }

  bool solve(const Uuid& owner) {
    auto& state = states_[owner];
    if (state == 2) return true;
    if (state == 1) return false;
    state = 1;
    bool complete = true;
    if (const auto parent = doc_.parent_of(owner)) complete = resolve(*parent);
    const auto* stack = stacks_.at(owner);
    for (const auto& tag : stack->tags) {
      if (!tag.enabled) continue;
      bool cyclic = false;
      if (tag.kind == ObjectConstraintKind::ik_chain) {
        for (const auto* target : {&tag.ik.end_target, &tag.ik.bend_target})
          if (!target->empty() && !resolve(*target)) cyclic = true;
      } else if (core::constraint_kind_has_targets(tag.kind)) {
        for (const auto& target : tag.targets)
          if (target.weight > 0 && !target.object.empty() && doc_.transform_of(target.object) &&
              !resolve(target.object))
            cyclic = true;
      }
      if (cyclic) {
        cyclic_.insert(tag.id.text());
        complete = false;
      }
      order_.emplace_back(stack, &tag);
    }
    states_[owner] = 2;
    return complete;
  }

  // --- Character space ------------------------------------------------------------------

  // As the conformance reference measures it: the root's rest frame without its rotation and
  // scale, so character space is the artboard translated to the root's pivot.
  void character_space() {
    const auto& root = plan_.nodes.front();
    core::TransformIntent turn;
    turn.rotation = root.rotation;
    turn.scale = {root.scale_x, root.scale_y};
    const auto world = doc_.world_matrix(root_);
    const auto inverse_turn = core::inverse(core::affine_from(turn));
    if (!world || !inverse_turn) return;
    const auto to_character = core::inverse(core::compose(core::compose(*world, translation(root.origin)), *inverse_turn));
    if (!to_character) return;
    to_character_ = *to_character;
    // World Limit ranges are artboard coordinates; character space moves them by the root's pivot.
    AffineTransform board;
    if (const auto* artboard = doc_.owning_artboard(root_)) board = core::affine_from(artboard->transform);
    if (const auto board_inverse = core::inverse(board))
      pivot_ = core::transform_point(core::compose(*board_inverse, *world), root.origin);
  }

  // --- Rows -------------------------------------------------------------------------------

  GameCharacterRow& row(const ConstraintTag& tag, const Uuid& owner, Status status, std::string reason) {
    GameCharacterRow value;
    value.id = tag.id.text();
    value.source = owner;
    value.name = tag.name.empty() ? std::string(doc_.name_of(owner)) : tag.name;
    value.feature = "Constraint";
    value.status = status;
    value.reason = std::move(reason);
    value.excluded = excluded_.contains(value.id);
    plan_.rows.push_back(std::move(value));
    return plan_.rows.back();
  }

  std::optional<std::size_t> node_of(const Uuid& id) const {
    const auto found = node_index_.find(id.text());
    return found == node_index_.end() ? std::nullopt : std::optional{found->second};
  }

  bool inside_character(const Uuid& id) const {
    std::size_t depth{};
    for (auto cursor = std::optional{id}; cursor && depth < 4096; cursor = doc_.parent_of(*cursor), ++depth)
      if (*cursor == root_) return true;
    return false;
  }

  // A target object as a plan node: a Bone or Group of the character, or an external target
  // node for an object outside it. Sets `problem` when it cannot be one.
  std::optional<std::size_t> target_node(const Uuid& object, std::string& problem) {
    if (object.empty() || !doc_.transform_of(object)) {
      problem = "Pick a target for this constraint.";
      return std::nullopt;
    }
    if (const auto node = node_of(object)) return node;
    if (inside_character(object)) {
      problem = "Its target " + in_quotes(doc_.name_of(object)) +
                " is not a Bone or Group of this character (a cutout, or left out). Target a Group or a Null.";
      return std::nullopt;
    }
    // Outside the character: an external target the game sets; it holds its rest place.
    const auto world = doc_.world_matrix(object);
    const auto* transform = doc_.transform_of(object);
    const auto frame = world ? std::optional{core::compose(core::compose(to_character_, *world), translation(transform->origin))}
                             : std::nullopt;
    const auto rest = frame ? core::decompose(*frame, {}) : std::nullopt;
    if (!rest || rest->affine) {
      problem = "Its target " + in_quotes(doc_.name_of(object)) +
                " is outside the character and skewed or scaled to zero, so a game cannot place it.";
      return std::nullopt;
    }
    GameCharacterNode node;
    node.id = object;
    node.name = std::string(doc_.name_of(object));
    node.kind = GameCharacterNodeKind::external_target;
    node.x = rest->position.x;
    node.y = rest->position.y;
    node.rotation = rest->rotation;
    node.scale_x = rest->scale.x;
    node.scale_y = rest->scale.y;
    node.origin = transform->origin;
    const auto index = plan_.nodes.size();
    node_index_[object.text()] = index;
    plan_.nodes.push_back(std::move(node));
    return index;
  }

  // --- IK chains and Bone limits ---------------------------------------------------------

  // Bones that enabled, compiled IK chains pose; their limits apply inside the solve.
  void chain_bones() {
    std::unordered_map<std::string, int> roots, owned;
    for (const auto& [stack, tag] : order_)
      if (core::constraint_kind_is_chain(tag->kind)) {
        ++roots[stack->owner.text()];
        for (const auto& bone : core::constraint_chain_bones(doc_, stack->owner, *tag)) ++owned[bone.text()];
      }
    for (const auto& [stack, tag] : order_) {
      if (tag->kind != ObjectConstraintKind::ik_chain) continue;
      std::string problem;
      const auto bones = core::constraint_chain_bones(doc_, stack->owner, *tag);
      if (roots[stack->owner.text()] > 1) problem = "This Bone already owns a chain.";
      else if (std::ranges::any_of(bones, [&](const Uuid& bone) { return owned[bone.text()] > 1; }))
        problem = "Another chain already owns these Bones.";
      else problem = core::rig_chain_route_problem(doc_, stack->owner, tag->ik);
      if (!problem.empty()) {
        chain_problems_[tag->id.text()] = problem;
        continue;
      }
      for (const auto& bone : bones) limited_by_chain_.insert(bone.text());
    }
  }

  void bone_limits() {
    for (std::size_t index = 0; index < plan_.nodes.size(); ++index) {
      const auto& node = plan_.nodes[index];
      if (node.kind != GameCharacterNodeKind::bone || !node.bone.limit || limited_by_chain_.contains(node.id.text()))
        continue;
      GameCharacterConstraint entry;
      entry.id = "bone_limit:" + node.id.text();
      entry.name = node.name;
      entry.kind = kind_value(runtime::ConstraintKind::bone_limit);
      entry.owner = index;
      plan_.constraints.program.push_back(std::move(entry));
    }
  }

  // --- Tags -------------------------------------------------------------------------------

  bool strength_fields(const ConstraintTag& tag, const Uuid& owner) const {
    const auto* layers = core::field_layers(doc_, owner);
    if (!layers || layers->empty()) return false;
    auto explicit_layers = *layers;
    for (auto& layer : explicit_layers) std::erase(layer.target_properties, std::string("*"));
    return !core::field_layers_for_target(explicit_layers, core::constraint_tag_address(tag.id, core::kConstraintStrength))
                .empty();
  }

  static std::string later(std::string_view what) {
    return std::string(what) + " export in a later version. Turn this tag off or exclude it.";
  }

  void compile(const core::ObjectConstraints& stack, const ConstraintTag& tag) {
    const auto& owner = stack.owner;
    const auto owner_node = node_of(owner);
    if (!owner_node) {
      // Tags of objects outside the character, hidden or left out are not part of it.
      if (part_index_.contains(owner.text()))
        row(tag, owner, Status::refused,
            "Constraints on a cutout export in a later version. Put the cutout in a Group and constrain the Group.");
      return;
    }
    // GAME-040: Track, Stabilize, Landmark and Attach, with the other tags of their object, are
    // sampled into node tracks per Action by the export (game_character_bake.cpp), not compiled.
    if (auto baked = game_character_baked_tag(doc_, owner, tag)) {
      auto& shown = row(tag, owner, baked->status, std::move(baked->reason));
      shown.feature = std::move(baked->feature);
      return;
    }
    using enum ObjectConstraintKind;
    std::string problem;
    switch (tag.kind) {
      case spring:
      case delay:
      case spring_chain: break;  // GAME-021: compiled below (game_character_secondary_motion.cpp)
      case poses: return;  // GAME-022: a pose set, planned by plan_game_character_controls
      case path_follow: break;  // GAME-022: compiled below (game_character_path_follow.cpp)
      default: break;
    }
    if (problem.empty() && cyclic_.contains(tag.id.text()))
      problem = "Dependency cycle: a target depends on this object. Vecto ignores this tag too; fix the cycle.";
    if (problem.empty() && strength_fields(tag, owner))
      problem = "Its Strength is driven by a Field, which exports in a later version. Key the Strength instead.";
    if (problem.empty() && *owner_node == 0 && tag.space == core::ObjectConstraintSpace::local &&
        (tag.kind == transform || tag.kind == limit))
      problem = "A local-space constraint on the Game Character Group itself has no parent in the game. "
                "Use world space or constrain a Group inside it.";
    GameCharacterConstraint entry;
    // GAME-021: Spring, Delay and Spring Chain.
    const bool secondary = core::constraint_kind_has_history(tag.kind);
    if (problem.empty() && secondary)
      problem = compile_game_character_secondary_motion(
          doc_, tag, owner, *owner_node, [this](const Uuid& id) { return node_of(id); }, plan_, entry);
    if (problem.empty() && tag.kind == path_follow)  // GAME-022
      problem = compile_game_character_path_follow(doc_, tag, *owner_node, plan_, entry);
    else if (problem.empty() && !secondary) problem = tag.kind == ik_chain ? chain(stack, tag, *owner_node, entry) : simple(tag, *owner_node, entry);
    auto& shown = row(tag, owner, problem.empty() ? Status::live : Status::refused, problem);
    if (!problem.empty() || shown.excluded) return;
    entry.id = tag.id.text();
    entry.name = shown.name;
    entry.strength = std::clamp(tag.strength, 0.0, 1.0);
    plan_.constraints.program.push_back(std::move(entry));
  }

  std::uint32_t channel_flags(const ConstraintTag& tag) const {
    const auto mask = core::constraint_written_channels(tag);
    std::uint32_t flags = 0;
    if (mask.position_x) flags |= runtime::kConstraintPositionX;
    if (mask.position_y) flags |= runtime::kConstraintPositionY;
    if (mask.rotation) flags |= runtime::kConstraintRotation;
    if (mask.scale_x) flags |= runtime::kConstraintScaleX;
    if (mask.scale_y) flags |= runtime::kConstraintScaleY;
    return flags;
  }

  std::string simple(const ConstraintTag& tag, std::size_t owner, GameCharacterConstraint& entry) {
    using enum ObjectConstraintKind;
    entry.owner = owner;
    entry.flags = channel_flags(tag);
    const bool local = tag.space == core::ObjectConstraintSpace::local && (tag.kind == transform || tag.kind == limit);
    if (local) entry.flags |= runtime::kConstraintLocal;
    const auto& s = tag.settings;
    switch (tag.kind) {
      case parent: entry.kind = kind_value(runtime::ConstraintKind::parent); break;
      case transform: entry.kind = kind_value(runtime::ConstraintKind::transform); break;
      case aim:
        entry.kind = kind_value(runtime::ConstraintKind::aim);
        entry.axis = static_cast<std::uint32_t>(s.axis);
        break;
      case distance:
        entry.kind = kind_value(runtime::ConstraintKind::distance);
        if (s.distance_mode == core::ConstraintDistanceMode::limit) entry.flags |= runtime::kConstraintDistanceLimit;
        entry.params[runtime::constraint_param::distance] = s.distance;
        entry.params[runtime::constraint_param::distance_min] = s.distance_min;
        entry.params[runtime::constraint_param::distance_max] = s.distance_max;
        break;
      case limit: {
        entry.kind = kind_value(runtime::ConstraintKind::limit);
        // World ranges are artboard coordinates; character space starts at the root's pivot.
        const double dx = local ? 0 : pivot_.x, dy = local ? 0 : pivot_.y;
        entry.params = {s.position_x_min - dx, s.position_x_max - dx, s.position_y_min - dy, s.position_y_max - dy,
                        s.rotation_min,       s.rotation_max,       s.scale_x_min,          s.scale_x_max,
                        s.scale_y_min,        s.scale_y_max,        0,                      0};
        return {};
      }
      default: return later(std::string(core::object_constraint_kind_label(tag.kind)));
    }
    const auto* owner_transform = doc_.transform_of(plan_.nodes[owner].id);
    for (const auto& target : tag.targets) {
      std::string problem;
      const auto node = target_node(target.object, problem);
      if (!node) return problem;
      GameCharacterConstraintTarget out{*node, target.weight, target.offset_position.x, target.offset_position.y,
                                        target.offset_rotation, target.offset_scale.x, target.offset_scale.y};
      if (tag.kind == parent) {
        // Vecto places the owner's pivot at target world · offset · owner pivot; the runtime's
        // nodes have their pivots at their origins.
        const auto* target_transform = doc_.transform_of(target.object);
        const auto shifted = core::compose(core::compose(translation({-target_transform->origin.x, -target_transform->origin.y}),
                                                         core::constraint_offset_matrix(target)),
                                           translation(owner_transform->origin));
        const auto pose = core::constraint_pose(shifted, {});
        out.offset_x = pose.position.x;
        out.offset_y = pose.position.y;
        out.offset_rotation = pose.rotation;
        out.offset_scale_x = pose.scale.x;
        out.offset_scale_y = pose.scale.y;
      }
      entry.targets.push_back(out);
    }
    return {};
  }

  std::string chain(const core::ObjectConstraints& stack, const ConstraintTag& tag, std::size_t owner,
                    GameCharacterConstraint& entry) {
    if (const auto found = chain_problems_.find(tag.id.text()); found != chain_problems_.end()) return found->second;
    const auto bones = core::rig_chain_bones(doc_, stack.owner, tag.ik.end_bone);
    for (std::size_t i = 0; i < bones.size(); ++i) {
      const auto node = node_of(bones[i]);
      if (!node || plan_.nodes[*node].kind != GameCharacterNodeKind::bone)
        return "A Bone of this chain is not exported. Include every Bone of the chain.";
      if (i > 0 && doc_.parent_of(bones[i]) != bones[i - 1])
        return "Groups between the chain's Bones export in a later version. Parent the Bones directly.";
      const auto* transform = doc_.transform_of(bones[i]);
      if (transform->origin.x != 0 || transform->origin.y != 0)
        return in_quotes(doc_.name_of(bones[i])) + " has a moved pivot. Reset the Bone's pivot to its joint.";
    }
    std::string problem;
    const auto end_target = target_node(tag.ik.end_target, problem);
    if (!end_target) return problem;
    std::optional<std::size_t> bend_target;
    if (!tag.ik.bend_target.empty()) {
      bend_target = target_node(tag.ik.bend_target, problem);
      if (!bend_target) return problem;
    }
    entry.kind = kind_value(runtime::ConstraintKind::ik_chain);
    entry.owner = owner;
    entry.end_bone = node_of(tag.ik.end_bone);
    entry.end_target = end_target;
    entry.bend_target = bend_target;
    if (tag.ik.stretch) entry.flags |= runtime::kConstraintStretch;
    if (tag.ik.flip_bend) entry.flags |= runtime::kConstraintFlipBend;
    const auto& ik = tag.ik;
    entry.params[runtime::constraint_param::soft_reach] = ik.soft_reach;
    entry.params[runtime::constraint_param::max_stretch] = ik.max_stretch;
    entry.params[runtime::constraint_param::stretch_distribution] = ik.stretch_distribution;
    entry.params[runtime::constraint_param::min_compression] = ik.min_compression;
    entry.params[runtime::constraint_param::end_follow] = ik.end_follow;
    entry.params[runtime::constraint_param::end_offset] = ik.end_offset;
    return {};
  }

  const Document& doc_;
  Uuid root_;
  const std::set<std::string>& excluded_;
  GameCharacterPlan& plan_;
  std::map<std::string, std::size_t> node_index_, part_index_;
  std::unordered_map<Uuid, const core::ObjectConstraints*> stacks_;
  std::unordered_map<Uuid, int> states_;  // 1 solving, 2 done
  std::vector<std::pair<const core::ObjectConstraints*, const ConstraintTag*>> order_;
  std::unordered_set<std::string> cyclic_, limited_by_chain_;
  std::unordered_map<std::string, std::string> chain_problems_;
  AffineTransform to_character_{};
  Point pivot_{};
};

}  // namespace

void plan_game_character_constraints(const Document& document, const Uuid& root, const std::set<std::string>& excluded,
                                     GameCharacterPlan& plan) {
  if (plan.nodes.empty()) return;
  Compiler(document, root, excluded, plan).run();
}

std::optional<std::size_t> game_character_constraint_track(const GameCharacterPlan& plan, std::string_view property) {
  const auto tag = core::constraint_tag_of_address(property);
  if (!tag || property != core::constraint_tag_address(*tag, core::kConstraintStrength)) return std::nullopt;
  const auto& program = plan.constraints.program;
  const auto found = std::ranges::find(program, tag->text(), &GameCharacterConstraint::id);
  return found == program.end() ? std::nullopt : std::optional{std::size_t(found - program.begin())};
}

bool disable_game_character_constraints(Document& document) {
  std::vector<core::ObjectConstraints> stacks(document.object_constraints.all().begin(),
                                              document.object_constraints.all().end());
  bool changed = false;
  for (auto& stack : stacks) {
    for (auto& tag : stack.tags) {
      changed = changed || tag.enabled;
      tag.enabled = false;
    }
    if (!document.object_constraints.set(stack.owner, std::move(stack.tags)))
      throw std::runtime_error("The constraint tags cannot be turned off for the atlas.");
  }
  // Bone limits too: the runtime applies them to the node and everything it carries.
  const std::vector<core::GroupIntent> groups = document.groups();
  for (auto group : groups) {
    if (!group.bone || !group.bone->limit) continue;
    group.bone->limit = false;
    changed = true;
    const auto id = group.id;
    if (!document.replace_group(id, std::move(group)))
      throw std::runtime_error("The Bone limits cannot be turned off for the atlas.");
  }
  return changed;
}

std::string add_game_character_constraints(const GameCharacterPlan& plan, std::string json) {
  const auto& program = plan.constraints.program;
  if (program.empty()) return json;
  runtime::tools::CharacterData data;
  std::string error;
  if (!runtime::tools::read_json(json, data, error)) throw std::runtime_error("The character JSON cannot be read: " + error);
  const auto ref = [](const std::optional<std::size_t>& index) {
    return index ? static_cast<std::uint32_t>(*index) : runtime::kNone;
  };
  for (const auto& entry : program) {
    runtime::ConstraintRecord record{};
    record.id = data.intern(entry.id);
    record.name = data.intern(entry.name);
    record.kind = entry.kind;
    record.owner = static_cast<std::uint32_t>(entry.owner);
    record.flags = entry.flags;
    record.strength = static_cast<float>(entry.strength);
    record.first_target = static_cast<std::uint32_t>(data.constraint_targets.size());
    record.target_count = static_cast<std::uint32_t>(entry.targets.size());
    record.end_bone = ref(entry.end_bone);
    record.end_target = ref(entry.end_target);
    record.bend_target = ref(entry.bend_target);
    record.axis = entry.axis;
    for (std::size_t i = 0; i < entry.params.size(); ++i) record.params[i] = static_cast<float>(entry.params[i]);
    for (const auto& target : entry.targets)
      data.constraint_targets.push_back({static_cast<std::uint32_t>(target.node), static_cast<float>(target.weight),
                                         static_cast<float>(target.offset_x), static_cast<float>(target.offset_y),
                                         static_cast<float>(target.offset_rotation),
                                         static_cast<float>(target.offset_scale_x),
                                         static_cast<float>(target.offset_scale_y)});
    data.constraints.push_back(record);
  }
  for (const double rest : plan.constraints.bone_rests) data.bone_rests.push_back(static_cast<float>(rest));
  // Strength tracks follow each Action's own tracks.
  std::vector<runtime::TrackRecord> tracks;
  std::vector<runtime::KeyRecord> keys;
  for (std::size_t a = 0; a < data.actions.size() && a < plan.actions.size(); ++a) {
    auto& action = data.actions[a];
    const auto first = static_cast<std::uint32_t>(tracks.size());
    for (std::uint32_t t = 0; t < action.track_count; ++t) {
      auto track = data.tracks[action.first_track + t];
      const auto first_key = static_cast<std::uint32_t>(keys.size());
      for (std::uint32_t k = 0; k < track.key_count; ++k) keys.push_back(data.keys[track.first_key + k]);
      track.first_key = first_key;
      tracks.push_back(track);
    }
    for (const auto& track : plan.actions[a].tracks) {
      if (!track.constraint) continue;
      runtime::TrackRecord record{runtime::kConstraintTargetKind, static_cast<std::uint32_t>(*track.constraint),
                                  runtime::kConstraintChannelStrength, static_cast<std::uint32_t>(keys.size()),
                                  static_cast<std::uint32_t>(track.keys.size())};
      for (const auto& key : track.keys) {
        runtime::KeyRecord out{static_cast<float>(key.frame), static_cast<float>(key.value), 1, 0, 0, 0, 0};
        if (key.interpolation == GameCharacterInterpolation::step) out.interpolation = 0;
        if (key.interpolation == GameCharacterInterpolation::bezier) {
          out.interpolation = 2;
          out.curve_x1 = static_cast<float>(key.cx1);
          out.curve_y1 = static_cast<float>(key.cy1);
          out.curve_x2 = static_cast<float>(key.cx2);
          out.curve_y2 = static_cast<float>(key.cy2);
        }
        keys.push_back(out);
      }
      tracks.push_back(record);
    }
    action.first_track = first;
    action.track_count = static_cast<std::uint32_t>(tracks.size()) - first;
  }
  data.tracks = std::move(tracks);
  data.keys = std::move(keys);
  return runtime::tools::write_json(data);
}

}  // namespace vecto::application
