#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "object_intent_edit.hpp"
#include "rig_rebind.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

// Rig Setup Mode: Bones are edited as rig setup rather than posed (see
// DrawingLayerCommands::set_rig_setup_mode).
namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

// Bones parents first, so a child Bone sees its parent's update in the same sync.
std::vector<Uuid> bones_by_depth(const Document& doc) {
  std::vector<std::pair<std::size_t, Uuid>> ordered;
  for (const auto& group : doc.groups()) {
    if (!group.bone) continue;
    std::size_t depth = 0;
    for (auto node = doc.parent_of(group.id); node; node = doc.parent_of(*node)) ++depth;
    ordered.emplace_back(depth, group.id);
  }
  std::ranges::stable_sort(ordered, {}, &std::pair<std::size_t, Uuid>::first);
  std::vector<Uuid> bones;
  bones.reserve(ordered.size());
  for (const auto& [depth, id] : ordered) bones.push_back(id);
  return bones;
}

std::vector<Uuid> rig_bindings(const Document& doc) {
  std::vector<Uuid> bindings;
  for (const auto& bend : doc.bends())
    if (bend.kind == DeformerKind::rig_binding) bindings.push_back(bend.id);
  return bindings;
}

// Bones whose setup changed since `entry` (moved, turned or resized).
std::unordered_set<Uuid> edited_bones(const Document& entry, const Document& doc) {
  std::unordered_set<Uuid> edited;
  for (const auto& group : doc.groups()) {
    const auto* before = bone_of(entry, group.id);
    const auto* transform = entry.transform_of(group.id);
    if (group.bone && before && transform && (!(*transform == group.transform) || before->length != group.bone->length))
      edited.insert(group.id);
  }
  return edited;
}

bool keeps_world(const TransformIntent& transform) { return !transform.animation_space && transform.prefixes.empty(); }
}  // namespace

bool DrawingLayerCommands::rig_setup_mode() const noexcept { return editor_.tools_.rig_setup_mode; }

void DrawingLayerCommands::record_rig_setup() {
  rig_setup_records_.clear();
  rig_setup_restore_ = editor_.session_.document_restore_generation;
  const auto& doc = editor_.session_.document;
  const auto record = [&](const Uuid& id) {
    const auto world = doc.world_matrix(id);
    const auto* local = doc.transform_of(id);
    if (!world || !local) return;
    const auto* bone = bone_of(doc, id);
    rig_setup_records_[id] = {*world, *local, bone ? bone->length : 0};
  };
  for (const auto& group : doc.groups()) {
    if (!group.bone) continue;
    record(group.id);
    if (const auto* children = doc.children_of(group.id))
      for (const auto& child : *children) record(child);
  }
}

ActionResult DrawingLayerCommands::set_rig_setup_mode(bool on) {
  if (on == editor_.tools_.rig_setup_mode) return {true, {}};
  if (editor_.session_.transaction) return failure("Finish the active edit before switching Setup Mode");
  if (!on && rig_setup_entry_) {
    // Bindings over edited Bones recapture from the setup view, which still shows.
    const auto& doc = editor_.session_.document;
    const auto edited = edited_bones(*rig_setup_entry_, doc);
    std::vector<Uuid> bindings;
    for (const auto& bend : doc.bends())
      if (bend.kind == DeformerKind::rig_binding &&
          std::ranges::any_of(bend.rig_binding.route, [&](const auto& bone) { return edited.contains(bone.bone); }))
        bindings.push_back(bend.id);
    if (!bindings.empty()) {
      auto candidate = doc;
      if (auto problem = recapture_rig_bindings(candidate, editor_.session.evaluated_document(),
                                                editor_.evaluation_.evaluator(), editor_.timeline.current_frame(), bindings);
          !problem.empty())
        return failure("Setup Mode stays on: " + problem);
      const auto before = editor_.snapshot();
      editor_.session_.document = std::move(candidate);
      editor_.push_history("Update Rig Bindings", before);
    }
  }
  editor_.tools_.rig_setup_mode = on;
  rig_setup_entry_.reset();
  rig_setup_records_.clear();
  // Setup Mode shows and edits bound Bones in the pose their artwork was bound in. A
  // pose made without keys waits on its Bone and returns, over the edited setup, when
  // Setup Mode ends. Not an undo step.
  auto& document = editor_.session_.document;
  const bool moved = on ? hold_bone_poses(document) : release_bone_poses(document);
  // Not an edit for live symmetry to mirror.
  if (moved) rig_symmetry_baseline_.reset();
  rig_setup_restore_ = editor_.session_.document_restore_generation;
  if (on) {
    rig_setup_entry_ = editor_.session_.document;
    record_rig_setup();
  }
  // Bound artwork re-evaluates in (or out of) the setup view; Bones and constraint
  // owners follow from their changed samples and tag mappings.
  auto owners = rig_bindings(editor_.session_.document);
  const auto warning = editor_.evaluation_.evaluation_warning;
  editor_.evaluation_.run([&](RectangleEvaluator& evaluator) {
    evaluator.set_rig_setup(on);
    evaluator.invalidate_owners(owners);
    return warning;
  });
  editor_.evaluate();
  return {true, {}};
}

void DrawingLayerCommands::sync_rig_setup() {
  auto& doc = editor_.session_.document;
  const bool restored = rig_setup_restore_ != editor_.session_.document_restore_generation;
  if (!editor_.tools_.rig_setup_mode) {
    // Undo and redo can restore a document from inside Setup Mode: its poses return.
    if (restored) {
      rig_setup_restore_ = editor_.session_.document_restore_generation;
      (void)release_bone_poses(doc);
    }
    return;
  }
  // History and cancelled gestures restore the complete hierarchy. Compensating
  // children against the previous edit's positions would change that restored state.
  if (restored) {
    // A document from outside Setup Mode holds its poses again.
    (void)hold_bone_poses(doc);
    record_rig_setup();
    return;
  }
  const auto& selected = editor_.session_.selection.ordered;
  for (const auto& id : bones_by_depth(doc)) {
    const auto found = rig_setup_records_.find(id);
    const auto* group = doc.find_group(id);
    if (found == rig_setup_records_.end() || !group || !group->bone) continue;
    const auto old = found->second;
    if (old.local == group->transform && old.length == group->bone->length) continue;
    // An edited Bone's rest follows it.
    if (group->bone->rest.position != group->transform.position || group->bone->rest.rotation != group->transform.rotation) {
      auto value = *group;
      value.bone->rest = {value.transform.position, value.transform.rotation};
      (void)doc.replace_group(id, std::move(value));
    }
    const auto world = doc.world_matrix(id);
    const auto inverse_world = world ? inverse(*world) : std::nullopt;
    const auto* children = doc.children_of(id);
    if (!inverse_world || !children) continue;
    const double length = bone_of(doc, id)->length;
    // Children the edit did not touch keep their canvas placement.
    for (const auto child : std::vector<Uuid>(*children)) {
      const auto record = rig_setup_records_.find(child);
      const auto* local = doc.transform_of(child);
      if (record == rig_setup_records_.end() || !local || !(record->second.local == *local) || !keeps_world(*local) ||
          std::ranges::find(selected, child) != selected.end())
        continue;
      if (const auto* child_bone = bone_of(doc, child);
          child_bone && std::hypot(local->position.x - old.length, local->position.y) < 1e-6) {
        // Joined at the old tip: it stays joined, and its own tip stays in place.
        const auto tip = transform_point(*inverse_world, transform_point(record->second.world, {child_bone->length, 0}));
        const Point delta{tip.x - length, tip.y};
        const double span = std::hypot(delta.x, delta.y);
        if (!(span >= 1e-6) || span > kMaximumBoneLength) continue;
        auto value = *doc.find_group(child);
        value.transform.position = {length, 0};
        value.transform.rotation = std::atan2(delta.y, delta.x) * 180 / std::numbers::pi;
        value.transform.affine.reset();
        value.bone->length = span;
        value.bone->rest = {value.transform.position, value.transform.rotation};
        (void)doc.replace_group(child, std::move(value));
        continue;
      }
      const auto matrix = compose(*inverse_world, record->second.world);
      const auto next = decompose(matrix, local->origin);
      if (!next) continue;
      (void)replace_object_transform(doc, doc, child, [&](TransformIntent& transform) {
        transform.position = next->position;
        transform.rotation = next->rotation;
        transform.scale = next->scale;
        // The exact mapping, as reparenting keeps it.
        transform.affine = std::array<double, 6>{matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
      });
    }
  }
  record_rig_setup();
}

}  // namespace vecto::core
