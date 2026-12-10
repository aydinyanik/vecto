#include "vecto/application/native_asset.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/preset_default_codec.hpp"
#include "vecto/core/hierarchy_animation.hpp"
#include "vecto/core/preset_input_binding.hpp"
#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace vecto::core {
namespace {
void release_dependencies(Document&, const application::NativeAsset&,
    const std::unordered_map<std::string, Uuid>&, const Uuid&, double);
}
ActionResult EditorCore::publish_native_asset(const Uuid& origin, std::shared_ptr<const AssetLibraryEdit> edit) {
  if (!session_.document_open || session_.transaction || session_.text_edit || session_.document.id() != origin)
    return {false, "The originating document is no longer available for this library write"};
  if (!edit) return {false, "The prepared library entry is unavailable"};
  const auto before = snapshot();
  const auto published = edit->replay(true);
  if (!published.ok) return published;
  push_history("Save Selection to Library", before);
  session_.undo.back().asset_library_edit = std::move(edit);
  return {true, "Saved selection to library"};
}
ActionResult EditorCore::import_native_asset(const application::NativeAsset& asset, const std::string& name, CreationMode mode) {
  if (!session_.document_open || session_.transaction || session_.text_edit)
    return {false, "Finish the active edit before inserting a native asset"};
  try {
    Editor staged(session_.document); staged.session_.active_artboard_id = session_.active_artboard_id;
    staged.timeline_.current_frame = timeline_.current_frame; staged.session_.selection = session_.selection;
    staged.hierarchy.hierarchy_animation_prompt = hierarchy.hierarchy_animation_prompt;
    auto& candidate = staged.session_.document;
    if (candidate.hierarchy_roots(staged.session_.selection.ordered).empty()) mode = CreationMode::normal;
    const auto created = staged.creation.create_node(NodeKind::group, mode);
    if (!created.ok) return created;
    for (const auto& root : staged.session_.selection.ordered) {
      auto group = *candidate.find_group(root);
      const auto* board = candidate.owning_artboard(root);
      if (mode == CreationMode::normal) group.transform.position = {board->width * .5, board->height * .5};
      group.name = name;
      if (!candidate.replace_group(root, group)) return {false, "Invalid asset placement parent"};
      TransformIntent placement; placement.position = {-asset.info.origin.x, -asset.info.origin.y};
      const auto contents = candidate.create_group({board->id, root, group.children.size()}, placement, "Asset Contents");
      if (contents.text().empty()) return {false, "Cannot create the asset placement transform"};
      std::string error;
      std::unordered_map<std::string, Uuid> copied;
      if (candidate.import_hierarchy(asset.document, asset.info.roots, {board->id, contents, 0}, error, nullptr,
              &copied).empty())
        return {false, error};
      if (auto failure = application::attach_setup_interface(candidate, root,
              application::remap_setup_interface(asset.info.controls, copied)); !failure.empty())
        return {false, failure};
      if (!asset.info.controls.empty()) {
        release_dependencies(candidate, asset, copied, board->id, timeline_.current_frame);
        PresetPlacement preset;
        preset.id = make_uuid_v7(); preset.name = name; preset.members.push_back(contents);
        for (const auto& [from, to] : copied) { (void)from; if (candidate.contains_node(to)) preset.members.push_back(to); }
        if (const auto* interface = candidate.custom_properties.of(root)) {
          for (const auto& control : interface->properties) preset.controls.push_back(control.id);
          for (const auto& section : interface->groups) preset.groups.push_back(section.id);
        }
        if (!candidate.custom_properties.set_presets(root, {std::move(preset)}))
          return {false, "Cannot retain the package interface"};
      }
    }
    const auto before = snapshot(); session_.document = std::move(candidate);
    session_.selection = std::move(staged.session_.selection);
    evaluate(); push_history("Insert Native Asset", before);
    return {true, {}};
  } catch (const std::exception& error) { return {false, error.what()}; }
}
namespace {
using application::SetupInput;
using application::SetupInputAssignment;
using application::SetupInputBinding;
using Ids = std::unordered_map<std::string, Uuid>;

std::size_t position_of(const std::vector<Uuid>& ids, const Uuid& id) {
  return std::size_t(std::find(ids.begin(), ids.end(), id) - ids.begin());
}
// Move the once-imported attachments so graph sockets and FX branch IDs remain stable.
std::string carry_attachments(Document& candidate, const Uuid& source, const Uuid& object, const Uuid& board) {
  if (const auto* children = candidate.children_of(source); children && !children->empty()) {
    const auto moved = *children;
    const auto* existing = candidate.children_of(object);
    if (!candidate.hierarchy.move_hierarchy(moved, {board, object, existing ? existing->size() : 0}, false))
      return "'" + std::string(candidate.name_of(object)) + "' cannot hold the deformers of its setup preset input";
  }
  if (const auto* appearance = candidate.appearance.appearance_of(source))
    for (const auto tags = appearance->style_tags; const auto& tag : tags) {
      const auto* target = candidate.appearance.appearance_of(object);
      if (!target || !candidate.appearance.move_style_tag(tag, object, target->style_tags.size()))
        return "'" + std::string(candidate.name_of(object)) + "' cannot take the FX of its setup preset input";
    }
  if (const auto* copied = candidate.object_of(source); copied && !copied->node_graphs.empty()) {
    const auto* target = candidate.object_of(object);
    if (!target) return "The input object cannot hold the preset's property links";
    auto graphs = target->node_graphs;
    graphs.insert(graphs.end(), copied->node_graphs.begin(), copied->node_graphs.end());
    if (!candidate.replace_node_graphs(object, std::move(graphs))) return "The input object's graph tags are locked";
    for (auto& track : candidate.mutable_animation_tracks())
      if (track.owner == source && track.property.starts_with(kNodeGraphPrefix)) track.owner = object;
  }
  if (!candidate.erase_nodes({source})) return "Cannot finish carrying the setup preset input contents";
  return {};
}

application::SetupInterface instance_interface(const Document& document, const Uuid& owner,
    application::SetupInterface controls) {
  // Independent FX placements may share an object with another preset or manually authored controls.
  const auto* existing = document.custom_properties.of(owner);
  if (!existing) return controls;
  std::unordered_set<Uuid> ids;
  std::unordered_set<Uuid> rows;
  std::unordered_set<std::string> names;
  for (const auto& property : existing->properties) {
    ids.insert(property.id); names.insert(property.name); if (property.row) rows.insert(*property.row);
  }
  for (const auto& group : existing->groups) ids.insert(group.id);
  Ids renewed;
  Ids renewed_rows;
  for (auto& group : controls.groups) {
    if (ids.contains(group.id)) { const auto old = group.id; group.id = make_uuid_v7(); renewed.emplace(old.text(), group.id); }
    ids.insert(group.id);
  }
  for (auto& widget : controls.widgets) {
    auto& p = widget.property;
    if (ids.contains(p.id)) { const auto old = p.id; p.id = make_uuid_v7(); renewed.emplace(old.text(), p.id); }
    ids.insert(p.id);
    const auto base = p.name;
    for (std::size_t suffix = 2; names.contains(p.name); ++suffix) p.name = base + " " + std::to_string(suffix);
    names.insert(p.name);
    if (p.group && renewed.contains(p.group->text())) p.group = renewed.at(p.group->text());
    if (p.row && rows.contains(*p.row)) {
      const auto [found, inserted] = renewed_rows.try_emplace(p.row->text(), make_uuid_v7());
      (void)inserted; p.row = found->second;
    }
  }
  for (auto& group : controls.groups)
    for (auto& condition : group.show_when)
      if (renewed.contains(condition.control.text())) condition.control = renewed.at(condition.control.text());
  return controls;
}

void append_targets(application::SetupInterface& controls, const application::SetupInterface& extra) {
  for (std::size_t w = 0; w < controls.widgets.size(); ++w) {
    auto& target = controls.widgets[w];
    target.mappings.resize(target.targets.size());
    const auto& source = extra.widgets[w];
    for (std::size_t i = 0; i < source.targets.size(); ++i)
      if (std::ranges::find(target.targets, source.targets[i]) == target.targets.end()) {
        target.targets.push_back(source.targets[i]);
        target.mappings.push_back(i < source.mappings.size() ? source.mappings[i] : application::SetupMapping{});
      }
    for (const auto& media : source.property.media_targets)
      if (std::ranges::find(target.property.media_targets, media) == target.property.media_targets.end())
        target.property.media_targets.push_back(media);
  }
}

void release_dependencies(Document& candidate, const application::NativeAsset& asset, const Ids& copied, const Uuid& board, double frame) {
  for (const auto& source : asset.info.dependencies) {
    const auto found = copied.find(source.text());
    if (found == copied.end() || !candidate.contains_node(found->second) || !candidate.parent_of(found->second)) continue;
    if (!candidate.hierarchy.move_hierarchy_animated({found->second}, {board, {}, candidate.find_artboard(board)->children.size()},
            HierarchyAnimationMode::preserve_world, frame))
      throw std::invalid_argument("Cannot place a preset dependency beside its setup");
  }
}

std::string record_placement(Document& candidate, const Document& before, const Uuid& owner, const std::string& name,
    std::vector<PresetInputSlot> slots, const Ids& copied, const std::vector<Uuid>& extra, bool attachment_only,
    const std::shared_ptr<const std::string>& fallback, const Ids& bindings) {
  PresetPlacement preset;
  preset.id = make_uuid_v7(); preset.name = name; preset.attachment_only = attachment_only;
  preset.fallback_document = fallback;
  auto source_bindings = copied;
  for (const auto& [from, to] : bindings) source_bindings[from] = to;
  for (const auto& [from, to] : source_bindings) preset.source_bindings.emplace_back(Uuid{from}, to);
  preset.inputs = std::move(slots);
  for (const auto& id : extra) if (candidate.contains_node(id) && !before.contains_node(id)) preset.members.push_back(id);
  for (const auto& [from, to] : copied) { (void)from; if (candidate.contains_node(to) && !before.contains_node(to)) preset.members.push_back(to); }
  for (const auto& node : candidate.visible_order()) if (!before.contains_node(node)) preset.members.push_back(node);
  for (auto& input : preset.inputs) {
    if (input.owned && !input.objects.empty()) input.parent = candidate.parent_of(input.objects.front());
    for (const auto& object : input.objects) {
      PresetInputAttachments attachments; attachments.object = object;
      const auto* old_children = before.children_of(object);
      if (const auto* children = candidate.children_of(object)) for (const auto& child : *children)
        if (!old_children || std::ranges::find(*old_children, child) == old_children->end()) attachments.children.push_back(child);
      const auto* old_appearance = before.appearance.appearance_of(object);
      if (const auto* appearance = candidate.appearance.appearance_of(object)) for (const auto& tag : appearance->style_tags)
        if (!old_appearance || std::ranges::find(old_appearance->style_tags, tag) == old_appearance->style_tags.end())
          attachments.style_tags.push_back(tag);
      const auto* old_object = before.object_of(object);
      if (const auto* current = candidate.object_of(object)) for (const auto& graph : current->node_graphs)
        if (!old_object || std::ranges::find(old_object->node_graphs, graph.id, &NodeGraphTag::id) == old_object->node_graphs.end())
          attachments.graphs.push_back(graph.id);
      preset.members.insert(preset.members.end(), attachments.children.begin(), attachments.children.end());
      preset.members.insert(preset.members.end(), attachments.style_tags.begin(), attachments.style_tags.end());
      preset.members.insert(preset.members.end(), attachments.graphs.begin(), attachments.graphs.end());
      input.attachments.push_back(std::move(attachments));
    }
  }
  const auto* old = before.custom_properties.of(owner);
  if (const auto* current = candidate.custom_properties.of(owner)) {
    for (const auto& control : current->properties)
      if (!old || std::ranges::find(old->properties, control.id, &CustomProperty::id) == old->properties.end()) preset.controls.push_back(control.id);
    for (const auto& group : current->groups)
      if (!old || std::ranges::find(old->groups, group.id, &CustomPropertyGroup::id) == old->groups.end()) preset.groups.push_back(group.id);
  }
  std::unordered_set<Uuid> unique_members;
  std::erase_if(preset.members, [&](const Uuid& id) { return !unique_members.insert(id).second; });
  auto placements = old ? old->presets : std::vector<PresetPlacement>{};
  placements.push_back(std::move(preset));
  if (!candidate.custom_properties.set_presets(owner, std::move(placements))) return "Cannot retain the preset input bindings";
  return {};
}
}  // namespace

ActionResult EditorCore::apply_setup_preset(const application::NativeAsset& asset, const std::string& name,
    const std::vector<SetupInputAssignment>& assignments) {
  if (!session_.document_open || session_.transaction || session_.text_edit)
    return {false, "Finish the active edit before applying a setup preset"};
  try { application::validate_setup_inputs(asset.document, asset.info); }
  catch (const std::exception& error) { return {false, error.what()}; }
  const auto* board = session_.document.find_artboard(session_.active_artboard_id);
  if (!board) return {false, "Choose an artboard before applying a setup preset"};
  std::unordered_map<std::string, const std::vector<Uuid>*> supplied;
  std::unordered_set<std::string> used;
  std::vector<Uuid> all;
  for (const auto& assignment : assignments) {
    const auto input = std::find_if(asset.info.inputs.begin(), asset.info.inputs.end(),
        [&](const SetupInput& candidate) { return candidate.id == assignment.input; });
    if (input == asset.info.inputs.end()) return {false, "The setup preset has no input '" + assignment.input.text() + "'"};
    if (!supplied.emplace(assignment.input.text(), &assignment.objects).second)
      return {false, "Input '" + input->name + "' is assigned more than once"};
    if (assignment.objects.size() > 1 && !input->collection)
      return {false, "Input '" + input->name + "' takes one object"};
    for (const auto& object : assignment.objects) {
      if (!session_.document.contains_node(object)) return {false, "An object assigned to '" + input->name + "' is missing"};
      if (!application::setup_input_accepts(*input, session_.document, object))
        return {false, "Input '" + input->name + "' does not accept this object type"};
      const auto* owner = session_.document.owning_artboard(object);
      if (!owner || owner->id != board->id) return {false, "Assign objects from the active artboard to '" + input->name + "'"};
      if (!used.insert(object.text()).second) return {false, "An object can fill only one setup preset input"};
      all.push_back(object);
    }
  }
  if (session_.document.hierarchy_roots(all).size() != all.size())
    return {false, "Assigned setup preset objects cannot be nested in each other"};
  Ids bindings;
  std::vector<Uuid> extra_members;
  for (const auto& input : asset.info.inputs) {
    const auto found = supplied.find(input.id.text());
    const auto* objects = found == supplied.end() ? nullptr : found->second;
    if (!objects || objects->empty()) {
      if (input.required) return {false, "Assign an object to the required input '" + input.name + "'"};
      continue;
    }
    for (std::size_t i = 0; i < input.defaults.size(); ++i)
      bindings[input.defaults[i].text()] = (*objects)[std::min(i, objects->size() - 1)];
  }
  const auto carry_all = [&](Document& candidate, Ids& copied, const std::optional<Uuid>& parking,
      const std::optional<Uuid>& interface_owner) -> std::string {
    Ids lookup = copied;
    for (const auto& [from, to] : bindings) lookup[from] = to;
    application::SetupInterface controls = application::remap_setup_interface(asset.info.controls, lookup);
    for (const auto& input : asset.info.inputs) {
      if (!bindings.contains(input.defaults.front().text())) continue;
      const auto& objects = *supplied.at(input.id.text());
      for (std::size_t i = 0; i < std::max(objects.size(), input.defaults.size()); ++i) {
        const auto& fallback = input.defaults[std::min(i, input.defaults.size() - 1)];
        const auto& object = objects[std::min(i, objects.size() - 1)];
        Ids local = lookup;
        Uuid shell;
        if (i < input.defaults.size()) shell = copied.at(fallback.text());
        else {
          // External references keep the first import's IDs; descendants and their
          // component IDs must instead follow this additional independent copy.
          std::erase_if(local, [&](const auto& entry) {
            const Uuid node{entry.first};
            if (!asset.document.contains_node(node)) return false;
            for (auto ancestor = std::optional{node}; ancestor; ancestor = asset.document.parent_of(*ancestor))
              if (*ancestor == fallback) return true;
            return false;
          });
          local[fallback.text()] = object;
          std::string error;
          Ids extra;
          const auto roots = candidate.import_hierarchy(asset.document, {fallback},
              {board->id, parking, 0, true}, error, &local, &extra, true);
          if (roots.size() != 1) return error.empty() ? "Cannot copy the input's preset attachments" : error;
          shell = roots.front();
          for (const auto& [from, to] : extra) { local[from] = to; extra_members.push_back(to); }
          local[fallback.text()] = object;
        }
        if (const auto failure = carry_attachments(candidate, shell, object, board->id); !failure.empty()) return failure;
        if (!interface_owner) {
          local[fallback.text()] = object;
          auto target_controls = application::remap_setup_interface(asset.info.controls, local);
          if (auto failure = application::attach_setup_interface(candidate, object,
                  instance_interface(candidate, object, std::move(target_controls))); !failure.empty()) return failure;
        } else if (i >= input.defaults.size()) {
          const auto extra_controls = application::remap_setup_interface(asset.info.controls, local);
          append_targets(controls, extra_controls);
        }
      }
    }
    if (interface_owner) return application::attach_setup_interface(candidate, *interface_owner,
        instance_interface(candidate, *interface_owner, std::move(controls)));
    return {};
  };
  try {
    std::shared_ptr<const std::string> fallback;
    if (!application::setup_attachment_preset(asset.info)) {
      fallback = std::make_shared<const std::string>(encode_preset_default(asset.document));
      if (fallback->size() > 64U * 1024U * 1024U) return {false, "The preset's retained input defaults exceed the 64 MiB document limit"};
    }
    auto candidate = session_.document;
    if (application::setup_attachment_preset(asset.info)) {
      // FX presets add their contents to every supplied object in place.
      if (all.empty()) return {false, "Select the objects to apply '" + name + "' to"};
      for (const auto& object : all) {
        if (candidate.effective_lock(object, LockScope::hierarchy)) return {false, "The FX preset target is locked"};
        for (const auto& input : asset.info.inputs)
          if (!application::setup_input_accepts(input, candidate, object)) return {false, "FX preset input '" + input.name + "' does not accept this target type"};
        Ids target_bindings, copied;
        for (const auto& input : asset.info.inputs)
          for (const auto& default_id : input.defaults) target_bindings[default_id.text()] = object;
        std::string error;
        if (candidate.import_hierarchy(asset.document, asset.info.roots,
                {board->id, {}, candidate.find_artboard(board->id)->children.size(), true}, error, &target_bindings, &copied, true).empty())
          return {false, error};
        Ids lookup = copied;
        for (const auto& [from, to] : target_bindings) lookup[from] = to;
        for (const auto& input : asset.info.inputs)
          for (const auto& default_id : input.defaults)
            if (const auto failure = carry_attachments(candidate, copied.at(default_id.text()), object, board->id); !failure.empty())
              return {false, failure};
        auto controls = instance_interface(candidate, object, application::remap_setup_interface(asset.info.controls, lookup));
        application::validate_setup_interface(candidate, controls);
        if (auto failure = application::attach_setup_interface(candidate, object, controls); !failure.empty()) return {false, failure};
        PresetInputSlot slot;
        slot.id = asset.info.inputs.front().id; slot.name = "Target"; slot.required = true; slot.objects = {object};
        auto accepted = application::setup_input_kinds();
        std::erase_if(accepted, [&](const std::string& kind) {
          return std::ranges::any_of(asset.info.inputs, [&](const SetupInput& input) {
            return !input.accepted_kinds.empty() && std::ranges::find(input.accepted_kinds, kind) == input.accepted_kinds.end();
          });
        });
        if (accepted.size() != application::setup_input_kinds().size()) slot.accepted_kinds = std::move(accepted);
        if (auto failure = record_placement(candidate, session_.document, object, name, {slot}, copied, {}, true, {}, target_bindings); !failure.empty()) return {false, failure};
      }
      const auto before = snapshot(); session_.document = std::move(candidate);
      session_.selection = {}; session_.selection.ordered = all; session_.selection.primary = all.back();
      evaluate(); push_history("Apply Setup Preset", before);
      return {true, {}};
    }
    // The placement keeps the first owned object's hierarchy slot; otherwise it lands at the artboard centre.
    const SetupInput* first_owned{};
    for (const auto& input : asset.info.inputs)
      if (input.binding == SetupInputBinding::owned && bindings.contains(input.defaults.front().text())) {
        first_owned = &input; break;
      }
    HierarchyTarget slot{board->id, {}, board->children.size()};
    TransformIntent placement;
    placement.position = {board->width * .5, board->height * .5};
    if (first_owned) {
      const auto& object = supplied.at(first_owned->id.text())->front();
      slot.parent = candidate.parent_of(object);
      const auto* children = slot.parent ? candidate.children_of(*slot.parent) : &board->children;
      slot.index = position_of(*children, object);
      placement.position = {};
      if (const auto parent = slot.parent ? candidate.world_matrix(*slot.parent) : std::nullopt;
          parent && parent->a * parent->d - parent->b * parent->c != 0.0) {
        const auto det = parent->a * parent->d - parent->b * parent->c;
        const auto x = board->width * .5 - parent->tx, y = board->height * .5 - parent->ty;
        placement.position = {(parent->d * x - parent->c * y) / det, (-parent->b * x + parent->a * y) / det};
      } else if (!slot.parent) {
        placement.position = {board->width * .5, board->height * .5};
      }
    }
    const auto root = candidate.create_group(slot, placement, name);
    if (root.empty()) return {false, "Cannot create the setup preset placement"};
    TransformIntent offset; offset.position = {-asset.info.origin.x, -asset.info.origin.y};
    const auto contents = candidate.create_group({board->id, root, 0}, offset, "Asset Contents");
    if (contents.empty()) return {false, "Cannot create the setup preset placement transform"};
    std::string error;
    Ids copied;
    if (candidate.import_hierarchy(asset.document, asset.info.roots, {board->id, contents, 0}, error, &bindings,
            &copied, true).empty() && !error.empty())
      return {false, error};
    for (const auto& input : asset.info.inputs) {
      if (input.binding != SetupInputBinding::owned || !bindings.contains(input.defaults.front().text())) continue;
      const auto& objects = *supplied.at(input.id.text());
      const auto shell = copied.at(input.defaults.front().text());
      const auto parent = candidate.parent_of(shell);
      const auto* siblings = parent ? candidate.children_of(*parent) : &candidate.find_artboard(board->id)->children;
      const auto index = position_of(*siblings, shell);
      if (!candidate.hierarchy.move_hierarchy_animated(objects, {board->id, parent, index},
              HierarchyAnimationMode::preserve_world, timeline_.current_frame))
        return {false, "Cannot place the objects assigned to '" + input.name + "'"};
    }
    if (auto failure = carry_all(candidate, copied, contents, root); !failure.empty()) return {false, failure};
    release_dependencies(candidate, asset, copied, board->id, timeline_.current_frame);
    std::vector<PresetInputSlot> slots;
    for (const auto& input : asset.info.inputs) {
      PresetInputSlot input_slot;
      input_slot.id = input.id; input_slot.name = input.name; input_slot.owned = input.binding == SetupInputBinding::owned;
      input_slot.required = input.required; input_slot.collection = input.collection; input_slot.accepted_kinds = input.accepted_kinds;
      input_slot.defaults = input.defaults;
      if (const auto found = supplied.find(input.id.text()); found != supplied.end() && !found->second->empty()) input_slot.objects = *found->second;
      else for (const auto& default_id : input.defaults) input_slot.objects.push_back(copied.at(default_id.text()));
      slots.push_back(std::move(input_slot));
    }
    if (auto failure = record_placement(candidate, session_.document, root, name, std::move(slots), copied, extra_members, false, fallback, bindings); !failure.empty()) return {false, failure};
    const auto before = snapshot(); session_.document = std::move(candidate);
    session_.selection = {}; session_.selection.ordered = {root}; session_.selection.primary = root;
    evaluate(); push_history("Apply Setup Preset", before);
    return {true, {}};
  } catch (const std::exception& error) { return {false, error.what()}; }
}
}  // namespace vecto::core
