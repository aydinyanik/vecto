// Drawing Bones (Objects › Rig › Bone drags, Alt-drag from a joint) and Mirror Bones:
// a Bone drawn off the mirror line gets a mirrored partner across it.
#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "layer_3d_authoring.hpp"
#include "rig_bone_geometry.hpp"
#include "rig_symmetry_sync.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace vecto::core {
namespace {
using namespace bone_geometry;
ActionResult failure(std::string message) { return {false, std::move(message)}; }
}  // namespace

ActionResult DrawingLayerCommands::begin_bone_draw(CreationMode mode, Point world_base, double snap) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding a Bone");
  const auto history_before = editor_.snapshot();
  const auto entries = editor_.session_.undo.size();
  if (auto result = create_bone(mode); !result.ok) return result;
  // The creation joins the drawing's one undo step.
  if (editor_.session_.undo.size() > entries) editor_.session_.undo.pop_back();
  const auto id = editor_.session_.selection.primary;
  auto& doc = editor_.session_.document;
  const auto* group = id ? doc.find_group(*id) : nullptr;
  if (!group || !group->bone) return failure("Bone creation was rejected");
  auto value = *group;
  const auto parent = doc.parent_of(*id);
  // A child made at its parent Bone's tip keeps that base; a Bone wrapping artwork keeps
  // the placement that preserves it.
  if (!(parent && bone_of(doc, *parent)) && value.children.empty()) {
    const auto space = parent ? editor_.session.evaluated_document().world_matrix(*parent) : parent_world(doc, *id);
    const auto inverse_space = space ? inverse(*space) : std::nullopt;
    if (!inverse_space) return failure("The Bone's parent space is singular");
    value.transform.position = transform_point(*inverse_space, world_base);
    value.bone->rest = {value.transform.position, value.transform.rotation};
    if (!doc.replace_group(*id, std::move(value))) return failure("The Bone could not be placed");
    // Mirror Bones: a base near the mirror line lands on it.
    if (rig_mirror_bones_ && snap > 0)
      if (const auto line = mirror_line(doc, *id, rig_mirror_settings_); line && line_distance(*line, world_base) <= snap) {
        auto snapped = *doc.find_group(*id);
        snapped.transform.position = transform_point(*inverse_space, project(*line, world_base));
        snapped.bone->rest = {snapped.transform.position, snapped.transform.rotation};
        (void)doc.replace_group(*id, std::move(snapped));
      }
  }
  bone_draw_partner_.reset();
  editor_.session_.transaction = Transaction{"Draw Bone", editor_.snapshot(), {*id}, history_before};
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return {true, {}};
}

ActionResult DrawingLayerCommands::begin_bone_extrude(const Uuid& parent, bool at_base) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding a Bone");
  const auto* board = editor_.session_.document.owning_artboard(parent);
  if (!bone_of(editor_.session_.document, parent) || !board) return failure("Alt-drag from a Bone to add a child Bone");
  const auto history_before = editor_.snapshot();
  auto candidate = editor_.session_.document;
  const auto* children = candidate.children_of(parent);
  const auto id = candidate.create_group({board->id, parent, children ? children->size() : 0});
  if (id.text().empty()) return failure("Bone creation was rejected");
  const std::vector<Uuid> created{id};
  if (const auto result = initialize_bones(candidate, created); !result.ok) return result;
  if (at_base) {
    // A branch from the parent's base (a root's hips, say).
    auto value = *candidate.find_group(id);
    value.transform.position = {};
    value.bone->rest = {value.transform.position, value.transform.rotation};
    if (!candidate.replace_group(id, std::move(value))) return failure("Bone creation was rejected");
  }
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, created,
      Layer3DNormalizationPolicy::preserve_destination_slots, {});
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{id}, id, id};
  bone_draw_partner_.reset();
  editor_.session_.transaction = Transaction{"Add Child Bone", editor_.snapshot(), {id}, history_before};
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return {true, {}};
}

ActionResult DrawingLayerCommands::update_bone_extrude(Point world_tip, double snap) {
  const auto& transaction = editor_.session_.transaction;
  if (!transaction || transaction->captured_targets.size() != 1) return failure("No Bone is being added");
  const auto id = transaction->captured_targets.front();
  const auto parent = editor_.session_.document.parent_of(id);
  // The parent as shown (posed), so the new Bone ends under the pointer.
  const auto space = parent ? editor_.session.evaluated_document().world_matrix(*parent)
                            : parent_world(editor_.session_.document, id);
  const auto inverse_parent = space ? inverse(*space) : std::nullopt;
  const auto* group = editor_.session_.document.find_group(id);
  if (!space || !inverse_parent || !group || !group->bone) return failure("The parent Bone space is singular");
  // Mirror Bones: a Bone starting on the mirror line and ending near it lies on it.
  if (rig_mirror_bones_ && snap > 0)
    if (const auto line = mirror_line(editor_.session_.document, id, rig_mirror_settings_)) {
      const auto base = transform_point(*space, group->transform.position);
      if (line_distance(*line, base) <= snap && line_distance(*line, world_tip) <= snap) world_tip = project(*line, world_tip);
    }
  const auto tip = transform_point(*inverse_parent, world_tip);
  const Point delta{tip.x - group->transform.position.x, tip.y - group->transform.position.y};
  const double length = std::hypot(delta.x, delta.y);
  if (!(length >= 1) || length > kMaximumBoneLength) return {true, {}};
  auto value = *group;
  value.transform.rotation = std::atan2(delta.y, delta.x) * 180 / std::numbers::pi;
  value.bone->length = length;
  value.bone->rest = {value.transform.position, value.transform.rotation};
  if (!editor_.session_.document.replace_group(id, std::move(value))) return failure("The Bone could not be updated");
  mirror_drawn_bone(id);
  editor_.evaluate();
  return {true, {}};
}

std::optional<std::pair<Point, Point>> DrawingLayerCommands::rig_mirror_line(const Uuid& bone) const {
  const auto line = mirror_line(editor_.session_.document, bone, rig_mirror_settings_);
  return line ? std::optional{std::pair{line->base, line->tip}} : std::nullopt;
}

void DrawingLayerCommands::mirror_drawn_bone(const Uuid& id) {
  auto& doc = editor_.session_.document;
  const auto drop_partner = [&] {
    if (bone_draw_partner_ && doc.find_group(*bone_draw_partner_)) (void)doc.erase_nodes({*bone_draw_partner_});
    bone_draw_partner_.reset();
  };
  if (!rig_mirror_bones_ || root_bone(doc, id) == id) return drop_partner();
  const auto line = mirror_line(doc, id, rig_mirror_settings_);
  const auto drawn = segment_of(doc, id);
  if (!line || !drawn || on_line(doc, id, *line, *drawn)) return drop_partner();
  if (!bone_draw_partner_) {
    bone_draw_partner_ = make_partner(doc, *this, id, *line, rig_mirror_settings_);
    if (bone_draw_partner_) rig_symmetry_baseline_.reset();
  }
  if (const auto* pair = doc.rig_symmetry.pair_of(id)) (void)mirror_rig_pair(doc, *pair, id);
}

void DrawingLayerCommands::duplicate_rig_partners(Document& candidate, const std::vector<Uuid>& roots,
                                                  const std::vector<Uuid>& copies) const {
  if (!rig_mirror_bones_ || roots.size() != copies.size() || candidate.rig_symmetry.all().empty()) return;
  // Original node -> copy, through each duplicated branch (copies keep the child order).
  std::unordered_map<Uuid, Uuid> copied;
  const auto map_branch = [&](auto&& self, const Uuid& from, const Uuid& to) -> void {
    copied[from] = to;
    const auto* a = candidate.children_of(from);
    const auto* b = candidate.children_of(to);
    if (a && b && a->size() == b->size())
      for (std::size_t i = 0; i < a->size(); ++i) self(self, (*a)[i], (*b)[i]);
  };
  for (std::size_t i = 0; i < roots.size(); ++i) map_branch(map_branch, roots[i], copies[i]);
  // The other sides of copied pairs that were not copied themselves, each topmost one
  // with its branch.
  std::vector<Uuid> partners;
  for (const auto& [from, to] : copied)
    if (const auto partner = candidate.rig_symmetry.partner_of(from); partner && !copied.contains(*partner))
      partners.push_back(*partner);
  for (const auto& partner_id : candidate.hierarchy_roots(partners)) {
    const auto partner = std::optional{partner_id};
    const auto* board = candidate.owning_artboard(*partner);
    const auto parent = candidate.parent_of(*partner);
    const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
    if (!board || !siblings) continue;
    const auto at = std::ranges::find(*siblings, *partner);
    const HierarchyTarget target{board->id, parent, at == siblings->end() ? siblings->size()
                                                                           : std::size_t(at - siblings->begin()) + 1};
    const auto made = candidate.hierarchy.duplicate_hierarchy({*partner}, target);
    if (made.size() == 1) map_branch(map_branch, *partner, made.front());
  }
  for (const auto& [from, to] : copied) {
    const auto* pair = candidate.rig_symmetry.pair_of(from);
    if (!pair || pair->first != from) continue;
    const auto other = copied.find(pair->second);
    if (other == copied.end()) continue;
    (void)candidate.rig_symmetry.pair({to, other->second, pair->kind, pair->reflection});
  }
}

}  // namespace vecto::core
