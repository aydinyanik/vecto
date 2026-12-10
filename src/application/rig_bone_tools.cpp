// The bone tools (Mirror, Mirror Hierarchy, Divide, Dissolve, Reverse): structural edits
// of selected Bones, each one undo step. Reverse chooses one root for the hierarchy.
#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "object_intent_edit.hpp"
#include "rig_bone_geometry.hpp"
#include "rig_rebind.hpp"
#include "rig_symmetry_sync.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace vecto::core {
namespace {
using namespace bone_geometry;
ActionResult failure(std::string message) { return {false, std::move(message)}; }

constexpr double kDegrees = 180.0 / std::numbers::pi;

// Whether a local position lies on the tip of a parent Bone `length` long.
bool on_tip(Point position, double length) noexcept {
  return std::hypot(position.x - length, position.y) <= 1e-6 * std::max(1.0, length);
}

// Where an object was on the canvas before a rig edit: its world matrix, and a Bone's
// base and tip and how far its pose turns from rest.
struct Placement final {
  Uuid id;
  AffineTransform world;
  std::optional<BoneSegment> segment;
  double posed{};
};
std::vector<Placement> placements_of(const Document& doc, const std::vector<Uuid>& ids) {
  std::vector<Placement> placements;
  for (const auto& id : ids) {
    const auto world = doc.world_matrix(id);
    const auto* bone = bone_of(doc, id);
    const auto* transform = doc.transform_of(id);
    if (!world || !transform) continue;
    if (!bone) {
      placements.push_back({id, *world, std::nullopt});
      continue;
    }
    placements.push_back({id, *world,
                          BoneSegment{transform_point(*world, {}), transform_point(*world, {bone->length, 0})},
                          bone->rest.rotation - transform->rotation});
  }
  return placements;
}

// Puts an object back where `placement` recorded it, under its parent as it is now. A Bone
// gets a clean transform from its base and tip (joined when it starts on its parent's
// tip) and keeps its pose offset from rest; other objects keep the exact mapping, as
// reparenting does.
void keep_placement(Document& doc, const Placement& placement) {
  const auto space = parent_world(doc, placement.id);
  const auto back = space ? inverse(*space) : std::nullopt;
  if (!back) return;
  if (const auto* group = doc.find_group(placement.id); group && group->bone && placement.segment) {
    auto value = *group;
    const auto base = transform_point(*back, placement.segment->base);
    const auto tip = transform_point(*back, placement.segment->tip);
    const double scale = std::abs(value.transform.scale.x) > 1e-9 ? value.transform.scale.x : 1.0;
    value.transform.position = base;
    if (const auto parent = doc.parent_of(placement.id))
      if (const auto* parent_bone = bone_of(doc, *parent); parent_bone && on_tip(base, parent_bone->length))
        value.transform.position = {parent_bone->length, 0};
    value.transform.rotation = std::atan2(tip.y - base.y, tip.x - base.x) * kDegrees + (scale < 0 ? 180.0 : 0.0);
    value.transform.affine.reset();
    value.bone->rest = {value.transform.position, value.transform.rotation + placement.posed};
    (void)doc.replace_group(placement.id, std::move(value));
    return;
  }
  const auto matrix = compose(*back, placement.world);
  const auto* local = doc.transform_of(placement.id);
  const auto next = local ? decompose(matrix, local->origin) : std::nullopt;
  if (!next) return;
  (void)replace_object_transform(doc, doc, placement.id, [&](TransformIntent& transform) {
    transform.position = next->position;
    transform.rotation = next->rotation;
    transform.scale = next->scale;
    transform.affine = std::array<double, 6>{matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
  });
}

// Turns and resizes Bone `id` about its base so its tip lands on `world`.
bool place_tip(Document& doc, const Uuid& id, Point world) {
  const auto space = parent_world(doc, id);
  const auto back = space ? inverse(*space) : std::nullopt;
  const auto* group = doc.find_group(id);
  if (!back || !group || !group->bone) return false;
  auto value = *group;
  auto& transform = value.transform;
  const double scale = std::abs(transform.scale.x) > 1e-9 ? transform.scale.x : 1.0;
  const auto tip = transform_point(*back, world);
  const Point along{tip.x - transform.position.x, tip.y - transform.position.y};
  const double length = std::hypot(along.x, along.y) / std::abs(scale);
  if (!(length >= 1) || length > kMaximumBoneLength) return false;
  const double turn = std::atan2(along.y, along.x) * kDegrees + (scale < 0 ? 180.0 : 0.0) - transform.rotation;
  transform.rotation += turn;
  transform.affine.reset();
  value.bone->length = length;
  value.bone->rest.rotation += turn;
  return doc.replace_group(id, std::move(value));
}

// The selected Bones, with their mirrored partners when `partners`.
std::vector<Uuid> selected_bones_with_partners(const Document& doc, const std::vector<Uuid>& selection, bool partners) {
  std::vector<Uuid> bones;
  for (const auto& id : selection)
    if (bone_of(doc, id) && std::ranges::find(bones, id) == bones.end()) bones.push_back(id);
  if (partners)
    for (const auto& id : std::vector<Uuid>(bones))
      if (const auto partner = doc.rig_symmetry.partner_of(id);
          partner && bone_of(doc, *partner) && std::ranges::find(bones, *partner) == bones.end())
        bones.push_back(*partner);
  return bones;
}

// Whether Bone `child` starts on Bone `parent`'s tip.
bool joined_on(const Document& doc, const Uuid& child, const Uuid& parent) {
  const auto* transform = doc.transform_of(child);
  const auto* bone = bone_of(doc, parent);
  return transform && bone && doc.parent_of(child) == parent && on_tip(transform->position, bone->length);
}

// Reverses `chain` (parent first): each Bone runs from its old tip to its old base and
// its last Bone becomes the rig's root and the Bones
// above the chain hang from it, each turned around where the path reaches it at its tip;
// other children stay with their Bones where they are.
bool reverse_chain(Document& doc, const std::vector<Uuid>& chain) {
  std::vector<Uuid> path = chain;
  std::vector<bool> flip(chain.size(), true);
  auto below = chain.front();
  for (auto above = doc.parent_of(below); above && bone_of(doc, *above); above = doc.parent_of(below)) {
    flip.push_back(joined_on(doc, below, *above));
    path.push_back(*above);
    below = *above;
  }
  const auto top = path.size() > chain.size() ? path.back() : chain.front();
  const auto* board = doc.owning_artboard(top);
  const auto parent = doc.parent_of(top);
  const auto* siblings = parent ? doc.children_of(*parent) : board ? &board->children : nullptr;
  if (!board || !siblings) return false;
  const auto at = std::size_t(std::ranges::find(*siblings, top) - siblings->begin());
  const auto ends = placements_of(doc, path);
  if (ends.size() != path.size()) return false;
  std::vector<Uuid> others;
  for (const auto& id : path)
    if (const auto* children = doc.children_of(id))
      for (const auto& child : *children)
        if (std::ranges::find(path, child) == path.end()) others.push_back(child);
  // Re-rooting: other top-level Bones starting where the old top starts (a mirrored
  // root, say) hang from the Bone that now ends there, so the rig keeps one root.
  std::vector<Uuid> joining;
  if (const auto start = segment_of(doc, top))
    for (const auto& sibling : *siblings)
      if (const auto other = std::ranges::find(path, sibling) == path.end() ? segment_of(doc, sibling) : std::nullopt;
          other && std::hypot(other->base.x - start->base.x, other->base.y - start->base.y) <= 1e-6)
        joining.push_back(sibling);
  auto kept = placements_of(doc, others);
  for (const auto& placement : placements_of(doc, joining)) kept.push_back(placement);
  const auto board_id = board->id;
  // New parents, top down: the chain's last Bone, the chain backwards, then the Bones above
  // it from the nearest up. Each moves out of the subtree it is about to enter first.
  const auto move = [&](const Uuid& id, std::optional<Uuid> under, std::size_t index) {
    return doc.hierarchy.move_hierarchy({id}, {board_id, under, index}, true);
  };
  const auto end_of = [&](const Uuid& id) { return doc.children_of(id) ? doc.children_of(id)->size() : std::size_t{}; };
  if (!move(chain.back(), parent, at)) return false;
  for (std::size_t k = chain.size() - 1; k-- > 0;)
    if (!move(chain[k], chain[k + 1], end_of(chain[k + 1]))) return false;
  // The nearest Bone above hangs from the chain's old first Bone, now its far end.
  for (std::size_t k = chain.size(); k < path.size(); ++k) {
    const auto under = k == chain.size() ? chain.front() : path[k - 1];
    if (!move(path[k], under, end_of(under))) return false;
  }
  // A Bone above that kept its direction starts on the joint it now hangs from; Bones
  // branching from its base start there too and hang from the same Bone.
  for (std::size_t k = chain.size(); k < path.size(); ++k) {
    if (flip[k]) continue;
    const auto under = *doc.parent_of(path[k]);
    for (const auto& child : std::vector<Uuid>(doc.children_of(path[k]) ? *doc.children_of(path[k]) : std::vector<Uuid>{}))
      if (const auto* local = doc.transform_of(child);
          bone_of(doc, child) && local && std::ranges::find(path, child) == path.end() && on_tip(local->position, 0) &&
          !move(child, under, end_of(under)))
        return false;
  }
  // The Bone now ending where the old top started: the top itself when it turned
  // around, else the Bone it hangs from.
  const auto holder = flip.back() ? top : *doc.parent_of(top);
  for (const auto& id : joining)
    if (!move(id, holder, end_of(holder))) return false;
  const auto place = [&](std::size_t k) {
    auto placement = ends[k];
    if (flip[k]) {
      std::swap(placement.segment->base, placement.segment->tip);
      placement.posed = 0;  // a new setup: the reversed Bone rests as it lies
    }
    keep_placement(doc, placement);
  };
  for (std::size_t k = chain.size(); k-- > 0;) place(k);
  for (std::size_t k = chain.size(); k < path.size(); ++k) place(k);
  for (const auto& placement : kept) keep_placement(doc, placement);
  return true;
}
}  // namespace

ActionResult DrawingLayerCommands::mirror_selected_bones(bool hierarchy) {
  if (editor_.session_.transaction) return failure("Finish the active edit before mirroring Bones");
  auto candidate = editor_.session_.document;
  std::vector<Uuid> bones;
  const auto& selected = editor_.session_.selection.ordered;
  // Hierarchy order, so a parent's partner exists before its children look for it.
  const auto walk = [&](auto&& self, const Uuid& id, bool inside) -> void {
    const bool chosen = std::ranges::find(selected, id) != selected.end();
    if (bone_of(candidate, id) && (chosen || inside)) bones.push_back(id);
    if (const auto* children = candidate.children_of(id))
      for (const auto& child : std::vector<Uuid>(*children)) self(self, child, hierarchy && (chosen || inside));
  };
  for (const auto& board : candidate.artboards())
    for (const auto& id : board.children) walk(walk, id, false);
  if (bones.empty()) return failure("Select the Bones to mirror");
  bool changed = false;
  for (const auto& id : bones) {
    if (const auto* pair = candidate.rig_symmetry.pair_of(id)) {
      changed |= mirror_rig_pair(candidate, *pair, id);
      continue;
    }
    const auto line = mirror_line(candidate, id, rig_mirror_settings_);
    const auto segment = segment_of(candidate, id);
    if (!line || !segment || on_line(candidate, id, *line, *segment)) continue;
    changed |= make_partner(candidate, *this, id, *line, rig_mirror_settings_, true).has_value();
  }
  if (!changed) return failure("The selected Bones lie on the mirror line; nothing to mirror");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  rig_symmetry_baseline_.reset();
  editor_.evaluate();
  editor_.push_history(hierarchy ? "Mirror Hierarchy" : "Mirror Bones", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::divide_selected_bones() {
  if (editor_.session_.transaction) return failure("Finish the active edit before dividing Bones");
  const auto before = editor_.snapshot();
  auto candidate = editor_.session_.document;
  // With Mirror Bones on, each Bone's partner divides too and the halves stay paired.
  const auto chosen = selected_bones_with_partners(candidate, editor_.session_.selection.ordered, rig_mirror_bones_);
  std::vector<std::pair<Uuid, Uuid>> divided;  // (Bone, its new second half)
  for (const auto& id : chosen) {
    const auto* found = candidate.find_group(id);
    const auto* board = candidate.owning_artboard(id);
    if (!found || !found->bone || !board) continue;
    const auto group = *found;  // creating the second half may move the stored Bone
    const auto board_id = board->id;
    const auto children = candidate.children_of(id) ? *candidate.children_of(id) : std::vector<Uuid>{};
    const double half = group.bone->length / 2;
    auto first = group;
    first.bone->length = half;
    if (!candidate.replace_group(id, std::move(first))) return failure("The Bone could not be divided");
    const auto second = candidate.create_group({board_id, id, 0});
    if (second.text().empty() || !initialize_bones(candidate, {second}).ok) return failure("The Bone could not be divided");
    // The second half continues the Bone: same settings, from its middle to its tip.
    auto value = *candidate.find_group(second);
    value.name = group.name;
    value.bone = *group.bone;
    value.bone->length = half;
    value.transform = {};
    value.transform.position = {half, 0};
    value.bone->rest = {value.transform.position, value.transform.rotation};
    if (!candidate.replace_group(second, std::move(value))) return failure("The Bone could not be divided");
    // Its children move to the second half where they are; those on the tip stay joined.
    for (const auto& child : children) {
      const auto* local = candidate.transform_of(child);
      const bool joined = bone_of(candidate, child) && local && on_tip(local->position, group.bone->length);
      if (!candidate.hierarchy.move_hierarchy({child}, {board_id, second, candidate.children_of(second)->size()}, true))
        return failure("The Bone's children could not move");
      if (joined) {
        auto moved = *candidate.find_group(child);
        moved.transform.position = {half, 0};
        moved.transform.affine.reset();
        if (moved.bone) moved.bone->rest.position = moved.transform.position;
        (void)candidate.replace_group(child, std::move(moved));
      }
    }
    divided.emplace_back(id, second);
  }
  if (divided.empty()) return failure("Select the Bones to divide");
  // Divided partners pair their second halves; a Bone whose partner stayed whole leaves
  // its pair, so the other side keeps its shape.
  for (const auto& [bone, second] : divided) {
    const auto partner = candidate.rig_symmetry.partner_of(bone);
    if (!partner) continue;
    const auto other = std::ranges::find(divided, *partner, &std::pair<Uuid, Uuid>::first);
    if (other == divided.end()) (void)candidate.rig_symmetry.unpair(bone);
    else (void)candidate.rig_symmetry.pair({second, other->second, RigSymmetryKind::mirror, kRigChildReflection});
  }
  editor_.session_.document = std::move(candidate);
  settle_rig_structure();
  editor_.evaluate();
  // Bindings that follow a divided Bone follow both halves, captured at this pose.
  candidate = editor_.session_.document;
  for (const auto& bend : editor_.session_.document.bends()) {
    if (bend.kind != DeformerKind::rig_binding) continue;
    std::vector<Uuid> bones;
    bool touched = false;
    for (const auto& entry : bend.rig_binding.route) {
      bones.push_back(entry.bone);
      for (const auto& [bone, second] : divided)
        if (entry.bone == bone) bones.push_back(second), touched = true;
    }
    if (!touched) continue;
    if (auto problem = set_rig_binding_bones_on(candidate, editor_.session.evaluated_document(), editor_.evaluation_.evaluator(),
                                                editor_.timeline.current_frame(), bend.id, bones);
        !problem.empty()) {
      editor_.restore(before);
      return failure(std::move(problem));
    }
  }
  editor_.session_.document = std::move(candidate);
  settle_rig_structure();
  std::vector<Uuid> halves;
  for (const auto& [bone, second] : divided)
    if (std::ranges::find(editor_.session_.selection.ordered, bone) != editor_.session_.selection.ordered.end())
      halves.push_back(bone), halves.push_back(second);
  editor_.session_.selection = {halves, halves.back(), halves.back()};
  editor_.evaluate();
  editor_.push_history("Divide Bones", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::dissolve_selected_bones() {
  if (editor_.session_.transaction) return failure("Finish the active edit before dissolving Bones");
  const auto before = editor_.snapshot();
  auto candidate = editor_.session_.document;
  // With Mirror Bones on, partners dissolve too.
  auto bones = selected_bones_with_partners(candidate, editor_.session_.selection.ordered, rig_mirror_bones_);
  if (bones.empty()) return failure("Select the Bones to dissolve");
  // Bindings stop following them; a binding left without Bones is refused.
  std::vector<std::pair<Uuid, std::vector<Uuid>>> rebinds;
  for (const auto& bend : candidate.bends()) {
    if (bend.kind != DeformerKind::rig_binding) continue;
    std::vector<Uuid> kept;
    for (const auto& entry : bend.rig_binding.route)
      if (std::ranges::find(bones, entry.bone) == bones.end()) kept.push_back(entry.bone);
    if (kept.size() == bend.rig_binding.route.size()) continue;
    if (kept.empty())
      return failure("\"" + std::string(candidate.name_of(*candidate.parent_of(bend.id))) +
                     "\" would keep no Bone; delete its Rig Binding or keep one of its Bones");
    rebinds.emplace_back(bend.id, std::move(kept));
  }
  // Deepest first: each Bone's children move up to its parent where they are, then it goes.
  std::ranges::sort(bones, std::ranges::greater{}, [&](const Uuid& id) {
    int depth = 0;
    for (auto node = candidate.parent_of(id); node; node = candidate.parent_of(*node)) ++depth;
    return depth;
  });
  std::vector<Uuid> reached;  // parents that now reach their dissolved Bone's tip
  std::vector<Uuid> parents;  // selected afterwards, so the bone tools stay at hand
  for (const auto& id : editor_.session_.selection.ordered)
    if (const auto parent = candidate.parent_of(id);
        parent && bone_of(candidate, *parent) && std::ranges::find(bones, *parent) == bones.end() &&
        std::ranges::find(parents, *parent) == parents.end())
      parents.push_back(*parent);
  for (const auto& id : bones) {
    const auto* board = candidate.owning_artboard(id);
    const auto parent = candidate.parent_of(id);
    const auto* siblings = parent ? candidate.children_of(*parent) : board ? &board->children : nullptr;
    if (!board || !siblings) continue;
    const auto at = std::size_t(std::ranges::find(*siblings, id) - siblings->begin());
    const auto children = candidate.children_of(id) ? *candidate.children_of(id) : std::vector<Uuid>{};
    // Joined on its parent's tip with Bones joined on its own: the parent reaches its tip
    // so the chain stays connected, and everything else stays where it is.
    const bool reconnect = parent && joined_on(candidate, id, *parent) &&
                           std::ranges::any_of(children, [&](const Uuid& child) { return joined_on(candidate, child, id); });
    std::optional<Point> tip;
    std::vector<Placement> kept;
    if (reconnect) {
      tip = transform_point(*candidate.world_matrix(id), {bone_of(candidate, id)->length, 0});
      auto others = *siblings;
      std::erase(others, id);
      others.insert(others.end(), children.begin(), children.end());
      kept = placements_of(candidate, others);
    }
    if (!children.empty() && !candidate.hierarchy.move_hierarchy(children, {board->id, parent, at}, true))
      return failure("The Bone's children could not move up");
    if (!candidate.erase_nodes({id})) return failure("The Bone could not be dissolved");
    if (tip) {
      if (!place_tip(candidate, *parent, *tip)) return failure("The parent Bone could not reach the dissolved Bone's tip");
      for (const auto& placement : kept) keep_placement(candidate, placement);
      reached.push_back(*parent);
    }
  }
  // A parent that reached across while its partner did not leaves its pair, so the other
  // side keeps its shape.
  for (const auto& parent : reached)
    if (const auto partner = candidate.rig_symmetry.partner_of(parent);
        partner && std::ranges::find(reached, *partner) == reached.end())
      (void)candidate.rig_symmetry.unpair(parent);
  // Bindings over a parent that changed capture it again.
  for (const auto& bend : candidate.bends()) {
    if (bend.kind != DeformerKind::rig_binding || std::ranges::find(rebinds, bend.id, &decltype(rebinds)::value_type::first) != rebinds.end() ||
        std::ranges::none_of(bend.rig_binding.route, [&](const RigBindingBone& entry) {
          return std::ranges::find(reached, entry.bone) != reached.end();
        }))
      continue;
    std::vector<Uuid> route;
    for (const auto& entry : bend.rig_binding.route) route.push_back(entry.bone);
    rebinds.emplace_back(bend.id, std::move(route));
  }
  editor_.session_.document = std::move(candidate);
  settle_rig_structure();
  editor_.evaluate();
  candidate = editor_.session_.document;
  for (const auto& [binding, kept] : rebinds)
    if (auto problem = set_rig_binding_bones_on(candidate, editor_.session.evaluated_document(), editor_.evaluation_.evaluator(),
                                                editor_.timeline.current_frame(), binding, kept);
        !problem.empty()) {
      editor_.restore(before);
      return failure(std::move(problem));
    }
  editor_.session_.document = std::move(candidate);
  settle_rig_structure();
  editor_.session_.selection = parents.empty() ? SelectionState{} : SelectionState{parents, parents.back(), parents.back()};
  editor_.evaluate();
  editor_.push_history("Dissolve Bones", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::reverse_selected_bone_chain() {
  if (editor_.session_.transaction) return failure("Finish the active edit before reversing a chain");
  const auto before = editor_.snapshot();
  auto candidate = editor_.session_.document;
  std::vector<Uuid> selected;
  for (const auto& id : editor_.session_.selection.ordered)
    if (bone_of(candidate, id)) selected.push_back(id);
  if (selected.empty()) return failure("Select a Bone of the chain to reverse");
  const auto depth = [&](const Uuid& id) {
    int levels = 0;
    for (auto node = candidate.parent_of(id); node; node = candidate.parent_of(*node)) ++levels;
    return levels;
  };
  std::vector<Uuid> chain;
  if (selected.size() == 1) {
    // The chosen Bone is the new root, even when an unbranched line continues
    // below it. Descendants are not an implicit selection.
    chain = selected;
  } else {
    // Several: the line from the topmost to the deepest of them.
    std::ranges::sort(selected, {}, depth);
    for (std::optional<Uuid> node = selected.back(); node; node = candidate.parent_of(*node)) {
      if (!bone_of(candidate, *node)) break;
      chain.insert(chain.begin(), *node);
      if (*node == selected.front()) break;
    }
    if (chain.empty() || chain.front() != selected.front() ||
        std::ranges::any_of(selected, [&](const Uuid& id) { return std::ranges::find(chain, id) == chain.end(); }))
      return failure("Select Bones along one parent-to-child chain");
  }
  // Rerooting has one chosen root, including with Mirror Bones on. A reversed
  // Bone leaves its pair; unaffected branches retain compatible pairs below.
  for (const auto& id : chain) (void)candidate.rig_symmetry.unpair(id);
  // Where each Bone and paired Bone's parent was, to find what the reversal reframed.
  std::unordered_map<Uuid, std::pair<std::optional<Uuid>, std::optional<AffineTransform>>> frames;
  std::unordered_map<Uuid, AffineTransform> worlds;
  for (const auto& group : candidate.groups())
    if (group.bone) {
      frames[group.id] = {candidate.parent_of(group.id), parent_world(candidate, group.id)};
      if (const auto world = candidate.world_matrix(group.id)) worlds[group.id] = *world;
    }
  if (!reverse_chain(candidate, chain))
    return failure("The chain could not be reversed");
  // Pairs whose parent changed or turned mirror in their new parent's space.
  const auto reframed = [&](const Uuid& id) {
    const auto was = frames.find(id);
    return was == frames.end() || was->second.first != candidate.parent_of(id) ||
           was->second.second != parent_world(candidate, id);
  };
  for (const auto pair : std::vector<RigSymmetryPair>(candidate.rig_symmetry.all())) {
    if (pair.kind != RigSymmetryKind::mirror || !bone_of(candidate, pair.first) || !bone_of(candidate, pair.second) ||
        (!reframed(pair.first) && !reframed(pair.second)))
      continue;
    const auto first = candidate.parent_of(pair.first), second = candidate.parent_of(pair.second);
    std::optional<RigReflection> reflection;
    if (first == second) reflection = bisector_reflection(candidate, pair.first, pair.second);
    else if (first && candidate.rig_symmetry.partner_of(*first) == second) reflection = kRigChildReflection;
    if (reflection) (void)candidate.rig_symmetry.pair({pair.first, pair.second, pair.kind, *reflection});
    else (void)candidate.rig_symmetry.unpair(pair.first);
  }
  // Bones whose world frame changed (the reversed ones and any turned above them).
  std::vector<Uuid> turned;
  for (const auto& [id, world] : worlds)
    if (const auto now = candidate.world_matrix(id); !now || !(*now == world)) turned.push_back(id);
  editor_.session_.document = std::move(candidate);
  settle_rig_structure();
  editor_.evaluate();
  // Bindings over the reversed Bones capture them again.
  candidate = editor_.session_.document;
  for (const auto& bend : editor_.session_.document.bends()) {
    if (bend.kind != DeformerKind::rig_binding) continue;
    std::vector<Uuid> bones;
    for (const auto& entry : bend.rig_binding.route) bones.push_back(entry.bone);
    if (std::ranges::none_of(bones, [&](const Uuid& bone) { return std::ranges::find(turned, bone) != turned.end(); }))
      continue;
    if (auto problem = set_rig_binding_bones_on(candidate, editor_.session.evaluated_document(), editor_.evaluation_.evaluator(),
                                                editor_.timeline.current_frame(), bend.id, bones);
        !problem.empty()) {
      editor_.restore(before);
      return failure(std::move(problem));
    }
  }
  editor_.session_.document = std::move(candidate);
  settle_rig_structure();
  editor_.evaluate();
  editor_.push_history("Reverse Chain", before);
  return {true, {}};
}

void DrawingLayerCommands::settle_rig_structure() {
  // A pair that mirrors inside its parents' frames needs those parents paired too.
  auto& doc = editor_.session_.document;
  for (const auto pair : std::vector<RigSymmetryPair>(doc.rig_symmetry.all())) {
    const auto first = doc.parent_of(pair.first), second = doc.parent_of(pair.second);
    if (pair.kind == RigSymmetryKind::mirror && first != second && (!first || doc.rig_symmetry.partner_of(*first) != second))
      (void)doc.rig_symmetry.unpair(pair.first);
  }
  if (rig_setup_mode()) record_rig_setup();
  rig_symmetry_baseline_.reset();
}

}  // namespace vecto::core
