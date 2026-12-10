#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <unordered_set>

#include <optional>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success() { return {true, {}}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }
#include "material_parameter_animation_edit.inc"
#include "material_mapping_edit.inc"
#include "material_noise_edit.inc"
}  // namespace

ActionResult AppearanceCommands::set_path_length_material(
    const std::vector<AppearanceEntrySelection>& entries, bool enabled, PathGradientMode initial_mode) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if (!candidate.appearance.set_path_length_material(entries, enabled, initial_mode))
    return failure("Path Length material edit was rejected");
  std::vector<AppearanceEntrySelection> existing;
  std::vector<Uuid> owners;
  for(const auto& entry:entries) {
    const auto address=path_material_animation_property(entry.entry,"enabled");
    auto field=std::string_view(address);
    if(path_material_animation_target(candidate,entry.target.id,field)) existing.push_back(entry);
    owners.push_back(entry.target.id);
  }
  if(!key_material_patch(candidate,editor_.session_.document,existing,{.path_enabled=enabled},editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
    return failure("Stroke gradient enable animation was rejected");
  if(candidate==editor_.session_.document) return success();
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history(enabled ? "Enable Stroke Gradient"
                                   : "Disable Stroke Gradient", *before);
  return success();
}

ActionResult AppearanceCommands::set_path_gradient_mode(
    const std::vector<AppearanceEntrySelection>& entries,
    PathGradientMode mode, bool create_if_missing) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if (!candidate.appearance.set_path_gradient_mode(entries, mode, create_if_missing) ||
      !key_material_patch(candidate,editor_.session_.document,entries,{.path_mode=mode},editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
    return failure("Stroke gradient mode edit was rejected");
  if(candidate==editor_.session_.document) return success();
  std::vector<Uuid> owners; for(const auto& entry:entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Set Stroke Gradient Mode", *before);
  return success();
}

ActionResult AppearanceCommands::set_path_gradient_properties(
    const std::vector<AppearanceEntrySelection>& entries, const MaterialProperties& properties) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if(properties.noise || properties.noise_settings) {
    const auto result=prepare_material_noise_patch(candidate,editor_.session_.document,editor_.session.evaluated_document(),entries,
        properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true);
    if(!result.ok) return result;
  } else if(!candidate.appearance.set_path_gradient_properties(entries,properties))
    return failure("Stroke gradient parameter edit was rejected");
  if(!preserve_material_mapping_axis(candidate,editor_.session_.document,editor_.session.evaluated_document(),editor_.evaluation_.evaluator().scene(),
      editor_.session_.selection.primary,entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
    return failure("Stroke mapping space needs an invertible evaluated axis");
  if (!key_material_patch(candidate,editor_.session_.document,entries,properties,editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
    return failure("Stroke gradient parameter edit was rejected");
  if (candidate==editor_.session_.document) return success();
  std::vector<Uuid> owners; for (const auto& entry:entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Edit Stroke Gradient",*before);
  return success();
}

ActionResult AppearanceCommands::add_path_gradient_stop(
    const AppearanceEntrySelection& entry, double position, Color color) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (auto routed = editor_.swatches.route_linked_gradient({entry}, true, "Add Path Length Stop",
          [&](Document& scratch, const AppearanceEntrySelection& staged) {
            return !scratch.appearance.add_path_gradient_stop(staged, position, color).text().empty();
          }))
    return *routed;
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  if (editor_.session_.document.appearance.add_path_gradient_stop(entry, position, color).text().empty())
    return failure("Path Length stop add was rejected");
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Add Path Length Stop", *before);
  return success();
}

ActionResult AppearanceCommands::delete_path_gradient_stops(
    const std::vector<PathGradientStopSelection>& stops) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (!stops.empty()) {
    std::vector<AppearanceEntrySelection> entries;
    for (const auto& stop : stops) entries.push_back(stop.appearance);
    if (auto routed = editor_.swatches.route_linked_gradient(entries, true, "Delete Path Length Stop",
            [&](Document& scratch, const AppearanceEntrySelection& staged) {
              return scratch.appearance.delete_path_gradient_stops({{staged, stops.front().stop}});
            }))
      return *routed;
  }
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  if (!editor_.session_.document.appearance.delete_path_gradient_stops(stops))
    return failure("Path Length stop delete was rejected");
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Delete Path Length Stop", *before);
  return success();
}

ActionResult AppearanceCommands::move_path_gradient_stops(
    const std::vector<PathGradientStopSelection>& stops, double position) {
  return edit_gradient_components(stops,position,false,true);
}

ActionResult AppearanceCommands::set_path_gradient_stop_colors(
    const std::vector<PathGradientStopSelection>& stops, Color color) {
  return edit_gradient_components(stops,color,true,true);
}

ActionResult AppearanceCommands::reverse_path_gradients(
    const std::vector<AppearanceEntrySelection>& entries, std::optional<bool> value) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  if(entries.empty()) return failure("select a Stroke gradient");
  Document candidate=editor_.session_.document;
  std::vector<Uuid> owners;
  for(const auto& entry:entries) {
    const auto address=path_material_animation_property(entry.entry,"reverse");
    auto field=std::string_view(address);
    const auto* sampled=path_material_animation_target(editor_.session.evaluated_document(),entry.target.id,field);
    if(!sampled) return failure("Stroke gradient is missing");
    const bool reversed=value.value_or(!sampled->reverse);
    if(!candidate.appearance.reverse_path_gradients({entry},reversed) ||
        !key_material_patch(candidate,editor_.session_.document,{entry},{.path_reverse=reversed},editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
      return failure("Path Length reverse was rejected");
    owners.push_back(entry.target.id);
  }
  if(candidate==editor_.session_.document) return success();
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Reverse Path Length Gradient", *before);
  return success();
}

ActionResult AppearanceCommands::set_path_gradient_extend(
    const std::vector<AppearanceEntrySelection>& entries,
    GradientExtendMode extend) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if (!candidate.appearance.set_path_gradient_extend(entries, extend) ||
      !key_material_patch(candidate,editor_.session_.document,entries,{.extend=extend},editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
    return failure("Path Length gradient spread was rejected");
  if(candidate==editor_.session_.document) return success();
  std::vector<Uuid> owners; for(const auto& entry:entries) owners.push_back(entry.target.id);
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Set Path Length Gradient Spread", *before);
  return success();
}

ActionResult AppearanceCommands::set_path_gradient_mapping(
    const AppearanceEntrySelection& entry,
    const AffineTransform& mapping) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{}
                                   : std::optional<Snapshot>{editor_.snapshot()};
  Document candidate=editor_.session_.document;
  if (!candidate.appearance.set_path_gradient_mapping(entry, mapping) ||
      !key_material_patch(candidate,editor_.session_.document,{entry},{.mapping_transform=mapping},editor_.timeline_.auto_key,editor_.timeline_.current_frame,editor_.timeline_.default_interpolation,true))
    return failure("Path Length gradient mapping was rejected");
  if(candidate==editor_.session_.document) return success();
  publish_component_edit(editor_.session_.document,std::move(candidate),{entry.target.id});
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive
                                      : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history("Set Path Length Gradient Mapping", *before);
  return success();
}

ActionResult AppearanceCommands::arrange_path_gradient_stops(
    const AppearanceEntrySelection& entry, GradientStopArrangement arrangement) {
  return arrange_gradient_components(entry, arrangement, true);
}

ActionResult AppearanceCommands::set_sampled_path_gradient(
    const AppearanceEntrySelection& entry,
    const std::vector<GradientSample>& samples, std::size_t color_count) {
  return edit_gradient_ramp({entry}, true, "Sample Path Length Gradient", [&](Document& candidate) {
    return candidate.appearance.set_sampled_path_gradient(entry, samples, color_count);
  });
}


const std::vector<Uuid>& AppearanceCommands::selected_freeform_points(const AppearanceEntrySelection& entry) const {
    static const std::vector<Uuid> empty;
    return editor_.session_.freeform_point_entry == entry ? editor_.session_.freeform_point_selection : empty;
  }

void AppearanceCommands::select_freeform_points(const AppearanceEntrySelection& entry, std::vector<Uuid> points) {
    editor_.session_.freeform_point_entry = entry; editor_.session_.freeform_point_selection = std::move(points);
  }

}  // namespace vecto::core
