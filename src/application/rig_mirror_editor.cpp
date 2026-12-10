// Mirror Rig (DrawingLayerCommands::mirror_rig; rigging Stage 11a): a mirrored copy of
// the selected rig parts, with side names, constraints, poses, keys and bindings.
#include "vecto/core/drawing_layer_commands.hpp"

#include "rig_rebind.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rig_mirror.hpp"
#include "vecto/core/rig_symmetry.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }

struct Mirrored final {
  Uuid original, copy;
  RigReflection reflection;  // in the node's parent space
  bool frame{};
};

std::string_view paired_channel(std::string_view property) {
  return property == kTransformPositionX ? kTransformPositionY : property == kTransformPositionY ? kTransformPositionX : "";
}
// A transform channel of `owner` at `frame`: its enabled track, else the authored value.
double channel_at(const Document& document, const Uuid& owner, std::string_view property, double frame) {
  if (const auto* track = document.find_container_animation_track(owner, std::string(property)); track && track->enabled)
    if (const auto value = sample_track(*track, frame); value && std::holds_alternative<double>(*value))
      return std::get<double>(*value);
  const auto base = animation_base_value(document, owner, property);
  return base && std::holds_alternative<double>(*base) ? std::get<double>(*base) : 0.0;
}

}  // namespace

ActionResult DrawingLayerCommands::mirror_rig(RigMirrorAxis axis) {
  if (editor_.session_.transaction) return failure("Finish the active edit before mirroring");
  const auto& doc = editor_.session_.document;
  const auto roots = doc.hierarchy_roots(editor_.session_.selection.ordered);
  if (roots.empty() || std::ranges::any_of(roots, [&](const Uuid& id) { return !doc.transform_of(id) || doc.find_artboard(id); }))
    return failure("Select the rig parts to mirror: Bones, controls and their artwork");
  // The body: the first selected part's group parent (bound artwork often sits at the
  // artboard's top level while its Bones hang from the body).
  const auto with_group = std::ranges::find_if(roots, [&](const Uuid& id) {
    const auto above = doc.parent_of(id);
    return above && doc.find_group(*above);
  });
  const auto parent = doc.parent_of(with_group != roots.end() ? *with_group : roots.front());
  const auto* board = doc.owning_artboard(roots.front());
  if (!board || std::ranges::any_of(roots, [&](const Uuid& id) { return doc.owning_artboard(id) != board; }))
    return failure("Mirror parts of one artboard");
  const auto& shown = editor_.session.displayed_document();
  const auto board_matrix = affine_from(board->transform);
  // A root's parent space: its group's world, else the artboard's.
  const auto parent_space = [&](const Uuid& id) -> std::optional<AffineTransform> {
    const auto above = shown.parent_of(id);
    return above && shown.find_group(*above) ? shown.world_matrix(*above) : std::optional{board_matrix};
  };
  const bool group_parent = parent && shown.find_group(*parent);
  const auto parent_world = parent_space(with_group != roots.end() ? *with_group : roots.front());
  if (!parent_world) return failure("The parent has no world transform");
  // The mirror line: through the parent's pivot (the body's centre) or the selection's centre.
  Point centre{};
  if (axis == RigMirrorAxis::selection) {
    double low = 1e300, high = -1e300, y = 0;
    for (const auto& root : roots) {
      const auto world = shown.world_matrix(root);
      if (!world) return failure("A selected part has no world transform");
      const auto pivot = transform_point(*world, shown.transform_of(root)->origin);
      low = std::min(low, pivot.x);
      high = std::max(high, pivot.x);
      y += pivot.y / double(roots.size());
    }
    centre = {(low + high) / 2, y};
  } else if (group_parent) {
    centre = transform_point(*parent_world, shown.transform_of(*parent)->origin);
  } else {
    centre = transform_point(board_matrix, {board->width / 2, board->height / 2});
  }

  // Copies after the last selected root, under the same parent.
  auto candidate = doc;
  const auto* siblings = doc.children_of(parent ? *parent : board->id);
  std::size_t index = 0;
  if (siblings)
    for (std::size_t i = 0; i < siblings->size(); ++i)
      if (std::ranges::find(roots, (*siblings)[i]) != roots.end()) index = i + 1;
  std::string error;
  const auto created = candidate.hierarchy.duplicate_hierarchy(
      roots, {board->id, group_parent ? parent : std::nullopt, index}, &error);
  if (created.size() != roots.size()) return failure(error.empty() ? "The rig parts could not be copied" : error);
  // One copy keeps internal references (bindings, constraints) on the copies; each copy
  // then returns beside its original, keeping its local values.
  for (std::size_t i = 0; i < roots.size(); ++i) {
    const auto above = doc.parent_of(roots[i]);
    if (above == parent) continue;
    // After the original in the candidate, whose rows earlier moves already changed.
    const auto* row = candidate.children_of(above ? *above : board->id);
    const auto at = row ? std::size_t(std::ranges::find(*row, roots[i]) - row->begin()) + 1 : 0;
    const bool group = above && doc.find_group(*above);
    if (!candidate.hierarchy.move_hierarchy({created[i]}, {board->id, group ? above : std::nullopt, at}, false))
      return failure("A mirrored part could not be placed beside its original");
    // Copying under the body kept the world placement; beside the original it is the original's.
    if (auto* transform = candidate.mutable_transform(created[i])) *transform = *doc.transform_of(roots[i]);
  }
  // Pair originals with copies (the copy keeps the hierarchy's order). Contents of leaf
  // artwork keep their own transforms: the leaf's flip carries them.
  std::vector<Mirrored> pairs;
  std::unordered_map<Uuid, Uuid> copy_of;
  const auto pair = [&](auto&& self, const Uuid& original, const Uuid& copy, const RigReflection& reflection) -> void {
    const bool frame = rig_mirror_frame(doc, original);
    pairs.push_back({original, copy, reflection, frame});
    copy_of.emplace(original, copy);
    const auto* from = doc.children_of(original);
    const auto* to = candidate.children_of(copy);
    if (!from || !to || from->size() != to->size()) return;
    for (std::size_t i = 0; i < from->size(); ++i) {
      if (frame) self(self, (*from)[i], (*to)[i], kRigChildReflection);
      else copy_of.emplace((*from)[i], (*to)[i]);
    }
  };
  for (std::size_t i = 0; i < roots.size(); ++i) {
    const auto space = parent_space(roots[i]);
    const auto reflection = space ? parent_reflection(*space, centre) : std::nullopt;
    if (!reflection) return failure("A selected part's parent transform is singular");
    pair(pair, roots[i], created[i], *reflection);
  }

  for (const auto& node : pairs) {
    // Side names, transforms, Bone rest and limits.
    if (const auto* object = candidate.object_of(node.copy)) {
      auto name = mirrored_side_name(object->name);
      if (name == object->name) name += " Mirror";
      (void)candidate.rename_node(node.copy, std::move(name));
    }
    if (auto* transform = candidate.mutable_transform(node.copy)) mirror_transform(*transform, node.reflection, node.frame);
    if (auto* group = candidate.mutable_find<GroupIntent>(node.copy); group && group->bone) {
      auto& bone = *group->bone;
      bone.rest.position = reflect_point(node.reflection, bone.rest.position);
      bone.rest.rotation = 2 * node.reflection.angle - bone.rest.rotation;
      // A pose held by Setup Mode is an offset: it mirrors as a direction.
      const auto origin = reflect_point(node.reflection, Point{});
      const auto held = reflect_point(node.reflection, bone.held_pose.position);
      bone.held_pose.position = {held.x - origin.x, held.y - origin.y};
      bone.held_pose.rotation = -bone.held_pose.rotation;
      const double low = bone.limit_min, high = bone.limit_max;
      bone.limit_min = -high;
      bone.limit_max = -low;
    }
  }
  // Keys of the mirrored transform channels, sampled against the original's pair channel.
  for (auto& track : candidate.mutable_animation_tracks()) {
    const auto found = std::ranges::find(pairs, track.owner, &Mirrored::copy);
    if (found == pairs.end()) continue;
    // Keyed Bone limits, IK End Offsets and Spring Chain gravity mirror as their base values below.
    if (rig_mirrored_setting(track.property)) {
      for (auto& key : track.keys) mirror_setting_key(key, track.property);
      if (track.property == "bone.limit.min") track.property = "bone.limit.max";
      else if (track.property == "bone.limit.max") track.property = "bone.limit.min";
      continue;
    }
    if (!rig_mirrored_channel(track.property)) continue;
    const auto other = paired_channel(track.property);
    for (auto& key : track.keys)
      mirror_transform_key(key, track.property, other.empty() ? 0.0 : channel_at(doc, found->original, other, key.frame),
                           found->reflection, found->frame);
  }
  // Constraint tags on the copies: Parent offsets hold the mirrored solved pose, IK end
  // offsets and Spring Chain gravity turn with the mirror.
  const auto& states = editor_.frame.constraint_tags();
  // Reflection across the world-vertical line through `centre`.
  const AffineTransform world_mirror{-1, 0, 0, 1, 2 * centre.x, 0};
  for (const auto& node : pairs) {
    const auto* source = doc.object_constraints.find(node.original);
    const auto* copied = candidate.object_constraints.find(node.copy);
    if (!source || !copied || source->tags.size() != copied->tags.size()) continue;
    auto tags = copied->tags;
    for (std::size_t t = 0; t < tags.size(); ++t) {
      auto& tag = tags[t];
      tag.ik.end_offset = -tag.ik.end_offset;
      if (tag.kind == ObjectConstraintKind::spring_chain)
        tag.settings.gravity_angle = std::remainder(180 - tag.settings.gravity_angle, 360.0);
      const auto* state = constraint_tag_state(states, source->tags[t].id);
      if (tag.kind != ObjectConstraintKind::parent || !state) continue;
      for (auto& target : tag.targets) {
        if (target.object.empty()) continue;
        // The copy's target is mirrored when it was copied; an outside target stays.
        const auto original = std::ranges::find_if(copy_of, [&](const auto& entry) { return entry.second == target.object; });
        const auto source_world = original != copy_of.end() ? shown.world_matrix(original->first) : std::nullopt;
        const auto target_world = original == copy_of.end() ? shown.world_matrix(target.object)
            : source_world ? std::optional{compose(world_mirror, compose(*source_world,
                                                   rig_mirror_frame(doc, original->first) ? AffineTransform{1, 0, 0, -1, 0, 0}
                                                                                          : AffineTransform{}))}
            : std::nullopt;
        const auto owner_world = compose(world_mirror, compose(state->solved, node.frame ? AffineTransform{1, 0, 0, -1, 0, 0}
                                                                                          : AffineTransform{}));
        const auto inverse_target = target_world ? inverse(*target_world) : std::nullopt;
        if (inverse_target) set_parent_offset(target, compose(*inverse_target, owner_world));
      }
    }
    if (!candidate.object_constraints.set(node.copy, std::move(tags))) return failure("A mirrored constraint is invalid");
  }
  // Poses on the copies: Neutral and pose values of transform channels mirror like keys.
  for (const auto& node : pairs) {
    const auto* copied = candidate.object_constraints.find(node.copy);
    if (!copied) continue;
    auto tags = copied->tags;
    bool changed = false;
    for (auto& tag : tags) {
      if (tag.kind != ObjectConstraintKind::poses) continue;
      // Positions mirror as X/Y pairs: a pose without one channel holds Neutral's, and a
      // reflection that mixes X and Y can change the channel it lacked.
      const auto unmirrored = tag.poses.neutral;
      const auto find = [](const std::vector<RigPoseValue>& list, const Uuid& owner, std::string_view property) {
        const auto found = std::ranges::find_if(list, [&](const RigPoseValue& entry) {
          return entry.owner == owner && entry.property == property;
        });
        return found != list.end() && std::holds_alternative<double>(found->value) ? std::optional{std::get<double>(found->value)}
                                                                                    : std::nullopt;
      };
      const auto mirror_values = [&](std::vector<RigPoseValue>& values, bool pose) {
        const auto source = values;
        std::vector<Uuid> positioned;
        for (std::size_t i = 0; i < values.size(); ++i) {
          const auto owner = std::ranges::find(pairs, source[i].owner, &Mirrored::copy);
          const auto* number = std::get_if<double>(&source[i].value);
          if (owner == pairs.end() || !number || !rig_mirrored_channel(source[i].property)) continue;
          if (!paired_channel(source[i].property).empty()) {
            if (std::ranges::find(positioned, source[i].owner) == positioned.end()) positioned.push_back(source[i].owner);
            continue;
          }
          values[i].value = mirror_transform_channel(source[i].property, *number, 0.0, owner->reflection, owner->frame);
          changed = true;
        }
        for (const auto& id : positioned) {
          const auto owner = std::ranges::find(pairs, id, &Mirrored::copy);
          const auto channel = [&](std::string_view property) {
            if (const auto value = find(source, id, property)) return *value;
            if (const auto value = find(unmirrored, id, property)) return *value;
            return channel_at(doc, owner->original, property, editor_.timeline_.current_frame);
          };
          const auto point = reflect_point(owner->reflection, {channel(kTransformPositionX), channel(kTransformPositionY)});
          for (const auto& [property, value] : {std::pair{kTransformPositionX, point.x}, std::pair{kTransformPositionY, point.y}}) {
            const auto at = std::ranges::find_if(values, [&](const RigPoseValue& entry) {
              return entry.owner == id && entry.property == property;
            });
            if (at != values.end()) at->value = value;
            else if (pose && rig_pose_value_differs(value, find(tag.poses.neutral, id, property).value_or(value)))
              values.push_back({id, std::string(property), value});
          }
          changed = true;
        }
      };
      mirror_values(tag.poses.neutral, false);
      for (auto& pose : tag.poses.poses) mirror_values(pose.values, true);
    }
    if (changed && !candidate.object_constraints.set(node.copy, std::move(tags)))
      return failure("A mirrored Poses tag is invalid");
  }
  // Bindings on the copies capture the mirrored bind pose (painted weights stay).
  std::vector<Uuid> bindings;
  for (const auto& [original, copy] : copy_of)
    if (const auto* bend = candidate.find_bend(copy); bend && bend->kind == DeformerKind::rig_binding) bindings.push_back(copy);
  if (!bindings.empty()) {
    RectangleEvaluator evaluator;
    (void)evaluator.evaluate_frame(candidate, editor_.timeline_.current_frame, board->id);
    if (const auto* sampled = evaluator.frame_document())
      if (auto problem = recapture_rig_bindings(candidate, *sampled, editor_.evaluation_.evaluator(),
                                                    editor_.timeline_.current_frame, bindings);
          !problem.empty())
        return failure("Mirrored binding: " + problem);
  }
  // Live symmetry (Stage 11d): each copy pairs with its original; contents of mirrored
  // leaf artwork pair as carried.
  std::unordered_set<Uuid> mirrored;
  for (const auto& node : pairs) {
    mirrored.insert(node.original);
    (void)candidate.rig_symmetry.pair({node.original, node.copy, RigSymmetryKind::mirror, node.reflection});
  }
  for (const auto& [original, copy] : copy_of)
    if (!mirrored.contains(original)) (void)candidate.rig_symmetry.pair({original, copy, RigSymmetryKind::carried, {}});
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  rig_symmetry_baseline_.reset();
  editor_.session_.selection.ordered = created;
  editor_.session_.selection.primary = created.back();
  editor_.session_.selection.range_anchor = editor_.session_.selection.primary;
  editor_.evaluate();
  editor_.push_history("Mirror Rig", before);
  return {true, {}};
}

}  // namespace vecto::core
