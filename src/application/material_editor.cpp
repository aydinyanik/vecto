#include "vecto/core/editor_core.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/authored_property.hpp"

#include <utility>
#include <unordered_set>

namespace vecto::core {
namespace {
ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }
#include "material_noise_edit.inc"
#include "material_parameter_animation_edit.inc"
#include "material_mapping_edit.inc"
}  // namespace

#include "gradient_animation_editor.inc"
#include "gradient_ramp_animation_editor.inc"
#include "freeform_gradient_editor.inc"

ActionResult AppearanceCommands::set_fill_material_type(
    const std::vector<AppearanceEntrySelection>& entries,
    FillMaterialType type) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if (!candidate.appearance.set_fill_material_type(entries, type) ||
      !key_material_patch(candidate,editor_.session_.document,entries,{.type=type},editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation))
    return failure("fill material type edit was rejected");
  if(candidate==editor_.session_.document) return success();
  std::vector<Uuid> owners; for(const auto& entry:entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if(before) editor_.push_history("Set Fill Material Type", *before);
  return success();
}

ActionResult AppearanceCommands::add_gradient_stop(const AppearanceEntrySelection& entry,
                                                   double offset, Color color) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (auto routed = editor_.swatches.route_linked_gradient({entry}, false, "Add Gradient Stop",
          [&](Document& scratch, const AppearanceEntrySelection& staged) {
            return !scratch.appearance.add_gradient_stop(staged, offset, color).text().empty();
          }))
    return *routed;
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} :
      std::optional<Snapshot>{editor_.snapshot()};
  if (editor_.session_.document.appearance.add_gradient_stop(entry, offset, color).text().empty())
    return failure("gradient stop add was rejected");
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive :
                                        EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Add Gradient Stop", *before);
  return success();
}

ActionResult AppearanceCommands::delete_gradient_stop(const AppearanceEntrySelection& entry,
                                                      const Uuid& stop) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (auto routed = editor_.swatches.route_linked_gradient({entry}, false, "Delete Gradient Stop",
          [&](Document& scratch, const AppearanceEntrySelection& staged) {
            return scratch.appearance.delete_gradient_stop(staged, stop);
          }))
    return *routed;
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} :
      std::optional<Snapshot>{editor_.snapshot()};
  if (!editor_.session_.document.appearance.delete_gradient_stop(entry, stop))
    return failure("gradient stop delete was rejected");
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive :
                                        EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Delete Gradient Stop", *before);
  return success();
}

ActionResult AppearanceCommands::move_gradient_stop(const AppearanceEntrySelection& entry,
                                                    const Uuid& stop, double offset) {
  return edit_gradient_components({{entry,stop}},offset,false,false);
}

ActionResult AppearanceCommands::set_gradient_value(const std::vector<AppearanceEntrySelection>& entries,
                                                   const std::vector<GradientStop>& value, bool path) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (auto routed = editor_.swatches.route_linked_gradient(entries, path, "Edit Gradient",
          [&](Document& scratch, const AppearanceEntrySelection& staged) {
            return scratch.appearance.set_gradient_value({staged}, value, path);
          }))
    return *routed;
  Document candidate = editor_.session_.document;
  if (!candidate.appearance.set_gradient_value(entries, value, path))
    return failure("gradient value rejected: check locks, values or animated removed stops");
  std::vector<AnimationPropertyAddress> addresses;
  for (const auto& selection : entries) {
    const auto* values = candidate.appearance.appearance_entries(selection.target);
    if (!values) return failure("gradient owner is missing");
    const auto found = std::ranges::find(*values, selection.entry, &AppearanceEntry::id);
    if (found == values->end()) return failure("gradient entry is missing");
    const auto& stops = path ? found->path_length_material->stops : found->material.stops;
    // Stop shapes key only where this edit changed an existing stop's (CORE-033).
    std::vector<GradientStop> previous;
    if (const auto* original = editor_.session_.document.appearance.appearance_entries(selection.target)) {
      const auto entry = std::ranges::find(*original, selection.entry, &AppearanceEntry::id);
      if (entry != original->end() && (!path || entry->path_length_material))
        previous = path ? entry->path_length_material->stops : entry->material.stops;
    }
    for (const auto& stop : stops) {
      for (const auto field : {"color", "offset"})
        addresses.push_back({selection.target.id,
            gradient_stop_animation_property(selection.entry, stop.id, field, path)});
      const auto old = std::ranges::find(previous, stop.id, &GradientStop::id);
      if (old == previous.end()) continue;
      if (old->interpolation != stop.interpolation)
        addresses.push_back({selection.target.id,
            gradient_stop_animation_property(selection.entry, stop.id, "interpolation", path)});
      if (old->midpoint != stop.midpoint)
        addresses.push_back({selection.target.id,
            gradient_stop_animation_property(selection.entry, stop.id, "midpoint", path)});
    }
  }
  if (!editor_.key_component_edits(candidate, addresses)) return failure("gradient animation edit rejected");
  if (candidate.mutation_revision() == editor_.session_.document.mutation_revision()) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  std::vector<Uuid> owners;
  for (const auto& address : addresses) owners.push_back(address.owner);
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Edit Gradient", *before);
  return success();
}

ActionResult AppearanceCommands::set_gradient_stop_color(
    const AppearanceEntrySelection& entry, const Uuid& stop, Color color) {
  return edit_gradient_components({{entry,stop}},color,true,false);
}

ActionResult AppearanceCommands::arrange_gradient_stops(
    const AppearanceEntrySelection& entry, GradientStopArrangement arrangement) {
  return arrange_gradient_components(entry, arrangement, false);
}

ActionResult AppearanceCommands::set_sampled_gradient(
    const AppearanceEntrySelection& entry,
    const std::vector<GradientSample>& samples, std::size_t color_count) {
  return edit_gradient_ramp({entry}, false, "Sample Gradient Colors", [&](Document& candidate) {
    return candidate.appearance.set_sampled_gradient(entry, samples, color_count);
  });
}

ActionResult AppearanceCommands::set_gradient_sample_cleanup(
    const AppearanceEntrySelection& entry, std::size_t color_count, bool path) {
  return edit_gradient_ramp({entry}, path, "Clean Up Sampled Gradient", [&](Document& candidate) {
    return candidate.appearance.set_gradient_sample_cleanup(entry, color_count, path);
  });
}

#include "material_noise_animation_editor.inc"

ActionResult AppearanceCommands::set_sdf_source(
    const std::vector<AppearanceEntrySelection>& entries,
    std::optional<Uuid> source) {
  return set_material_source(entries, std::move(source), "sdf_source", FillMaterialType::sdf_gradient, "Set SDF Source");
}

ActionResult AppearanceCommands::set_curvature_source(
    const std::vector<AppearanceEntrySelection>& entries,
    std::optional<Uuid> source) {
  return set_material_source(entries, std::move(source), "curvature.source", FillMaterialType::curvature,
                             "Set Curvature Source");
}

ActionResult AppearanceCommands::set_thickness_source(
    const std::vector<AppearanceEntrySelection>& entries,
    std::optional<Uuid> source) {
  return set_material_source(entries, std::move(source), "thickness.source", FillMaterialType::thickness,
                             "Set Thickness Source");
}

ActionResult AppearanceCommands::set_material_source(const std::vector<AppearanceEntrySelection>& entries,
    std::optional<Uuid> source, std::string_view field_name, FillMaterialType type, std::string_view label) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const AnimationValue value = optional_reference_value(source);
  if (entries.empty() || !valid_sdf_reference(editor_.session_.document, value)) return failure("select a geometry-producing source");
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  std::unordered_set<std::string> seen;
  for (const auto& entry : entries) {
    const auto property = material_animation_property(entry.entry, field_name);
    if (!seen.insert(entry.target.id.text() + property).second) continue;
    auto field = std::string_view(property);
    const auto* displayed = material_animation_target(editor_.session.evaluated_document(), entry.target.id, field);
    auto* base = mutable_sdf_reference_target(candidate, entry.target.id, property);
    if (!candidate.appearance.appearance_entries(entry.target) || !base || !displayed ||
        displayed->type != type ||
        !animation_component_editable(candidate, {entry.target.id, property}))
      return failure("Source edit was rejected without partial mutation");
    const auto* track = candidate.find_base_animation_track(entry.target.id, property);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(entry.target.id, property, editor_.timeline_.current_frame, value, editor_.timeline_.default_interpolation))
        return failure("Source key was rejected without partial mutation");
    } else *base = source;
    owners.push_back(entry.target.id);
  }
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history(std::string(label), *before);
  return success();
}

ActionResult AppearanceCommands::edit_curvature_occluders(
    const std::vector<AppearanceEntrySelection>& entries, std::optional<Uuid> entry, std::optional<Uuid> replacement) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (entries.empty() || (replacement && !valid_sdf_reference(editor_.session_.document, optional_reference_value(replacement))))
    return failure("select a geometry-producing occluder");
  Document candidate = editor_.session_.document;
  std::vector<Uuid> owners;
  for (const auto& selected : entries) {
    const auto property = material_animation_property(selected.entry, "curvature.mode");
    auto field = std::string_view(property);
    auto* material = mutable_material_animation_target(candidate, selected.target.id, field);
    if (!material || material->type != FillMaterialType::curvature)
      return failure("Curvature occluder edit was rejected without partial mutation");
    auto& list = material->curvature_occluders;
    if (!entry && !replacement) list.clear();
    else if (!entry) {
      if (std::ranges::find(list, *replacement) == list.end()) {
        if (list.size() >= kMaxCurvatureListEntries) return failure("Curvature occluder limit reached");
        list.push_back(*replacement);
      }
    } else if (const auto at = std::ranges::find(list, *entry); at != list.end()) {
      // A mixed selection edits only the fills that hold the entry.
      if (!replacement || std::ranges::find(list, *replacement) != list.end()) list.erase(at);
      else *at = *replacement;
    }
    if (std::ranges::find(owners, selected.target.id) == owners.end()) owners.push_back(selected.target.id);
  }
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.snapshot();
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  editor_.evaluate();
  editor_.push_history("Edit Curvature Occluders", before);
  return success();
}

ActionResult AppearanceCommands::set_pattern_source(
    const std::vector<AppearanceEntrySelection>& entries, std::optional<Uuid> source) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (entries.empty()) return failure("select a Pattern fill");
  Document candidate = editor_.session_.document;
  if (!candidate.appearance.set_pattern_source(entries, source)) return failure("select a Pattern object as the fill source");
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  std::vector<Uuid> owners;
  for (const auto& entry : entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document, std::move(candidate), owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Set Pattern Source", *before);
  return success();
}

ActionResult AppearanceCommands::set_mapping_space(
    const std::vector<AppearanceEntrySelection>& entries, MappingSpace space) {
  return set_material_properties(entries,{.mapping_space=space},"Set Mapping Space");
}

}  // namespace vecto::core
