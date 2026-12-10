#include "vecto/core/editor_core.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/hierarchy_animation.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <unordered_set>
namespace vecto::core {
namespace {
ArtboardCompositionIntent placement_for(const Document& document, const Uuid& source, const Uuid& parent) {
  ArtboardCompositionIntent value; value.source = source;
  const auto& from = document.timeline(source); const auto& to = document.timeline(parent);
  value.in_seconds = to.playback_start / to.fps;
  value.out_seconds = (double(to.playback_end) + 1) / to.fps;
  value.source_offset_seconds = from.playback_start / from.fps;
  return value;
}
#include "composition_extraction_preflight.inc"
}
ActionResult ArtboardCommands::place_artboard(const Uuid& source, CreationMode mode) {
  if (!editor_.session_.document.find_artboard(source)) return {false, "Choose a source artboard"};
  const auto value = placement_for(editor_.session_.document, source, editor_.session_.active_artboard_id);
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional, false, nullptr, &value);
}
ActionResult ArtboardCommands::place_artboard_at(const Uuid& source, const HierarchyTarget& target) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false, "Finish the current edit first"};
  const auto* board = editor_.session_.document.find_artboard(source);
  if (!board) return {false, "Choose a source artboard"};
  if (source == target.artboard) return {false, "An artboard cannot be placed into itself"};
  auto candidate = editor_.session_.document;
  const auto id = candidate.create_group(target, {}, board->name);
  const auto* group = candidate.find_group(id);
  if (!group) return {false, "That position cannot accept an Artboard Instance"};
  auto value = *group;
  value.composition = placement_for(candidate, source, target.artboard);
  value.blend_mode = BlendMode::normal;
  if (!candidate.replace_group(id, value) || !candidate.finite())
    return {false, "That placement would create a composition dependency cycle"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = {id};
  editor_.session_.selection.primary = id;
  editor_.session_.selection.range_anchor = id;
  editor_.evaluate();
  editor_.push_history("Place Artboard", before);
  return {true, {}};
}

ActionResult ArtboardCommands::open_artboard(const Uuid& placement) {
  if (editor_.session_.transaction) return {false, "Finish the current edit before opening an artboard"};
  const auto* group = editor_.session_.document.find_group(placement);
  if (!group || !group->composition) return {false, "Select an Artboard Instance"};
  const auto source = group->composition->source;
  auto result = activate_artboard(source);
  if (result.ok) editor_.session_.selection = {};
  return result;
}
ActionResult ArtboardCommands::set_composition_sources(const std::vector<Uuid>& ids, const Uuid& source) {
  if (editor_.session_.transaction || ids.empty() || !editor_.session_.document.find_artboard(source)) return {false, "Choose an available source artboard"};
  auto candidate = editor_.session_.document;
  for (const auto& id : ids) {
    const auto* group = candidate.find_group(id);
    if (!group || !group->composition || candidate.effective_lock(id, LockScope::full_branch)) return {false, "Artboard Instance is unavailable or locked"};
    auto copy = *group; copy.composition->source = source;
    if (!candidate.replace_group(id, std::move(copy))) return {false, "That source would create a composition dependency cycle"};
  }
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate); editor_.evaluate(); editor_.push_history("Change Artboard Source", before);
  return {true, {}};
}
ActionResult ArtboardCommands::create_artboard_from_selection(std::string name) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return {false, "Finish the current edit first"};
  auto roots = editor_.session_.document.hierarchy_roots(editor_.session_.selection.ordered);
  if (const auto result = extraction_preflight(editor_.session_.document, roots); !result.ok) return result;
  const auto* board = editor_.session_.document.owning_artboard(roots.front());
  const auto board_id = board->id; const auto parent = editor_.session_.document.parent_of(roots.front());
  const auto& siblings = parent ? *editor_.session_.document.children_of(*parent) : board->children;
  std::ranges::sort(roots, {}, [&](const Uuid& id) { return std::ranges::find(siblings, id) - siblings.begin(); });
  const auto index = std::size_t(std::ranges::find(siblings, roots.front()) - siblings.begin());
  auto candidate = editor_.session_.document; const auto source = make_uuid_v7();
  if (!candidate.create_artboard_after(board_id, source, std::move(name))) return {false, "Artboard creation failed"};
  auto new_board = *candidate.find_artboard(source); new_board.transparent_background = true; new_board.editorial.reset();
  if (!candidate.replace_artboard(new_board) || !candidate.hierarchy.move_hierarchy_animated(roots,
      {source, {}, 0, true}, HierarchyAnimationMode::keep_local, editor_.timeline_.current_frame))
    return {false, "The selected hierarchy cannot be extracted without changing its animation"};
  const auto id = candidate.create_group({board_id, parent, index}, {}, new_board.name);
  const auto* group = candidate.find_group(id);
  if (!group) return {false, "The parent cannot accept an Artboard Instance"};
  auto value = *group; value.composition = placement_for(candidate, source, board_id); value.blend_mode = BlendMode::normal;
  if (!candidate.replace_group(id, value) || !candidate.finite()) return {false, "Extraction would leave an invalid dependency"};
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  editor_.session_.selection.ordered = {id}; editor_.session_.selection.primary = id; editor_.session_.selection.range_anchor = id;
  editor_.evaluate(); editor_.push_history("Create Artboard from Selection", before); return {true, {}};
}
ActionResult ArtboardCommands::make_artboard_unique(const Uuid& placement) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return {false, "Finish the current edit first"};
  const auto* group = editor_.session_.document.find_group(placement);
  if (!group || !group->composition || editor_.session_.document.effective_lock(placement, LockScope::full_branch)) return {false, "Select an unlocked Artboard Instance"};
  const auto source = group->composition->source; const auto* board = editor_.session_.document.find_artboard(source);
  if (!board) return {false, "Source artboard is missing"};
  const auto children = board->children; auto candidate = editor_.session_.document; const auto id = make_uuid_v7();
  if (!candidate.create_artboard_after(source, id, board->name + " copy")) return {false, "Could not duplicate the source artboard"};
  const auto copies = children.empty() ? std::vector<Uuid>{} : candidate.hierarchy.duplicate_hierarchy(children, {id, {}, 0, true});
  if (copies.size() != children.size() || !copy_artboard_identity(candidate, source, id, children, copies))
    return {false, "Could not duplicate the source dependencies"};
  for (const auto& track : editor_.session_.document.base_animation_tracks())
    if (track.owner == source && !candidate.paste_animation_track(track, {id, track.property})) return {false, "Could not duplicate source animation"};
  auto replacement = *candidate.find_group(placement); replacement.composition->source = id;
  if (!candidate.replace_group(placement, replacement) || !candidate.finite()) return {false, "Source duplication produced an invalid dependency"};
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate); editor_.evaluate(); editor_.push_history("Make Artboard Unique", before);
  return {true, {}};
}
ActionResult ArtboardCommands::stream_composition_timing(const std::vector<CompositionTimingEdit>& edits) {
  if (!editor_.session_.transaction || edits.empty()) return {false, "Timing edits require an active transaction"};
  const auto before = editor_.session_.document;
  for (const auto& edit : edits) {
    const auto* group = editor_.session_.document.find_group(edit.id);
    if (!group || !group->composition || std::ranges::find(editor_.session_.transaction->captured_targets, edit.id) == editor_.session_.transaction->captured_targets.end()) {
      editor_.session_.document = before; editor_.evaluate(); return {false, "Artboard Instance is unavailable"};
    }
    const auto result = editor_.apply_edits({{"composition.in", edit.timing.in_seconds}, {"composition.out", edit.timing.out_seconds},
        {"composition.offset", edit.timing.source_offset_seconds}}, {edit.id});
    if (!result.ok) { editor_.session_.document = before; editor_.evaluate(); return result; }
  }
  editor_.session_.transaction->position_feedback_excluded = true;
  return {true, {}};
}
} // namespace vecto::core
