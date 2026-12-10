#include "displayed_owner_inputs.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/stroke_dash_animation.hpp"
#include "vecto/core/stroke_width_animation.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "vecto/geometry/variable_width_stroke.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) {
  return {false, std::move(message)};
}
#include "appearance_parameter_animation_edit.inc"
#include "stroke_width_animation_edit.inc"
#include "stroke_dash_animation_edit.inc"
} // namespace

ActionResult AppearanceCommands::add_appearance_entry(const AppearanceTarget &target,
                                                      AppearanceEntryKind kind,
                                                      std::size_t index,
                                                      AppearancePart part) {
  if (editor_.session_.transaction) {
    if (editor_.session_.document.appearance.add_appearance_entry(target, kind, index, part).text().empty())
      return failure("appearance entry add was rejected without mutation");
    editor_.evaluation_.set_quality(EvaluationQuality::interactive);
    editor_.evaluate();
    return success();
  }
  const auto before = editor_.snapshot();
  if (editor_.session_.document.appearance.add_appearance_entry(target, kind, index, part).text().empty())
    return failure("appearance entry add was rejected without mutation");
  editor_.evaluate();
  editor_.push_history(kind == AppearanceEntryKind::fill ? "Add Fill" : "Add Stroke",
               before);
  return success();
}

ActionResult AppearanceCommands::duplicate_appearance_entry(const AppearanceTarget &target,
                                                            const Uuid &entry,
                                                            std::size_t index) {
  if (editor_.session_.transaction)
    return failure(
        "cannot duplicate an appearance entry during another transaction");
  const auto before = editor_.snapshot();
  if (editor_.session_.document.appearance.duplicate_appearance_entry(target, entry, index).text().empty())
    return failure("appearance entry duplicate was rejected without mutation");
  editor_.evaluate();
  editor_.push_history("Duplicate Appearance Entry", before);
  return success();
}

ActionResult
AppearanceCommands::expand_appearance_stroke(const AppearanceEntrySelection &selection) {
  if (editor_.session_.transaction)
    return failure("finish the active edit before expanding a Stroke");
  if (selection.target.kind != AppearanceOwnerKind::base)
    return failure("expand Stroke requires an object-owned appearance");
  const auto *entries = editor_.session_.document.appearance.appearance_entries(selection.target);
  const auto found = entries ? std::ranges::find(*entries, selection.entry,
                                                 &AppearanceEntry::id)
                             : std::vector<AppearanceEntry>::const_iterator{};
  if (!entries || found == entries->end() ||
      found->kind != AppearanceEntryKind::stroke)
    return failure("select a Stroke appearance before expanding");
  const AppearanceEntry stroke = *found;
  if (!stroke.enabled || stroke.stroke_width <= 0.0 ||
      stroke.stroke_alignment != StrokeAlignment::center)
    return failure(
        "expand Stroke currently requires an enabled, center-aligned Stroke");

  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const Uuid owner = selection.target.id;
  CanonicalPath source;
  std::string name;
  TransformIntent transform;
  std::optional<Uuid> parent;
  std::vector<Uuid> children;
  Visibility visibility{Visibility::inherit};
  LockScopes locks{};
  bool enabled{true};
  if (const auto *primitive = candidate.find_primitive(owner)) {
    source = make_primitive_path(artboard_sized_primitive(candidate, *primitive));
    name = primitive->name;
    transform = primitive->transform;
    parent = primitive->parent;
    children = primitive->children;
    visibility = primitive->visibility;
    locks = primitive->locks;
    enabled = primitive->enabled;
  } else if (const auto *editable = candidate.find_path(owner)) {
    source = make_editable_path(*editable);
    name = editable->name;
    transform = editable->transform;
    parent = editable->parent;
    children = editable->children;
    visibility = editable->visibility;
    locks = editable->locks;
    enabled = editable->enabled;
    // replace_path preserves appearance component identity. Convert the stack
    // through the appearance API after replacing the geometry below.
  } else {
    return failure("the selected object's geometry cannot be expanded yet");
  }
  CanonicalPath outline;
  auto evaluated = evaluate_appearance_entry(stroke);
  if (stroke.stroke_fit_endpoints) {
    evaluated.path_length_table = std::make_shared<const geometry::ArcLengthTable>(
        geometry::build_arc_length_table(source, EvaluationQuality::final));
  }
  if (stroke.stroke_fit_endpoints && geometry::uses_variable_width_stroke(evaluated)) {
    if (const auto* path = candidate.find_path(owner)) evaluated.source_pressure_profile = path->pressure_profile;
    for (const auto& contour : geometry::variable_width_stroke_coverage(evaluated, *evaluated.path_length_table)) {
      if (contour.empty()) continue;
      outline.elements.push_back({PathVerb::move, {contour.front()}});
      for (std::size_t index = 1; index < contour.size(); ++index)
        outline.elements.push_back({PathVerb::line, {contour[index]}});
      outline.elements.push_back({PathVerb::close, {}});
    }
  } else {
    outline = expand_canonical_stroke(source, stroke.stroke_width, stroke.stroke_cap, stroke.stroke_join,
        stroke.miter_limit, stroke_dash_values(stroke.dash_pattern), stroke.dash_offset);
  }
  if (outline.elements.empty())
    return failure("Stroke expansion produced no outline");
  auto path = editable_path_from_canonical(
      outline, owner, name + " Expanded Stroke", transform, parent,
      std::move(children));
  path.visibility = visibility;
  path.locks = locks;
  path.enabled = enabled;
  const bool replaced =
      candidate.find_path(owner)
          ? candidate.replace_path(owner, std::move(path))
          : candidate.replace_with_path(owner, std::move(path));
  if (!replaced)
    return failure("Stroke expansion could not replace the source object");

  std::vector<Uuid> old_entries;
  if (const auto *appearance = candidate.appearance.appearance_entries(selection.target))
    for (const auto &entry : *appearance)
      old_entries.push_back(entry.id);
  for (const auto &id : old_entries)
    if (!candidate.appearance.delete_appearance_entry(selection.target, id))
      return failure("Stroke expansion could not replace the appearance stack");
  const Uuid fill = candidate.appearance.add_appearance_entry(selection.target,
                                                   AppearanceEntryKind::fill);
  if (fill.text().empty() ||
      !candidate.appearance.set_appearance_properties(
          {{{selection.target.kind, selection.target.id}, fill}},
          {.enabled = true, .color = stroke.color, .opacity = stroke.opacity}))
    return failure("Stroke expansion could not create the outline Fill");

  editor_.session_.document = std::move(candidate);
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.evaluate();
  editor_.push_history("Expand Stroke", before);
  return success();
}

ActionResult AppearanceCommands::delete_appearance_entry(const AppearanceTarget &target,
                                                         const Uuid &entry) {
  return editor_.structural_action("Delete Appearance Entry", [&] {
    return editor_.session_.document.appearance.delete_appearance_entry(target, entry);
  });
}

ActionResult AppearanceCommands::move_appearance_entry(const AppearanceTarget &target,
                                                       const Uuid &entry,
                                                       std::size_t index) {
  return editor_.structural_action("Move Appearance Entry", [&] {
    return editor_.session_.document.appearance.move_appearance_entry(target, entry, index);
  });
}

ActionResult AppearanceCommands::apply_appearance_entry(const Uuid& owner,
                                                        const AppearanceEntry& source,
                                                        const Uuid& node) {
  if (editor_.session_.transaction)
    return failure("finish the active edit before applying appearance settings");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.appearance.apply_appearance_entry(owner, source, node))
    return failure("target rejected the appearance settings or already matches them");
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.evaluate();
  editor_.push_history(source.kind == AppearanceEntryKind::fill
      ? "Apply Fill Settings" : "Apply Stroke Settings", before);
  return success();
}

ActionResult AppearanceCommands::set_appearance_properties(
    const std::vector<AppearanceEntrySelection> &entries,
    const AppearanceProperties &properties, std::string label) {
  if (!editor_.session_.document_open)
    return failure("cannot edit a closed document");
  if (auto refusal = selected_layer_base_write_refusal(editor_.session_.document); !refusal.empty())
    return failure(std::move(refusal));
  // A selected Instance's fills and strokes edit its localized values (INSTANCE-002).
  if (!editor_.view_scratch_edit_ && std::ranges::any_of(entries, [&](const AppearanceEntrySelection& entry) {
        return entry.target.kind == AppearanceOwnerKind::base && editor_.view_target(entry.target.id);
      })) {
    const auto before = editor_.snapshot();
    auto result = editor_.edit_view_nodes([&](const Uuid&) { return set_appearance_properties(entries, properties, label); });
    if (result.ok && !editor_.session_.transaction && !(before.document == editor_.session_.document))
      editor_.push_history(std::move(label), before);
    return result;
  }
  if (properties.color && properties == AppearanceProperties{.color = properties.color}) {
    std::vector<AnimationSample> colors;
    for (const auto& entry : entries) colors.push_back({{}, entry.target.id,
        appearance_color_animation_property(entry.entry), *properties.color});
    return editor_.colors.edit_color_values(colors, std::move(label));
  }
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const bool same_color = properties.color && properties == AppearanceProperties{.color=properties.color} &&
      !entries.empty() && std::ranges::all_of(entries,[&](const auto& selection) {
        const auto* values = candidate.appearance.appearance_entries(selection.target);
        if (!values) return false;
        const auto entry = std::ranges::find(*values,selection.entry,&AppearanceEntry::id);
        return entry != values->end() && entry->color == *properties.color;
      });
  if (!candidate.appearance.set_appearance_properties(entries, properties) && !same_color)
    return failure("appearance property edit was rejected without partial mutation");
  if(!prepare_appearance_parameter_animation(candidate,editor_.session_.document,entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Appearance parameter animation edit rejected atomically");
  // The displayed width knots and dash lengths an edit is compared with.
  const auto displayed_owners = [&](const Document&) {
    std::vector<Uuid> owners;
    for (const auto& entry : entries)
      if (std::ranges::find(owners, entry.target.id) == owners.end()) owners.push_back(entry.target.id);
    return owners;
  };
  const DisplayedOwnerInputs displayed{editor_, displayed_owners};
  if(properties.stroke_width_profile && !prepare_stroke_width_animation(candidate,editor_.session_.document,displayed.get(),entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Stroke width profile animation edit rejected atomically");
  if(has_dash_animation_patch(properties) && !prepare_stroke_dash_animation(candidate,editor_.session_.document,displayed.get(),entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("Dash edit rejected atomically; retain animated dash IDs or clear their tracks before removal");
  if(candidate==editor_.session_.document) return success();
  std::vector<Uuid> owners; for(const auto& entry:entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(std::move(label), before);
  return success();
}

ActionResult StyleCommands::add_style_tag(const Uuid &owner, std::size_t index) {
  if (editor_.session_.transaction)
    return failure("cannot add a Style tag during another transaction");
  const auto before = editor_.snapshot();
  if (editor_.session_.document.appearance.add_style_tag(owner, index).text().empty())
    return failure("Style tag add requires a drawable owner");
  editor_.evaluate();
  editor_.push_history("Add Style Tag", before);
  return success();
}

ActionResult StyleCommands::move_style_tag(const Uuid &tag, const Uuid &owner,
                                           std::size_t index) {
  return editor_.structural_action("Move Style Tag", [&] {
    return editor_.session_.document.appearance.move_style_tag(tag, owner, index);
  });
}

ActionResult StyleCommands::copy_style_tag(const Uuid &tag, const Uuid &owner,
                                           std::size_t index) {
  if (editor_.session_.transaction)
    return failure("cannot copy a Style tag during another transaction");
  const auto before = editor_.snapshot();
  if (editor_.session_.document.appearance.copy_style_tag(tag, owner, index).text().empty())
    return failure("Style tag copy was rejected without mutation");
  editor_.evaluate();
  editor_.push_history("Copy Style Tag", before);
  return success();
}

ActionResult StyleCommands::link_style_tag(const Uuid &tag, const Uuid &owner,
                                           std::size_t index) {
  if (editor_.session_.transaction)
    return failure("cannot link a Style tag during another transaction");
  const auto before = editor_.snapshot();
  if (editor_.session_.document.appearance.link_style_tag(tag, owner, index).text().empty())
    return failure("Style tag link was rejected without mutation");
  editor_.evaluate();
  editor_.push_history("Link Style Tag", before);
  return success();
}

ActionResult StyleCommands::make_style_unique(const Uuid &tag) {
  return editor_.structural_action("Make Style Unique", [&] {
    const auto* source_tag = editor_.session_.document.appearance.find_style_tag(tag);
    const bool selected_owner = source_tag && editor_.session_.selection.primary == source_tag->owner;
    std::optional<std::size_t> selected_index;
    if (selected_owner && editor_.session_.selected_effect &&
        editor_.session_.selected_effect->definition == source_tag->definition) {
      if (const auto* effects = editor_.session_.document.effects.effect_entries(source_tag->definition)) {
        const auto found = std::ranges::find(*effects, editor_.session_.selected_effect->effect, &EffectEntry::id);
        if (found != effects->end()) selected_index = static_cast<std::size_t>(found - effects->begin());
      }
    }
    if (!editor_.session_.document.appearance.make_style_unique(tag)) return false;
    // Old timeline IDs still exist on the shared source. Do not leave its keys
    // selected while the inspector has switched to the independent definition.
    if (selected_owner) editor_.timeline_.timeline_selection = {};
    if (selected_index) {
      const auto definition = editor_.session_.document.appearance.find_style_tag(tag)->definition;
      const auto& effects = *editor_.session_.document.effects.effect_entries(definition);
      editor_.session_.selected_effect = EffectSelection{definition, effects[*selected_index].id};
    }
    return true;
  });
}

ActionResult StyleCommands::delete_style_tag(const Uuid &tag) {
  return editor_.structural_action("Delete Style Tag",
                           [&] { return editor_.session_.document.appearance.delete_style_tag(tag); });
}

ActionResult StyleCommands::set_style_tag_enabled(const Uuid &tag, bool enabled) {
  return editor_.structural_action(
      enabled ? "Enable Style Tag" : "Disable Style Tag",
      [&] { return editor_.session_.document.appearance.set_style_tag_enabled(tag, enabled); });
}

} // namespace vecto::core
