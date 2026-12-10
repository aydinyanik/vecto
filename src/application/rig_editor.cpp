#include "vecto/core/bone.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/rig_bake.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

// Insertion right after `id` under its own parent, for chain targets.
std::optional<HierarchyTarget> sibling_after(const Document& doc, const Uuid& id) {
  const auto* board = doc.owning_artboard(id);
  if (!board) return std::nullopt;
  HierarchyTarget target{board->id, doc.parent_of(id)};
  const auto* siblings = target.parent ? doc.children_of(*target.parent) : &board->children;
  if (!siblings) return std::nullopt;
  const auto at = std::ranges::find(*siblings, id);
  target.index = at == siblings->end() ? siblings->size() : std::size_t(at - siblings->begin()) + 1;
  return target;
}
// World point -> local position under the insertion parent.
std::optional<Point> parent_local(const Document& doc, const HierarchyTarget& target, Point world) {
  const auto* board = doc.find_artboard(target.artboard);
  const auto parent = target.parent ? doc.world_matrix(*target.parent)
                                    : (board ? std::optional{affine_from(board->transform)} : std::nullopt);
  const auto inv = parent ? inverse(*parent) : std::nullopt;
  return inv ? std::optional{transform_point(*inv, world)} : std::nullopt;
}
// Pivot/elbow/tip of a chain in artboard space, as currently evaluated. The elbow
// is the joint farthest from the root-to-tip line (the middle joint of a straight chain).
struct ChainPoints final { Point root, elbow, tip; };
std::optional<ChainPoints> chain_points(const Document& doc, const Uuid& root, const Uuid& end) {
  const auto bones = rig_chain_bones(doc, root, end);
  const auto end_world = doc.world_matrix(end);
  const auto* end_bone = bone_of(doc, end);
  if (bones.size() < 2 || !end_world || !end_bone) return std::nullopt;
  std::vector<Point> joints;
  for (const auto& id : bones) {
    const auto world = doc.world_matrix(id);
    if (!world) return std::nullopt;
    joints.push_back(transform_point(*world, {}));
  }
  ChainPoints points{joints.front(), joints[joints.size() / 2],
                     transform_point(*end_world, {end_bone->length * end_bone->stretch, 0})};
  const Point line{points.tip.x - points.root.x, points.tip.y - points.root.y};
  double farthest = 1e-9;
  for (std::size_t i = 1; i < joints.size(); ++i) {
    const double offset = std::abs(line.x * (joints[i].y - points.root.y) - line.y * (joints[i].x - points.root.x));
    if (offset > farthest) { farthest = offset; points.elbow = joints[i]; }
  }
  return points;
}
// Beside the elbow, on the side the chain bends to, half an upper-bone length away.
Point bend_point(const ChainPoints& c) {
  const Point line{c.tip.x - c.root.x, c.tip.y - c.root.y};
  const double span = std::hypot(line.x, line.y), upper = std::hypot(c.elbow.x - c.root.x, c.elbow.y - c.root.y);
  Point normal = span > 1e-9 ? Point{-line.y / span, line.x / span} : Point{0, -1};
  if (normal.x * (c.elbow.x - c.root.x) + normal.y * (c.elbow.y - c.root.y) < 0) normal = {-normal.x, -normal.y};
  return {c.elbow.x + normal.x * upper * 0.5, c.elbow.y + normal.y * upper * 0.5};
}
// The IK Chain tag `id`, with its owner (the root Bone).
std::optional<std::pair<Uuid, ConstraintTag>> ik_tag(const Document& doc, const Uuid& id) {
  const auto* tag = doc.object_constraints.tag(id);
  const auto owner = tag ? doc.object_constraints.owner_of_tag(id) : std::nullopt;
  if (!owner || tag->kind != ObjectConstraintKind::ik_chain) return std::nullopt;
  return std::pair{*owner, *tag};
}
// World point -> position of an existing node in its parent's space.
std::optional<Point> node_local(const Document& doc, const Uuid& id, Point world) {
  const auto* board = doc.owning_artboard(id);
  if (!board) return std::nullopt;
  return parent_local(doc, {board->id, doc.parent_of(id)}, world);
}
}  // namespace

ActionResult DrawingLayerCommands::create_bone(CreationMode mode) {
  if (editor_.session_.text_edit) return failure("Finish editing text before creating a Bone");
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional,
                     false, nullptr, nullptr, nullptr, false, true);
}

ActionResult DrawingLayerCommands::initialize_bones(Document& candidate, const std::vector<Uuid>& bones) const {
  for (const auto& id : bones) {
    const auto* created = candidate.find_group(id);
    if (!created) return failure("Bone creation was rejected");
    auto value = *created;
    value.name = "Bone";
    auto& bone = value.bone.emplace();
    // A new (empty) Bone inside a Bone continues the chain from the parent's tip,
    // whatever creation origin the generic placement chose; wrapping Bones keep
    // the transform that preserves their artwork.
    if (value.parent && value.children.empty())
      if (const auto* parent = bone_of(candidate, *value.parent)) {
        value.transform = {};
        value.transform.position = {parent->length * parent->stretch, 0};
      }
    bone.rest = {value.transform.position, value.transform.rotation};
    if (!candidate.replace_group(id, std::move(value))) return failure("Bone creation was rejected");
  }
  return {true, {}};
}

ActionResult DrawingLayerCommands::add_rig_chain(const Uuid& root_bone, const Uuid& end_bone) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding IK");
  const auto pair = rig_chain_pair(editor_.session_.document, root_bone, end_bone);
  if (!pair || pair->first != root_bone)
    return failure("IK needs a root Bone and an end Bone below it, linked through Bones (ordinary Groups may sit between them)");
  const auto& shown = editor_.session.evaluated_document();
  const auto* end = bone_of(shown, end_bone);
  const auto end_world = shown.world_matrix(end_bone);
  const auto place = sibling_after(editor_.session_.document, root_bone);
  if (!end || !end_world || !place) return failure("The chain has no valid artboard space");
  const auto local = parent_local(shown, *place, transform_point(*end_world, {end->length * end->stretch, 0}));
  if (!local) return failure("The chain parent space is singular");
  auto candidate = editor_.session_.document;
  TransformIntent transform;
  transform.position = *local;
  const auto target = candidate.create_group(*place, transform, "End Target");
  if (target.text().empty()) return failure("End Target could not be created");
  ConstraintTag tag;
  tag.id = make_uuid_v7();
  tag.kind = ObjectConstraintKind::ik_chain;
  tag.name = std::string(object_constraint_kind_label(tag.kind));
  tag.ik.end_bone = end_bone;
  tag.ik.end_target = target;
  if (const auto offset = ik_end_offset(candidate, end_bone, target)) tag.ik.end_offset = *offset;
  if (const auto problem = rig_chain_problem(candidate, root_bone, {}, tag.ik); !problem.empty()) return failure(problem);
  const auto* stack = candidate.object_constraints.find(root_bone);
  auto tags = stack ? stack->tags : std::vector<ConstraintTag>{};
  tags.push_back(std::move(tag));
  if (!candidate.object_constraints.set(root_bone, std::move(tags))) return failure("IK could not be added");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{target}, target, target};
  editor_.evaluate();
  editor_.push_history("Add IK", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::add_bend_target() {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding a Bend Target");
  const auto chains = selected_rig_chains();
  if (chains.size() != 1) return failure("Select one IK Chain, its Bones or one of its targets");
  const auto found = ik_tag(editor_.session_.document, chains.front());
  if (!found) return failure("Select one IK Chain, its Bones or one of its targets");
  if (!found->second.ik.bend_target.empty()) return failure("This chain already has a Bend Target");
  return place_ik_target(chains.front(), true, true, "Add Bend Target");
}

ActionResult DrawingLayerCommands::create_ik_target(const Uuid& tag, bool bend) {
  if (editor_.session_.transaction) return failure("Finish the active edit before creating a target");
  return place_ik_target(tag, bend, false, bend ? "Create Bend Target" : "Create End Target");
}

ActionResult DrawingLayerCommands::place_ik_target(const Uuid& id, bool bend, bool select, std::string label) {
  const auto found = ik_tag(editor_.session_.document, id);
  if (!found) return failure("Select an IK Chain");
  const auto& [root_id, tag] = *found;
  const auto& shown = editor_.session.evaluated_document();
  const auto points = chain_points(shown, root_id, tag.ik.end_bone);
  const auto place = sibling_after(editor_.session_.document, root_id);
  if (!points || !place) return failure("The chain needs its End Bone on a valid artboard");
  const auto local = parent_local(shown, *place, bend ? bend_point(*points) : points->tip);
  if (!local) return failure("The chain parent space is singular");
  auto candidate = editor_.session_.document;
  TransformIntent transform;
  transform.position = *local;
  const auto target = candidate.create_group(*place, transform, bend ? "Bend Target" : "End Target");
  if (target.text().empty()) return failure("The target could not be created");
  auto tags = candidate.object_constraints.find(root_id)->tags;
  auto& changed = *std::ranges::find(tags, tag.id, &ConstraintTag::id);
  (bend ? changed.ik.bend_target : changed.ik.end_target) = target;
  // A new End Target keeps the hand where it is when Follow Target Rotation is on.
  if (!bend)
    if (const auto offset = ik_end_offset(candidate, tag.ik.end_bone, target)) changed.ik.end_offset = *offset;
  if (!candidate.object_constraints.set(root_id, std::move(tags))) return failure("The target could not be assigned");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  if (select) editor_.session_.selection = {{target}, target, target};
  editor_.evaluate();
  editor_.push_history(std::move(label), before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::remove_rig_chain() {
  if (editor_.session_.transaction) return failure("Finish the active edit before removing IK");
  const auto chains = selected_rig_chains();
  if (chains.empty()) return failure("Select an IK Chain, its Bones or one of its targets");
  // Removing the tags drops their tracks; the targets are kept.
  return editor_.constraints.remove_tags(chains);
}

ActionResult DrawingLayerCommands::capture_bone_rest() {
  if (editor_.session_.transaction) return failure("Finish the active edit before capturing the rest pose");
  auto candidate = editor_.session_.document;
  bool captured = false;
  const auto& shown = editor_.session.evaluated_document();
  for (const auto& id : editor_.session_.selection.ordered) {
    const auto* group = candidate.find_group(id);
    const auto* posed = shown.transform_of(id);
    if (!group || !group->bone || !posed) continue;
    auto value = *group;
    // The Direct pose at this frame (never the solved pose) becomes the rest.
    value.bone->rest = {posed->position, posed->rotation};
    if (!candidate.replace_group(id, std::move(value))) return failure("Rest pose could not be captured");
    captured = true;
  }
  if (!captured) return failure("Select one or more Bones");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Capture Rest", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::reset_bone_pose() {
  if (editor_.session_.transaction) return failure("Finish the active edit before resetting the pose");
  std::vector<std::pair<Uuid, BoneIntent>> bones;
  for (const auto& id : editor_.session_.selection.ordered)
    if (const auto* bone = bone_of(editor_.session_.document, id)) bones.emplace_back(id, *bone);
  if (bones.empty()) return failure("Select one or more Bones");
  const auto before = editor_.snapshot();
  // Ordinary property edits: active tracks and Auto Key receive keys at this frame.
  for (const auto& [id, bone] : bones) {
    const auto result = editor_.apply_edits({{std::string(kTransformPositionX), bone.rest.position.x},
                                     {std::string(kTransformPositionY), bone.rest.position.y},
                                     {std::string(kTransformRotation), bone.rest.rotation},
                                     {"bone.stretch", 1.0}}, {id});
    if (!result.ok) { editor_.restore(before); editor_.evaluate(); return result; }
  }
  editor_.push_history("Reset Pose", before);
  return {true, {}};
}
std::vector<Uuid> DrawingLayerCommands::selected_rig_chains() const {
  const auto& document = editor_.session_.document;
  std::vector<Uuid> chains;
  for (const auto& id : editor_.constraints.selected_tags())
    if (ik_tag(document, id)) chains.push_back(id);
  if (!chains.empty()) return chains;
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags) {
      if (tag.kind != ObjectConstraintKind::ik_chain) continue;
      const auto& ik = tag.ik;
      for (const auto& id : editor_.session_.selection.ordered)
        if ((id == stack.owner || id == ik.end_target || (!ik.bend_target.empty() && id == ik.bend_target) ||
             std::ranges::count(rig_chain_bones(document, stack.owner, ik.end_bone), id) > 0) &&
            std::ranges::find(chains, tag.id) == chains.end())
          chains.push_back(tag.id);
    }
  return chains;
}

ActionResult DrawingLayerCommands::apply_rig_match(const Uuid& id, bool direct_to_target) {
  const auto found = ik_tag(editor_.session_.document, id);
  if (!found) return failure("Select an IK Chain");
  const auto& [root, tag] = *found;
  const auto& ik = tag.ik;
  // Solve the displayed frame with the chain fully on IK (or fully Direct).
  auto shown = editor_.session.evaluated_document();
  EvalContext fields;
  fields.authored = &editor_.session_.document;
  fields.sampled = &shown;
  fields.frame = editor_.timeline_.current_frame;
  std::vector<Uuid> changed;
  const ConstraintStrengthOverride full{id, direct_to_target ? 1.0 : 0.0};
  const auto pose = solve_object_constraints(shown, fields, editor_.evaluation_.evaluator().object_constraints(), changed,
                                             {.overrides = std::span{&full, 1}});
  const auto* chain = rig_chain_state(pose.chains, id);
  if (!chain) return failure("The chain was not solved");
  if (!chain->problem.empty()) return failure(chain->problem);
  if (direct_to_target) {
    if (chain->rotations.size() != chain->bones.size() || chain->stretches.size() != chain->bones.size())
      return failure("The chain was not solved");
    for (std::size_t i = 0; i < chain->bones.size(); ++i) {
      const auto& bone = chain->bones[i];
      if (const auto result = editor_.apply_edits({{std::string(kTransformRotation), chain->rotations[i]},
                                                   {"bone.stretch", bone_of(shown, bone)->stretch * chain->stretches[i]}}, {bone});
          !result.ok)
        return result;
    }
    return {true, {}};
  }
  const auto direct = chain_points(shown, root, ik.end_bone);
  const auto tip = direct ? node_local(shown, ik.end_target, direct->tip) : std::nullopt;
  if (!tip) return failure("The End Target's parent space is singular");
  if (const auto result = editor_.apply_edits({{std::string(kTransformPositionX), tip->x},
                                       {std::string(kTransformPositionY), tip->y}}, {ik.end_target}); !result.ok) return result;
  if (ik.bend_target.empty()) return {true, {}};
  const auto bend = node_local(shown, ik.bend_target, bend_point(*direct));
  if (!bend) return failure("The Bend Target's parent space is singular");
  return editor_.apply_edits({{std::string(kTransformPositionX), bend->x}, {std::string(kTransformPositionY), bend->y}}, {ik.bend_target});
}

ActionResult DrawingLayerCommands::match_direct_to_target() {
  if (editor_.session_.transaction) return failure("Finish the active edit first");
  const auto chains = selected_rig_chains();
  if (chains.empty()) return failure("Select an IK Chain, its Bones or one of its targets");
  const auto before = editor_.snapshot();
  for (const auto& chain : chains)
    if (const auto result = apply_rig_match(chain, true); !result.ok) { editor_.restore(before); editor_.evaluate(); return result; }
  editor_.push_history("Match FK to IK", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::match_target_to_direct() {
  if (editor_.session_.transaction) return failure("Finish the active edit first");
  const auto chains = selected_rig_chains();
  if (chains.empty()) return failure("Select an IK Chain, its Bones or one of its targets");
  const auto before = editor_.snapshot();
  for (const auto& chain : chains)
    if (const auto result = apply_rig_match(chain, false); !result.ok) { editor_.restore(before); editor_.evaluate(); return result; }
  editor_.push_history("Match IK to FK", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::switch_rig_chain(bool to_target) {
  if (editor_.session_.transaction) return failure("Finish the active edit first");
  const auto chains = selected_rig_chains();
  if (chains.empty()) return failure("Select an IK Chain, its Bones or one of its targets");
  const auto before = editor_.snapshot();
  // Match the side being switched to, so the pose does not pop.
  for (const auto& chain : chains) {
    auto result = apply_rig_match(chain, !to_target);
    if (result.ok)
      result = editor_.constraints.apply_properties({{constraint_tag_address(chain, kConstraintStrength), to_target ? 1.0 : 0.0}});
    if (!result.ok) { editor_.restore(before); editor_.evaluate(); return result; }
  }
  editor_.push_history(to_target ? "Switch to IK" : "Switch to FK", before);
  return {true, {}};
}

// Installs a prepared bake candidate when the document is still its source.
ActionResult DrawingLayerCommands::commit_prepared_bake(RigBakeResult& result, std::string label) {
  auto& editor = editor_;
  if (editor.session_.transaction || editor.session_.text_edit) return failure("Finish the active edit before baking");
  if (result.cancelled || !result.error.empty() || !result.source || !result.candidate)
    return failure(result.error.empty() ? "Bake cancelled or incomplete" : result.error);
  if (auto refusal = selected_layer_base_write_refusal(editor.session_.document); !refusal.empty())
    return failure(std::move(refusal));
  if (base_rewrites_layered_channel(editor.session_.document, *result.candidate))
    return failure("A layer keys a channel this bake writes. Delete the layer keys or the layer before baking.");
  if (editor.session_.document.id() != result.source->id() || editor.session_.document.mutation_revision() != result.source->mutation_revision() ||
      !(editor.session_.document == *result.source))
    return failure("The document changed during preparation; prepare the bake again");
  auto before = editor.snapshot();
  editor.timeline_.playing = false;
  editor.session_.document = std::move(*result.candidate);
  result.candidate.reset();
  editor.push_history(std::move(label), std::move(before));
  editor.evaluate();
  return {true, {}};
}

ActionResult DrawingLayerCommands::commit_rig_bake(RigBakeResult&& result) {
  auto committed = commit_prepared_bake(result, "Bake Transforms");
  if (committed.ok) committed.message = "Baked the constrained pose to Direct keys; the baked constraints are disabled";
  return committed;
}

ActionResult DrawingLayerCommands::commit_rig_path_bake(RigBakeResult&& result) {
  auto committed = commit_prepared_bake(result, "Bake Deformation to Paths");
  if (committed.ok) committed.message = "Added keyed path copies; the bound artwork is hidden and keeps its binding";
  return committed;
}
}  // namespace vecto::core
