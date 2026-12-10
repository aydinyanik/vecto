// Live rig symmetry (DrawingLayerCommands::make_symmetric, break_symmetry and
// sync_rig_symmetry; rigging Stage 11d).
#include "vecto/core/drawing_layer_commands.hpp"

#include "rig_symmetry_sync.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/rig_mirror.hpp"
#include "vecto/core/rig_symmetry.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <unordered_set>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::string name_of(const Document& doc, const Uuid& id) {
  const auto* object = doc.object_of(id);
  return object ? object->name : std::string{};
}

// The group children of a frame, in hierarchy order.
std::vector<Uuid> frame_children(const Document& doc, const Uuid& id) {
  std::vector<Uuid> frames;
  if (const auto* children = doc.children_of(id))
    for (const auto& child : *children)
      if (doc.find_group(child)) frames.push_back(child);
  return frames;
}

void with_descendants(const Document& doc, const Uuid& id, std::vector<Uuid>& out) {
  out.push_back(id);
  if (const auto* children = doc.children_of(id))
    for (const auto& child : *children) with_descendants(doc, child, out);
}

}  // namespace

bool DrawingLayerCommands::selection_symmetric() const {
  const auto& doc = editor_.session_.document;
  return !doc.rig_symmetry.all().empty() && std::ranges::any_of(editor_.session_.selection.ordered, [&](const Uuid& id) {
    return doc.rig_symmetry.pair_of(id) != nullptr;
  });
}

ActionResult DrawingLayerCommands::make_symmetric() {
  if (editor_.session_.transaction) return failure("Finish the active edit before making the rig symmetric");
  const auto& doc = editor_.session_.document;
  const auto& shown = editor_.session.displayed_document();
  const auto& selected = editor_.session_.selection.ordered;
  std::vector<RigSymmetryPair> made;
  std::unordered_set<Uuid> used;
  const auto paired = [&](const Uuid& a, const Uuid& b) {
    if (const auto partner = doc.rig_symmetry.partner_of(a); partner == b) return true;
    return std::ranges::any_of(made, [&](const RigSymmetryPair& pair) {
      return (pair.first == a && pair.second == b) || (pair.first == b && pair.second == a);
    });
  };
  // Frames below a pair follow by mirrored name, the same name, or else by order.
  const auto descend = [&](auto&& self, const Uuid& a, const Uuid& b) -> void {
    const auto from = frame_children(doc, a);
    auto to = frame_children(doc, b);
    std::erase_if(to, [&](const Uuid& id) { return used.contains(id); });
    for (std::size_t i = 0; i < from.size(); ++i) {
      if (used.contains(from[i])) continue;
      const auto name = name_of(doc, from[i]);
      const auto other = mirrored_side_name(name);
      auto match = std::ranges::find_if(to, [&](const Uuid& id) { return name_of(doc, id) == other; });
      if (match == to.end() && from.size() == frame_children(doc, b).size()) {
        const auto by_order = frame_children(doc, b)[i];
        match = std::ranges::find(to, by_order);
      }
      if (match == to.end()) continue;
      const auto child = *match;
      to.erase(match);
      used.insert(from[i]);
      used.insert(child);
      made.push_back({from[i], child, RigSymmetryKind::mirror, kRigChildReflection});
      self(self, from[i], child);
    }
  };
  for (const auto& id : doc.hierarchy_roots(selected)) {
    if (used.contains(id) || !doc.find_group(id)) continue;
    const auto name = name_of(doc, id);
    const auto other = mirrored_side_name(name);
    if (other == name) continue;
    const auto* board = doc.owning_artboard(id);
    // The other side: preferably selected, else the only group of that name on the artboard.
    std::vector<Uuid> candidates;
    for (const auto& group : doc.groups())
      if (group.id != id && !used.contains(group.id) && group.name == other && doc.owning_artboard(group.id) == board)
        candidates.push_back(group.id);
    const auto chosen = std::ranges::find_if(candidates, [&](const Uuid& c) {
      return std::ranges::find(selected, c) != selected.end();
    });
    if (chosen == candidates.end() && candidates.size() != 1)
      return failure(candidates.empty() ? "\"" + name + "\" has no \"" + other + "\" to pair with"
                                        : "More than one \"" + other + "\": select the one to pair with \"" + name + "\"");
    const auto partner = chosen != candidates.end() ? *chosen : candidates.front();
    const auto reflection = rig_pair_reflection(shown, id, partner, paired);
    if (!reflection)
      return failure("\"" + name + "\" and \"" + other + "\" need the same parent, or parents that are symmetric");
    used.insert(id);
    used.insert(partner);
    made.push_back({id, partner, RigSymmetryKind::mirror, *reflection});
    descend(descend, id, partner);
  }
  if (made.empty())
    return failure("Select a rig part whose name has a side (L/R, Left/Right) and whose other side exists");
  auto candidate = doc;
  for (const auto& pair : made) {
    if (!candidate.rig_symmetry.pair(pair)) return failure("A symmetric pair is invalid");
    (void)mirror_rig_pair(candidate, pair, pair.first);
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  rig_symmetry_baseline_.reset();
  editor_.evaluate();
  editor_.push_history("Make Symmetric", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::break_symmetry() {
  if (editor_.session_.transaction) return failure("Finish the active edit before breaking symmetry");
  const auto& doc = editor_.session_.document;
  std::vector<Uuid> nodes;
  for (const auto& id : doc.hierarchy_roots(editor_.session_.selection.ordered)) with_descendants(doc, id, nodes);
  auto candidate = doc;
  bool removed = false;
  for (const auto& id : nodes) removed |= candidate.rig_symmetry.unpair(id);
  if (!removed) return failure("The selection has no symmetric parts");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Break Symmetry", before);
  return {true, {}};
}

void DrawingLayerCommands::sync_rig_edits() {
  // Both directly edited Bones and their partners must preserve their children
  // against the same pre-edit placement. Derived compensation is not a fresh edit
  // to mirror on the next evaluation.
  sync_rig_symmetry();
  const auto revision = editor_.session_.document.mutation_revision();
  sync_rig_setup();
  if (rig_symmetry_baseline_ && editor_.session_.document.mutation_revision() != revision) {
    *rig_symmetry_baseline_ = record_rig_symmetry(editor_.session_.document);
    rig_symmetry_revision_ = editor_.session_.document.mutation_revision();
  }
}

void DrawingLayerCommands::sync_rig_symmetry() {
  auto& doc = editor_.session_.document;
  if (doc.rig_symmetry.all().empty()) {
    rig_symmetry_baseline_.reset();
    return;
  }
  // Undo, redo, cancel and opening restore both sides together: start afresh.
  const auto restore = editor_.session_.document_restore_generation;
  if (!rig_symmetry_baseline_ || rig_symmetry_restore_ != restore || rig_symmetry_document_ != doc.id()) {
    rig_symmetry_baseline_ = std::make_shared<RigSymmetryBaseline>(record_rig_symmetry(doc));
    rig_symmetry_restore_ = restore;
    rig_symmetry_document_ = doc.id();
    rig_symmetry_revision_ = doc.mutation_revision();
    return;
  }
  if (doc.mutation_revision() == rig_symmetry_revision_) return;
  // In Setup Mode the sides are edited independently unless Mirror Bones is on.
  if (rig_setup_mode() && !rig_mirror_bones_) {
    rig_symmetry_baseline_ = std::make_shared<RigSymmetryBaseline>(record_rig_symmetry(doc));
    rig_symmetry_revision_ = doc.mutation_revision();
    return;
  }
  const auto sync = vecto::core::sync_rig_symmetry(doc, *rig_symmetry_baseline_, rig_setup_mode() || rig_mirror_posing_);
  rig_symmetry_revision_ = doc.mutation_revision();
  if (sync.paused_path)
    editor_.session_.notice = "Path symmetry paused: the paired paths have different points. It resumes when they match again.";
}

}  // namespace vecto::core
