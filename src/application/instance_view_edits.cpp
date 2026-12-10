// INSTANCE-002 view nodes: a selected Instance is inspected at its source's root with
// that Instance's overrides; source settings edit as its overrides, the source stays intact.
#include "vecto/core/editor_core.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/instance_overrides.hpp"
#include "vecto/core/instance_view_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

// The Instance with only its overrides of `target`, which the displayed frame writes in.
InstanceIntent overrides_of(const InstanceIntent& instance, const Uuid& target) {
  InstanceIntent result = instance;
  std::erase_if(result.overrides, [&](const InstanceOverride& value) {
    return value.path.size() != 1 || value.path.front() != target;
  });
  return result;
}

// The node's own intent and appearance are unchanged between the documents.
bool same_node(const Document& before, const Document& after, const Uuid& id) {
  bool visited = false, same = false;
  before.visit_node(id, [&](const auto& value) {
    visited = true;
    const auto* other = after.find_node<std::decay_t<decltype(value)>>(id);
    if constexpr (requires { *other == value; }) same = other && *other == value;
    else same = other != nullptr;  // kinds without equality never host view-node edits
  });
  if (!visited) return !after.contains_node(id);
  const auto* a = before.appearance.appearance_of(id);
  const auto* b = after.appearance.appearance_of(id);
  if (!same || (a == nullptr) != (b == nullptr) || (a && !(*a == *b))) return false;
  // Its Styles' FX, which an Instance cannot localize.
  for (const auto& tag_id : a ? a->style_tags : std::vector<Uuid>{}) {
    const auto* tag = before.appearance.find_style_tag(tag_id);
    const auto* x = tag ? before.appearance.find_style_definition(tag->definition) : nullptr;
    const auto* y = tag ? after.appearance.find_style_definition(tag->definition) : nullptr;
    if ((x == nullptr) != (y == nullptr) || (x && !(*x == *y))) return false;
  }
  return true;
}

// The selected Instances seen at their sources' roots: every selected node must be one.
std::vector<ViewNodeRef> instance_view_nodes(const Document& document, const SelectionState& selection) {
  std::vector<ViewNodeRef> result;
  for (const auto& id : selection.ordered) {
    const auto* instance = document.find_instance(id);
    if (!instance || !document.contains_node(instance->source)) return {};
    result.push_back({id, {instance->source}});
  }
  return result;
}

void collect_subtree(const Document& document, const Uuid& root, std::vector<Uuid>& out) {
  if (std::ranges::find(out, root) != out.end()) return;
  out.push_back(root);
  if (const auto* children = document.children_of(root))
    for (const auto& child : *children) collect_subtree(document, child, out);
}

AnimationInterpolation key_interpolation(const AnimationValue& value, AnimationInterpolation fallback) {
  return std::holds_alternative<double>(value) || std::holds_alternative<Color>(value) ? fallback
                                                                                       : AnimationInterpolation::step;
}

// Removes the selected overrides of the Instances and their tracks.
template <class Remove>
ActionResult remove_overrides(EditorCore& editor, const std::vector<Uuid>& instances, std::string label,
                              Remove&& remove) {
  if (editor.session_.transaction) return failure("finish the active edit before resetting overrides");
  const auto before = editor.snapshot();
  Document candidate = editor.session_.document;
  bool changed = false;
  for (const auto& id : instances) {
    const auto* instance = candidate.find_instance(id);
    if (!instance) return failure("the Instance is unavailable");
    auto overrides = instance->overrides;
    std::vector<std::string> addresses;
    std::erase_if(overrides, [&](const InstanceOverride& value) {
      if (!remove(candidate, *instance, value)) return false;
      addresses.push_back(instance_override_address(value.id));
      return true;
    });
    if (addresses.empty()) continue;
    for (const auto& address : addresses)
      if (const auto* track = candidate.find_container_animation_track(id, address); track &&
          !candidate.delete_animation_track(track->id))
        return failure("an override track could not be removed");
    if (!candidate.set_instance_overrides(id, std::move(overrides))) return failure("overrides could not be reset");
    changed = true;
  }
  if (!changed) return success();
  editor.session_.document = std::move(candidate);
  editor.evaluate();
  editor.push_history(std::move(label), before);
  return success();
}

}  // namespace

const SelectionState& EditorCore::inspected_selection() const {
  SelectionState inspected;
  inspected.view_nodes = instance_view_nodes(session_.document, session_.selection);
  if (inspected.view_nodes.empty()) {
    inspected = session_.selection;
  } else {
    for (const auto& node : inspected.view_nodes) {
      if (std::ranges::find(inspected.ordered, node.path.back()) == inspected.ordered.end())
        inspected.ordered.push_back(node.path.back());
      if (session_.selection.primary == node.instance) inspected.primary = node.path.back();
    }
    inspected.range_anchor = inspected.primary;
  }
  // Rebuilt only on a change, so references held across calls stay valid.
  if (!(inspected == session_.inspected_selection)) session_.inspected_selection = std::move(inspected);
  return session_.inspected_selection;
}

bool EditorCore::view_property(std::string_view property) const {
  const auto& nodes = inspected_selection().view_nodes;
  return !nodes.empty() && std::ranges::all_of(nodes, [&](const ViewNodeRef& node) {
    const auto* instance = session_.document.find_instance(node.instance);
    return instance && instance_property_overridable(session_.document, *instance, node.path.back(), property);
  });
}

bool EditorCore::view_edits(const std::vector<PropertyEdit>& edits) const {
  return std::ranges::any_of(edits, [&](const PropertyEdit& edit) { return view_property(edit.id); });
}

std::vector<Uuid> EditorCore::inspected_targets(std::string_view property) const {
  return view_property(property) ? inspected_selection().ordered : session_.selection.ordered;
}

const Document& EditorCore::view_document(const Document& shown) const {
  if (session_.view_document_frame == &shown && session_.view_document_revision == shown.mutation_revision() &&
      session_.view_document_selection == session_.selection)
    return session_.view_document;
  session_.view_document = shown;
  // The primary Instance writes last, so it shows where Instances share a source.
  auto nodes = inspected_selection().view_nodes;
  (void)std::ranges::stable_partition(nodes, [&](const ViewNodeRef& node) {
    return node.instance != session_.selection.primary;
  });
  for (const auto& node : nodes)
    if (const auto* instance = shown.find_instance(node.instance))
      (void)write_instance_overrides(session_.view_document, overrides_of(*instance, node.path.back()));
  session_.view_document_frame = &shown;
  session_.view_document_revision = shown.mutation_revision();
  session_.view_document_selection = session_.selection;
  return session_.view_document;
}

bool EditorCore::view_target(const Uuid& id) const {
  return std::ranges::any_of(inspected_selection().view_nodes, [&](const ViewNodeRef& node) { return node.path.back() == id; });
}

ActionResult EditorCore::apply_view_node_edits(const std::vector<PropertyEdit>& edits) {
  // The Instances' own settings (transform, name) edit them as usual.
  std::vector<PropertyEdit> settings, own;
  for (const auto& edit : edits) (view_property(edit.id) ? settings : own).push_back(edit);
  if (!settings.empty())
    if (auto result = edit_view_nodes([&](const Uuid& target) { return apply_edits(settings, {target}); }); !result.ok)
      return result;
  return own.empty() ? success() : apply_edits(own, session_.selection.ordered);
}

ActionResult EditorCore::edit_view_nodes(const std::function<ActionResult(const Uuid& target)>& setter) {
  const auto& sampled = evaluation_.frame().sampled;
  const Document& shown = sampled && sampled->id() == session_.document.id() ? *sampled : session_.document;
  Document candidate = session_.document;
  bool changed = false;
  const auto views = inspected_selection().view_nodes;
  for (const auto& view : views) {
    const auto* instance = candidate.find_instance(view.instance);
    const Uuid target = view.path.back();
    if (!instance || view.path.size() != 1 || !instance_view_node(candidate, *instance, target))
      return failure("the selected Instance view node is unavailable");
    // The ordinary setters run on a scratch copy holding this Instance's values at
    // this frame. The source's own tracks do not key the edit: the override owns it.
    const auto* shown_instance = shown.find_instance(view.instance);
    Document scratch = shown.contains_node(target) ? shown : candidate;
    (void)write_instance_overrides(scratch, shown_instance ? *shown_instance : *instance);
    std::erase_if(scratch.mutable_animation_tracks(), [&](const AnimationTrack& track) { return track.owner == target; });
    const auto overridable = instance_overridable_properties(scratch, *instance, target);
    std::vector<std::optional<AnimationValue>> before;
    for (const auto& property : overridable)
      before.push_back(bound_value(bind_authored_property(property), scratch, target));
    const Document unchanged = scratch;
    std::swap(session_.document, scratch);
    const bool auto_key = std::exchange(timeline_.auto_key, false);
    view_scratch_edit_ = true;
    const auto result = setter(target);
    view_scratch_edit_ = false;
    timeline_.auto_key = auto_key;
    std::swap(session_.document, scratch);
    if (!result.ok) return result;

    auto overrides = instance->overrides;
    std::vector<std::pair<std::string, AnimationValue>> keys;
    bool localizable = false;
    for (std::size_t index = 0; index < overridable.size(); ++index) {
      const auto after = bound_value(bind_authored_property(overridable[index]), scratch, target);
      if (!after || !before[index] || *after == *before[index]) continue;
      localizable = true;
      auto existing = std::ranges::find_if(overrides, [&](const InstanceOverride& value) {
        return value.path.size() == 1 && value.path.front() == target && value.property == overridable[index];
      });
      // A linked field follows its master until it is localized (localize_instance_fields).
      if (existing == overrides.end())
        return failure("This field is linked to its master; right-click › Localize to edit it here");
      const auto* track = candidate.find_container_animation_track(view.instance, instance_override_address(existing->id));
      if (track ? track->enabled : auto_key) keys.emplace_back(instance_override_address(existing->id), *after);
      else existing->value = *after;
    }
    // Structure (adding a fill, a gradient type) belongs to the master.
    if (!localizable && !same_node(unchanged, scratch, target))
      return failure("An Instance can't change this setting; edit its master instead");
    if (overrides == instance->overrides && keys.empty()) continue;
    if (!candidate.set_instance_overrides(view.instance, std::move(overrides)))
      return failure("the Instance override was rejected");
    for (const auto& [address, value] : keys)
      if (!candidate.upsert_animation_key(view.instance, address, timeline_.current_frame, value,
                                          key_interpolation(value, timeline_.default_interpolation)))
        return failure("the Instance override could not be keyed");
    changed = true;
  }
  if (changed) {
    session_.document = std::move(candidate);
    evaluate();
  }
  return success();
}

bool EditorCore::view_source_changed(const Snapshot& snapshot) const {
  // The command may have dropped the view nodes from the selection: judge by the one it started with.
  // A command that changes the Instance itself (Make Master, delete, a new source) may restructure it.
  const Document& before = snapshot.document;
  std::vector<Uuid> nodes;
  for (const auto& view : instance_view_nodes(before, snapshot.selection)) {
    const auto* after = session_.document.find_instance(view.instance);
    if (!after || after->source != view.path.front()) continue;
    for (const auto* document : {&before, &session_.document})
      if (const auto* instance = document->find_instance(view.instance); instance && document->contains_node(instance->source))
        collect_subtree(*document, instance->source, nodes);
  }
  return std::ranges::any_of(nodes, [&](const Uuid& id) { return !same_node(before, session_.document, id); });
}

AnimationPropertyAddress view_animation_address(const Document& document, const SelectionState& selection,
                                                const AnimationPropertyAddress& address) {
  if (!view_node_selection(selection)) return address;
  for (const auto& view : selection.view_nodes)
    if (view.path.back() == address.owner)
      if (const auto* instance = document.find_instance(view.instance))
        if (const auto* found = find_instance_override(*instance, address.owner, address.property))
          return {view.instance, instance_override_address(found->id)};
  return address;
}

ActionResult EditorCore::view_key_command(const std::vector<std::string>& property_ids, ComponentKeyCommand command) {
  if (session_.transaction) return failure("finish the active transaction first");
  if (command != ComponentKeyCommand::set && command != ComponentKeyCommand::clear_key &&
      command != ComponentKeyCommand::clear_track)
    return failure("a localized Instance field supports keying, clearing keys and clearing its track");
  const auto& sampled_frame = evaluation_.frame().sampled;
  const Document& sampled = sampled_frame && sampled_frame->id() == session_.document.id() ? *sampled_frame
                                                                                           : session_.document;
  const auto before = snapshot();
  Document candidate = session_.document;
  std::size_t changed{};
  const auto views = inspected_selection().view_nodes;
  for (const auto& view : views) {
    const Uuid target = view.path.back();
    const auto* instance = candidate.find_instance(view.instance);
    if (!instance) return failure("the selected Instance view node is unavailable");
    // The value this Instance shows at this frame.
    Document shown = sampled;
    if (const auto* shown_instance = sampled.find_instance(view.instance))
      (void)write_instance_overrides(shown, overrides_of(*shown_instance, target));
    for (const auto& property : property_ids) {
      // A linked field follows its master, animation included, until it is localized.
      const auto* found = find_instance_override(*candidate.find_instance(view.instance), target, property);
      if (!found) continue;
      const auto address = instance_override_address(found->id);
      const auto* track = candidate.find_container_animation_track(view.instance, address);
      if (command == ComponentKeyCommand::set) {
        const auto value = bound_value(bind_authored_property(property), shown, target);
        if (!value) continue;
        if (!candidate.upsert_animation_key(view.instance, address, timeline_.current_frame, *value,
                                            key_interpolation(*value, timeline_.default_interpolation)))
          return failure("the Instance field could not be keyed");
        ++changed;
      } else if (track && command == ComponentKeyCommand::clear_key) {
        const auto key = std::ranges::find(track->keys, static_cast<double>(timeline_.current_frame), &AnimationKey::frame);
        if (key == track->keys.end()) continue;
        if (!candidate.delete_animation_keys({{track->id, key->id}})) return failure("key deletion failed");
        ++changed;
      } else if (track && command == ComponentKeyCommand::clear_track) {
        if (!candidate.delete_animation_track(track->id)) return failure("track deletion failed");
        ++changed;
      }
    }
  }
  if (changed == 0) return failure("Localize the field before keying it, or there is no key here to change");
  session_.document = std::move(candidate);
  evaluate();
  push_history(command == ComponentKeyCommand::set ? "Add/Update Keys"
               : command == ComponentKeyCommand::clear_key ? "Clear Key" : "Clear Track", before);
  return success();
}

ActionResult HierarchyCommands::localize_instance_fields(const std::vector<ViewNodeRef>& nodes,
                                                         const std::vector<std::string>& properties) {
  if (editor_.session_.transaction) return failure("finish the active edit before localizing a field");
  const auto& frame = editor_.evaluation_.frame().sampled;
  const auto& document = editor_.session_.document;
  const Document& sampled = frame && frame->id() == document.id() ? *frame : document;
  const auto before = editor_.snapshot();
  Document candidate = document;
  bool changed = false;
  for (const auto& node : nodes) {
    const auto* instance = candidate.find_instance(node.instance);
    if (!instance || node.path.size() != 1) return failure("the Instance view node is unavailable");
    const Uuid target = node.path.back();
    auto overrides = instance->overrides;
    for (const auto& property : properties) {
      if (find_instance_override(*instance, target, property) ||
          !instance_property_overridable(candidate, *instance, target, property))
        continue;
      // It starts from the value it shows now and stops following the master.
      const auto value = bound_value(bind_authored_property(property), sampled, target);
      if (!value) continue;
      overrides.push_back(InstanceOverride{.id = make_uuid_v7(), .path = {target}, .property = property, .value = *value});
    }
    if (overrides.size() == instance->overrides.size()) continue;
    if (!candidate.set_instance_overrides(node.instance, std::move(overrides)))
      return failure("the field could not be localized");
    changed = true;
  }
  if (!changed) return failure("the field is already localized or cannot be localized");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Localize", before);
  return success();
}

ActionResult HierarchyCommands::reset_instance_overrides(const std::vector<ViewNodeRef>& nodes,
                                                         const std::vector<std::string>& properties) {
  std::vector<Uuid> instances;
  for (const auto& node : nodes)
    if (std::ranges::find(instances, node.instance) == instances.end()) instances.push_back(node.instance);
  return remove_overrides(editor_, instances, "Reset Overrides",
      [&](const Document&, const InstanceIntent& instance, const InstanceOverride& value) {
        return std::ranges::any_of(nodes, [&](const ViewNodeRef& node) {
          return node.instance == instance.id && node.path == value.path;
        }) && (properties.empty() || std::ranges::find(properties, value.property) != properties.end());
      });
}

ActionResult HierarchyCommands::reset_all_instance_overrides(const std::vector<Uuid>& instances) {
  return remove_overrides(editor_, instances, "Reset All Overrides",
      [](const Document&, const InstanceIntent&, const InstanceOverride&) { return true; });
}

ActionResult HierarchyCommands::clear_inactive_instance_overrides(const std::vector<Uuid>& instances) {
  return remove_overrides(editor_, instances, "Clear Inactive Overrides",
      [](const Document& document, const InstanceIntent& instance, const InstanceOverride& value) {
        return !instance_override_target(document, instance, value);
      });
}

}  // namespace vecto::core
