#include "vecto/core/automation_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/raster_family.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

// API-005: object editing and artboards over explicit targets through the desktop's commands.
namespace vecto::core {
namespace {
bool blank(std::string_view text) { return text.find_first_not_of(" \t\r\n") == std::string_view::npos; }

// Duplicates keep their source's structure, so the copy subtree pairs with the source subtree.
void map_subtree(const Document& document, const Uuid& source, const Uuid& copy, ObjectEditReceipt& receipt) {
  const auto* from = document.children_of(source);
  const auto* to = document.children_of(copy);
  if (!from || !to || from->size() != to->size()) return;
  for (std::size_t i = 0; i < from->size(); ++i) {
    if (receipt.duplicated.size() == kDuplicateMapping) { receipt.mapping_truncated = true; return; }
    receipt.duplicated.emplace_back((*from)[i], (*to)[i]);
    map_subtree(document, (*from)[i], (*to)[i], receipt);
  }
}
}  // namespace

ObjectEditReceipt AutomationCommands::edit_objects(const AutomationState& expected, const ObjectEditRequest& request) {
  auto& session = editor_.session_;
  ObjectEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kObjectTargets)
    return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 256 objects"});
  const auto kind = request.kind;
  if (kind == ObjectEditKind::rename && (blank(request.name) || request.name.size() > kObjectNameBytes))
    return finish(LifecycleRefusal{"invalid_request", "Names are nonblank and at most 256 bytes"});
  if (request.frame && ((kind != ObjectEditKind::enabled && kind != ObjectEditKind::visibility) || !std::isfinite(*request.frame)))
    return finish(LifecycleRefusal{"invalid_request", "Only enabled and visibility key at a finite frame"});
  if (kind == ObjectEditKind::locks && request.lock_mask.bits == 0)
    return finish(LifecycleRefusal{"invalid_request", "Name at least one lock scope"});

  const auto& document = session.document;
  const std::string_view property = kind == ObjectEditKind::enabled ? kNodeEnabled : kNodeVisibility;
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& text : request.targets) {
    const auto refuse = [&](const char* code) { receipt.refused.push_back({text, {}, code}); };
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refuse("not_found"); continue; }
    const auto id = found->second;
    if (std::ranges::find(ids, id) != ids.end()) { refuse("duplicate"); continue; }
    if ((kind == ObjectEditKind::rename && !document.object_of(id)) || (kind == ObjectEditKind::enabled && !document.enabled_of(id))) {
      refuse("not_applicable"); continue;
    }
    if (kind == ObjectEditKind::remove && document.effective_lock(id, LockScope::hierarchy)) { refuse("locked"); continue; }
    // Protect Alpha belongs to Paint Layers and Drawing Layers only.
    if (kind == ObjectEditKind::locks && request.lock_mask.protects_alpha()) {
      const auto* group = document.find_group(id);
      if (!document.raster.find_paint_layer(id) && !(group && group->drawing_sheet)) { refuse("not_applicable"); continue; }
    }
    if (request.frame) {
      if (!animatable_property_type(document, id, property)) { refuse("not_animatable"); continue; }
      if (auto refusal = selected_layer_channel_refusal(document, id, property); !refusal.empty())
        return finish(LifecycleRefusal{"refused_targets", std::move(refusal)});
      if (const auto* track = document.find_container_animation_track(id, property); track && !track->enabled) { refuse("track_disabled"); continue; }
    }
    ids.push_back(id);
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});

  // Unchanged targets are filtered out, so a no-op call commits without an undo step.
  const auto apply_locks = [&](LockScopes locks) {
    locks.bits = static_cast<std::uint8_t>((locks.bits & ~request.lock_mask.bits) | (request.locks.bits & request.lock_mask.bits));
    return locks;
  };
  const auto enabled_differs = [&](const Uuid& id) {
    const auto* track = document.find_container_animation_track(id, kNodeEnabled);
    const auto& current = track && track->enabled ? editor_.session.evaluated_document() : document;
    return current.enabled_of(id) != request.enabled;
  };
  const auto visibility_differs = [&](const Uuid& id) {
    const auto* track = document.find_container_animation_track(id, kNodeVisibility);
    const auto& current = track && track->enabled ? editor_.session.evaluated_document() : document;
    return current.visibility_of(id) != request.visibility;
  };
  std::vector<Uuid> changing;
  for (const auto& id : ids) {
    const bool differs = request.frame || kind == ObjectEditKind::duplicate || kind == ObjectEditKind::remove ||
        kind == ObjectEditKind::instance ||
        (kind == ObjectEditKind::rename && document.object_of(id)->name != request.name) ||
        (kind == ObjectEditKind::enabled && enabled_differs(id)) ||
        (kind == ObjectEditKind::visibility && visibility_differs(id)) ||
        (kind == ObjectEditKind::locks && document.locks_of(id).value_or(LockScopes{}) != apply_locks(document.locks_of(id).value_or(LockScopes{})));
    if (differs) changing.push_back(id);
  }
  receipt.committed = true;
  if (changing.empty()) return finish();

  const auto history = session.history_revision;
  const auto roots = document.hierarchy_roots(ids);
  auto& hierarchy = editor_.hierarchy;
  ActionResult result;
  if (request.frame) {
    receipt.label = "Key Properties";
    const AnimationValue value = kind == ObjectEditKind::enabled ? AnimationValue{request.enabled}
                                                                 : AnimationValue{static_cast<std::int64_t>(request.visibility)};
    result = editor_.structural_action(receipt.label, [&] {
      return std::ranges::all_of(changing, [&](const Uuid& id) {
        return session.document.upsert_animation_key(id, std::string(property), *request.frame, value,
                                                     AnimationInterpolation::step).has_value();
      });
    });
  } else switch (kind) {
    case ObjectEditKind::rename:
      receipt.label = changing.size() == 1 ? "Rename Object" : "Rename Selection";
      result = changing.size() == 1 ? hierarchy.rename_object(changing.front(), request.name)
                                    : hierarchy.rename_nodes(changing, request.name);
      break;
    case ObjectEditKind::duplicate:
      receipt.label = "Duplicate Objects";
      result = hierarchy.duplicate_objects(ids, ids.back());
      break;
    case ObjectEditKind::remove:
      receipt.label = "Delete";
      result = hierarchy.delete_nodes(ids);
      break;
    case ObjectEditKind::enabled:
      receipt.label = request.enabled ? "Enable Node" : "Bypass Node";
      result = hierarchy.set_nodes_enabled(changing, request.enabled);
      break;
    case ObjectEditKind::visibility:
      receipt.label = "Set Visibility";
      result = hierarchy.set_target_visibility(changing, request.visibility);
      break;
    case ObjectEditKind::locks:
      receipt.label = "Set Lock";
      result = hierarchy.set_target_locks(changing, request.lock_mask, request.locks);
      break;
    case ObjectEditKind::instance:
      receipt.label = "Create Linked Instances";
      result = editor_.creation.create_instances(ids, ids.back());
      break;
  }
  if (!result.ok) {
    receipt.committed = false;
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  receipt.history_recorded = session.history_revision != history;
  receipt.changed = changing;
  if (kind == ObjectEditKind::instance) {
    // One linked Instance per target root, selected in root order, as on the desktop.
    receipt.created = session.selection.ordered;
    if (receipt.created.size() == roots.size())
      for (std::size_t i = 0; i < roots.size() && i < kDuplicateMapping; ++i) receipt.duplicated.emplace_back(roots[i], receipt.created[i]);
  }
  if (kind == ObjectEditKind::duplicate) {
    // The desktop selects the copies, one per duplicated root, in root order.
    receipt.created = session.selection.ordered;
    if (receipt.created.size() == roots.size())
      for (std::size_t i = 0; i < roots.size() && !receipt.mapping_truncated; ++i) {
        if (receipt.duplicated.size() == kDuplicateMapping) { receipt.mapping_truncated = true; break; }
        receipt.duplicated.emplace_back(roots[i], receipt.created[i]);
        map_subtree(session.document, roots[i], receipt.created[i], receipt);
      }
  }
  return finish();
}

ArtboardEditReceipt AutomationCommands::edit_artboard(const AutomationState& expected, const ArtboardEditRequest& request) {
  auto& session = editor_.session_;
  ArtboardEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  const auto& boards = session.document.artboards();
  const ArtboardIntent* board{};
  std::size_t position{};
  if (kind != ArtboardEditKind::create && kind != ArtboardEditKind::columns && kind != ArtboardEditKind::move) {
    const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == request.target; });
    if (found == boards.end()) return finish(LifecycleRefusal{"not_found", "The artboard does not exist"});
    board = &*found;
    position = static_cast<std::size_t>(found - boards.begin());
    receipt.artboard = board->id;
  }
  bool unchanged{};
  std::vector<Uuid> fit_objects;
  // place / storyboard kinds: the resolved source, hierarchy position and shot IDs.
  const auto& document = session.document;
  const auto find_board = [&](const std::string& text) -> const ArtboardIntent* {
    const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == text; });
    return found == boards.end() ? nullptr : &*found;
  };
  const auto structure_locked = [&] {
    return board && (board->locks.contains(LockScope::full_branch) || board->locks.contains(LockScope::hierarchy));
  };
  Uuid place_source;
  HierarchyTarget place_target;
  std::vector<Uuid> shot_ids;
  ShotEdit shot_edit;
  std::vector<Uuid> moved_artboards;
  switch (kind) {
    case ArtboardEditKind::columns:
      if (request.columns < 1 || request.columns > kMaximumArtboardColumns)
        return finish(LifecycleRefusal{"out_of_range", "The artboard grid has 1 to 64 columns"});
      unchanged = document.artboard_columns() == request.columns;
      break;
    case ArtboardEditKind::move: {
      if (request.artboards.empty()) return finish(LifecycleRefusal{"invalid_request", "Name at least one artboard"});
      if (request.artboards.size() > kHierarchyTargets)
        return finish(LifecycleRefusal{"limit_exceeded", "Name at most 256 artboards"});
      for (const auto& text : request.artboards) {
        const auto* found = find_board(text);
        if (!found) return finish(LifecycleRefusal{"not_found", "An artboard does not exist"});
        if (std::ranges::find(moved_artboards, found->id) != moved_artboards.end())
          return finish(LifecycleRefusal{"invalid_request", "Name each artboard once"});
        moved_artboards.push_back(found->id);
      }
      if (request.index != kArtboardIndexEnd && request.index > boards.size() - moved_artboards.size())
        return finish(LifecycleRefusal{"out_of_range", "The grid position is out of range"});
      break;
    }
    case ArtboardEditKind::place: {
      const auto* source = find_board(request.source);
      if (!source) return finish(LifecycleRefusal{"not_found", "The source artboard does not exist"});
      if (source->id == board->id) return finish(LifecycleRefusal{"cycle", "An artboard cannot be placed into itself"});
      if (structure_locked()) return finish(LifecycleRefusal{"locked", "The artboard is locked"});
      place_source = source->id;
      place_target.artboard = board->id;
      const auto* children = &board->children;
      if (!request.parent.empty()) {
        if (!is_uuid_v7(request.parent) || !document.contains_node(Uuid{request.parent}))
          return finish(LifecycleRefusal{"not_found", "The parent does not exist"});
        const Uuid parent{request.parent};
        if (document.owning_artboard(parent) != board)
          return finish(LifecycleRefusal{"invalid_request", "The parent must be on the target artboard"});
        if (document.effective_lock(parent, LockScope::hierarchy, true))
          return finish(LifecycleRefusal{"locked", "The parent is locked"});
        place_target.parent = parent;
        children = document.children_of(parent);
      }
      const auto count = children ? children->size() : std::size_t{};
      if (request.index != kArtboardIndexEnd && request.index > count)
        return finish(LifecycleRefusal{"out_of_range", "The placement index is out of range"});
      place_target.index = request.index == kArtboardIndexEnd ? count : request.index;
      break;
    }
    case ArtboardEditKind::add_shots:
      if (request.sources.empty()) return finish(LifecycleRefusal{"invalid_request", "Name at least one source artboard"});
      if (request.sources.size() > kStoryboardShots)
        return finish(LifecycleRefusal{"limit_exceeded", "Add at most 256 shots at once"});
      for (const auto& text : request.sources) {
        const auto* source = find_board(text);
        if (!source) return finish(LifecycleRefusal{"not_found", "A source artboard does not exist"});
        if (source->id == board->id) return finish(LifecycleRefusal{"cycle", "A board cannot be one of its own shots"});
        shot_ids.push_back(source->id);
      }
      if (structure_locked()) return finish(LifecycleRefusal{"locked", "The board is locked"});
      break;
    case ArtboardEditKind::new_shot:
      if (structure_locked()) return finish(LifecycleRefusal{"locked", "The board is locked"});
      break;
    case ArtboardEditKind::reorder_shots:
    case ArtboardEditKind::shot: {
      const auto current = editor_.artboards.storyboard_shots(board->id);
      if (request.shots.size() > kStoryboardShots) return finish(LifecycleRefusal{"limit_exceeded", "Name at most 256 shots"});
      for (const auto& text : request.shots) {
        const auto found = std::ranges::find_if(current, [&](const Uuid& id) { return id.text() == text; });
        if (found == current.end()) return finish(LifecycleRefusal{"not_found", "A shot is not on the target board"});
        if (std::ranges::find(shot_ids, *found) != shot_ids.end())
          return finish(LifecycleRefusal{"invalid_request", "Name each shot once"});
        shot_ids.push_back(*found);
      }
      if (kind == ArtboardEditKind::reorder_shots) {
        if (shot_ids.size() != current.size()) return finish(LifecycleRefusal{"invalid_request", "Name every shot of the board once"});
        if (structure_locked()) return finish(LifecycleRefusal{"locked", "The board is locked"});
        // An order change moves every shot.
        for (const auto& id : current)
          if (document.effective_lock(id, LockScope::full_branch)) return finish(LifecycleRefusal{"locked", "A shot is locked"});
        break;
      }
      if (shot_ids.size() != 1) return finish(LifecycleRefusal{"invalid_request", "Name exactly one shot"});
      const bool timing = request.start || request.length;
      if (!request.shot_name && !request.action && !request.dialogue && !request.voice && request.details.empty() && !timing)
        return finish(LifecycleRefusal{"invalid_request", "Change at least one of the shot's fields"});
      if (request.shot_name && (request.shot_name->size() > 256 ||
          std::ranges::all_of(*request.shot_name, [](unsigned char c) { return std::isspace(c) != 0; })))
        return finish(LifecycleRefusal{"invalid_request", "A shot name is a nonblank string of at most 256 bytes"});
      if ((request.action && request.action->size() > kMaximumShotText) ||
          (request.dialogue && request.dialogue->size() > kMaximumShotText))
        return finish(LifecycleRefusal{"limit_exceeded", "Shot action and dialogue are at most 4096 bytes each"});
      if (request.voice && !valid_shot_voice(*request.voice))
        return finish(LifecycleRefusal{"invalid_request", "voice is a voice id such as af_heart, or empty for none"});
      if (request.length && (!std::isfinite(*request.length) || *request.length <= 0 || *request.length > kShotMaximumSeconds))
        return finish(LifecycleRefusal{"out_of_range", "A shot lasts more than zero and at most 1e6 seconds"});
      if (request.start && (!std::isfinite(*request.start) || std::abs(*request.start) > kShotMaximumSeconds))
        return finish(LifecycleRefusal{"out_of_range", "A shot starts within 1e6 seconds of zero"});
      // A timing change moves other shots; text and details change only the named one.
      for (const auto& id : timing ? current : shot_ids)
        if (document.effective_lock(id, LockScope::full_branch)) return finish(LifecycleRefusal{"locked", "A shot is locked"});
      const auto& composition = *document.find_group(shot_ids.front())->composition;
      shot_edit.name = request.shot_name;
      shot_edit.action = request.action;
      shot_edit.dialogue = request.dialogue;
      shot_edit.voice = request.voice;
      shot_edit.start_seconds = request.start;
      shot_edit.length_seconds = request.length;
      if (!request.details.empty()) {
        auto details = composition.details;
        for (const auto& [group, value] : request.details) details[std::size_t(group)] = value;
        if (!valid_shot_details(details))
          return finish(LifecycleRefusal{"invalid_request", "Choose listed shot details"});
        shot_edit.details = details;
      }
      break;
    }
    case ArtboardEditKind::fit:
      if (request.objects.size() > kHierarchyTargets)
        return finish(LifecycleRefusal{"limit_exceeded", "Name at most 256 objects"});
      for (const auto& text : request.objects) {
        const auto& nodes = session.document.visible_order();
        const auto found = std::ranges::find_if(nodes, [&](const Uuid& id) { return id.text() == text; });
        if (found == nodes.end()) return finish(LifecycleRefusal{"not_found", "An object does not exist"});
        if (session.document.owning_artboard(*found) != board)
          return finish(LifecycleRefusal{"invalid_request", "Every object must be on the target artboard"});
        fit_objects.push_back(*found);
      }
      break;
    case ArtboardEditKind::rename:
      if (blank(request.name) || request.name.size() > kArtboardNameBytes)
        return finish(LifecycleRefusal{"invalid_request", "Names are nonblank and at most 256 bytes"});
      unchanged = board->name == request.name;
      break;
    case ArtboardEditKind::resize:
      if (!std::isfinite(request.width) || !std::isfinite(request.height) || request.width <= 0 || request.height <= 0 ||
          request.width > kArtboardMaximumSize || request.height > kArtboardMaximumSize)
        return finish(LifecycleRefusal{"out_of_range", "Artboard sizes are finite, positive and at most 1e6"});
      unchanged = board->width == request.width && board->height == request.height;
      break;
    case ArtboardEditKind::reorder:
      if (request.index >= boards.size()) return finish(LifecycleRefusal{"out_of_range", "The artboard index is out of range"});
      unchanged = position == request.index;
      break;
    case ArtboardEditKind::remove:
      if (boards.size() == 1) return finish(LifecycleRefusal{"final_artboard", "The final artboard cannot be deleted"});
      break;
    case ArtboardEditKind::background:
      if (!request.transparent && !request.seamless)
        return finish(LifecycleRefusal{"invalid_request", "Name a page setting to change"});
      if (request.transparent && request.seamless)
        return finish(LifecycleRefusal{"invalid_request", "Change one page setting per call"});
      if (board->locks.contains(LockScope::full_branch)) return finish(LifecycleRefusal{"locked", "The artboard is locked"});
      unchanged = request.transparent ? board->transparent_background == *request.transparent
                                      : board->seamless == *request.seamless;
      break;
    case ArtboardEditKind::activate:
      unchanged = board->id == session.active_artboard_id;
      break;
    case ArtboardEditKind::create:
    case ArtboardEditKind::duplicate:
      break;
  }
  receipt.committed = true;
  if (unchanged) return finish();

  const auto history = session.history_revision;
  const Uuid target = receipt.artboard;  // a copy: commands mutate the artboard list
  auto& artboards = editor_.artboards;
  ActionResult result;
  switch (kind) {
    case ArtboardEditKind::create:
      receipt.label = "Create Artboard";
      receipt.artboard = make_uuid_v7();
      result = artboards.create_artboard(receipt.artboard);
      break;
    case ArtboardEditKind::duplicate:
      receipt.label = "Duplicate Artboard";
      receipt.artboard = make_uuid_v7();
      result = artboards.duplicate_artboard(target, receipt.artboard);
      break;
    case ArtboardEditKind::activate: result = artboards.activate_artboard(target); break;
    case ArtboardEditKind::rename:
      receipt.label = "Rename Artboard";
      result = artboards.rename_artboard(target, request.name);
      break;
    case ArtboardEditKind::resize:
      receipt.label = "Resize Artboard";
      result = artboards.resize_artboard(target, request.width, request.height, request.anchor);
      break;
    case ArtboardEditKind::reorder:
      receipt.label = "Reorder Artboard";
      result = artboards.reorder_artboard(target, request.index);
      break;
    case ArtboardEditKind::remove:
      receipt.label = "Delete Artboard";
      result = artboards.delete_artboard(target);
      break;
    case ArtboardEditKind::background:
      if (request.seamless) {
        receipt.label = "Artboard Seamless";
        result = artboards.set_artboard_seamless(target, *request.seamless);
        break;
      }
      receipt.label = "Artboard Background";
      result = artboards.set_artboard_background(target, std::nullopt, request.transparent);
      break;
    case ArtboardEditKind::fit:
      receipt.label = fit_objects.empty() ? "Resize Artboard to All" : "Resize Artboard to Selected";
      result = artboards.fit_artboard(target, fit_objects);
      break;
    case ArtboardEditKind::place:
      receipt.label = "Place Artboard";
      result = artboards.place_artboard_at(place_source, place_target);
      break;
    case ArtboardEditKind::add_shots:
      receipt.label = shot_ids.size() == 1 ? "Add Shot" : "Add Shots";
      result = artboards.add_shots(target, shot_ids, request.index);
      break;
    case ArtboardEditKind::new_shot:
      receipt.label = "New Shot";
      receipt.artboard = make_uuid_v7();
      result = artboards.new_shot(target, request.index, receipt.artboard);
      break;
    case ArtboardEditKind::reorder_shots:
      receipt.label = "Reorder Shots";
      result = artboards.reorder_shots(target, shot_ids);
      break;
    case ArtboardEditKind::columns:
      receipt.label = "Change Artboard Columns";
      result = artboards.set_artboard_columns(request.columns);
      break;
    case ArtboardEditKind::move:
      receipt.label = moved_artboards.size() == 1 ? "Move Artboard" : "Move Artboards";
      result = artboards.move_artboards(moved_artboards,
          request.index == kArtboardIndexEnd ? boards.size() : request.index);
      break;
    case ArtboardEditKind::shot:
      receipt.label = "Edit Shot";
      result = artboards.edit_shot(shot_ids.front(), shot_edit);
      break;
  }
  if (!result.ok) {
    receipt.committed = false;
    if (kind == ArtboardEditKind::new_shot) receipt.artboard = target;
    const bool cycle = result.message.find("cycle") != std::string::npos;
    return finish(LifecycleRefusal{cycle ? "cycle" : "operation_failed", result.message});
  }
  receipt.history_recorded = session.history_revision != history;
  // The desktop selects the new Artboard Instances, in shot order.
  if (kind == ArtboardEditKind::place || kind == ArtboardEditKind::add_shots || kind == ArtboardEditKind::new_shot)
    receipt.created = session.selection.ordered;
  // Already fitting, shots already in that order or a shot already so, change nothing.
  receipt.changed = (kind != ArtboardEditKind::fit && kind != ArtboardEditKind::reorder_shots &&
                     kind != ArtboardEditKind::move && kind != ArtboardEditKind::shot) ||
                     receipt.history_recorded;
  if (!receipt.history_recorded) receipt.label.clear();
  return finish();
}

}  // namespace vecto::core
