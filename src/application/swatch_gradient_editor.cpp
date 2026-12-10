// SWATCH-002 gradient swatch commands and linked gradient field routing.
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::string skipped_message(std::size_t applied, std::size_t requested) {
  return applied < requested ? std::to_string(requested - applied) + " ineligible target(s) skipped"
                             : std::string{};
}

AppearanceEntrySelection field_selection(const Document& document, const AnimationPropertyAddress& field,
                                         const GradientFieldRef& ref) {
  return {appearance_target_holding(document, field.owner, ref.entry.text()), ref.entry};
}

// Stroke color targets whose along-path gradient is missing or disabled.
std::vector<AppearanceEntrySelection> strokes_without_gradient(const Document& document,
                                                               const std::vector<AnimationPropertyAddress>& targets) {
  std::vector<AppearanceEntrySelection> strokes;
  for (const auto& target : targets) {
    const auto color = canonical_color_address(document, target);
    const auto owner = appearance_property_target(document, color.owner, color.property);
    const auto* entries = document.appearance.appearance_entries(owner);
    if (!entries) continue;
    for (const auto& entry : *entries)
      if (entry.kind == AppearanceEntryKind::stroke && appearance_color_animation_property(entry.id) == color.property &&
          !(entry.path_length_material && entry.path_length_material->enabled))
        strokes.push_back({owner, entry.id});
  }
  return strokes;
}
}  // namespace

ActionResult SwatchCommands::create_gradient_swatch(std::string name, std::vector<GradientStop> stops, SwatchType type,
                                                    const Uuid& group, Uuid* created) {
  // Fresh identities: a swatch never shares stop ids with the field it came from.
  for (auto& stop : stops) stop.id = {};
  Uuid id;
  auto result = swatch_action("New Gradient Swatch", [&] {
    SwatchIntent swatch{{}, std::move(name), type, SwatchKind::gradient, group, {}, std::move(stops)};
    id = editor_.session_.document.swatches.create_swatch(std::move(swatch));
    return !id.empty();
  });
  if (!result.ok) return failure("Gradient swatches need 2-256 valid stops");
  if (created) *created = id;
  return result;
}

ActionResult SwatchCommands::edit_swatch_stops(const Uuid& id, std::vector<GradientStop> stops, std::string label) {
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
  if (!swatch || swatch->kind != SwatchKind::gradient) return failure("Gradient swatch is missing");
  // A linked stop color follows its color swatch: keep the authored base, never
  // the resolved value shown by the editor.
  for (auto& stop : stops)
    if (swatch_link(editor_.session_.document, {id, swatch_stop_property(stop.id, "color")}))
      if (const auto found = std::ranges::find(swatch->stops, stop.id, &GradientStop::id); found != swatch->stops.end())
        stop.color = found->color;
  Document candidate = editor_.session_.document;
  if (!candidate.swatches.set_swatch_stops(id, std::move(stops)))
    return failure("Gradient swatch edit rejected: check values or animated removed stops");
  // Key only the channels this edit changed (new stops key both, like ramp edits).
  std::vector<AnimationPropertyAddress> addresses;
  const auto& previous = editor_.session_.document.swatches.find_swatch(id)->stops;
  for (const auto& stop : candidate.swatches.find_swatch(id)->stops) {
    const auto old = std::ranges::find(previous, stop.id, &GradientStop::id);
    const bool added = old == previous.end();
    if (added || old->offset != stop.offset) addresses.push_back({id, swatch_stop_property(stop.id, "offset")});
    if (added || old->interpolation != stop.interpolation)
      addresses.push_back({id, swatch_stop_property(stop.id, "interpolation")});
    if (added || old->midpoint != stop.midpoint) addresses.push_back({id, swatch_stop_property(stop.id, "midpoint")});
    AnimationPropertyAddress color{id, swatch_stop_property(stop.id, "color")};
    if ((added || old->color != stop.color) && !swatch_link(candidate, color)) addresses.push_back(std::move(color));
  }
  if (!editor_.key_component_edits(candidate, addresses)) return failure("Gradient swatch animation edit rejected");
  candidate.swatches.refresh_gradient_link_values();
  if (candidate == editor_.session_.document) return success();
  const auto before = editor_.session_.transaction ? std::optional<Snapshot>{} : std::optional<Snapshot>{editor_.snapshot()};
  publish_component_edit(editor_.session_.document, std::move(candidate), {id});
  editor_.evaluation_.set_quality(editor_.session_.transaction ? EvaluationQuality::interactive : EvaluationQuality::preview);
  editor_.evaluate();
  if (before) editor_.push_history(std::move(label), *before);
  return success();
}

ActionResult SwatchCommands::edit_swatch_stop_color(const Uuid& id, const Uuid& stop, Color color) {
  const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
  if (!swatch || swatch->kind != SwatchKind::gradient ||
      std::ranges::find(swatch->stops, stop, &GradientStop::id) == swatch->stops.end())
    return failure("Gradient swatch stop is missing");
  return editor_.colors.edit_color_values({{{}, id, swatch_stop_property(stop, "color"), color}}, "Edit Gradient Swatch Stop");
}

std::optional<ActionResult> SwatchCommands::route_linked_gradient(const std::vector<AppearanceEntrySelection>& entries,
    bool path, std::string label, const std::function<bool(Document&, const AppearanceEntrySelection&)>& edit) {
  std::optional<Uuid> swatch;
  bool local = false, mixed = false;
  for (const auto& entry : entries) {
    const auto* link = gradient_swatch_link(editor_.session_.document, {entry.target.id, gradient_field_property(entry.entry, path)});
    if (!link) { local = true; continue; }
    if (swatch && *swatch != link->swatch) mixed = true;
    if (!swatch) swatch = link->swatch;
  }
  if (!swatch) return std::nullopt;
  if (local || mixed) return failure("Linked gradients are mixed: Make Unique before editing them together");
  const auto* resource = editor_.session_.document.swatches.find_swatch(*swatch);
  if (!resource || !editor_.session_.document_open) return failure("Gradient swatch is missing");
  // Stage the swatch's base stops on the first linked field, run the ordinary
  // field edit there, and write the edited stops back to the swatch.
  Document scratch = editor_.session_.document;
  const auto& entry = entries.front();
  const AnimationPropertyAddress field{entry.target.id, gradient_field_property(entry.entry, path)};
  auto* stops = mutable_gradient_field_stops(scratch, field);
  if (!stops) return failure("Gradient entry is missing");
  *stops = resource->stops;
  if (!edit(scratch, entry)) return failure("Gradient edit rejected");
  stops = mutable_gradient_field_stops(scratch, field);
  if (!stops) return failure("Gradient entry is missing");
  return edit_swatch_stops(*swatch, *stops, std::move(label));
}

ActionResult SwatchCommands::add_gradient_field_stops(const std::vector<AnimationPropertyAddress>& fields, double offset,
                                                      Color color, std::vector<AnimationPropertyAddress>& added) {
  if (!editor_.session_.transaction) return failure("Adding gradient stops needs an open transaction");
  std::vector<Uuid> linked_swatches;
  for (const auto& field : fields) {
    const auto ref = parse_gradient_field_property(field.property);
    if (!ref || !gradient_field_stops(editor_.session_.document, field)) continue;
    const auto* link = gradient_swatch_link(editor_.session_.document, field);
    const auto swatch = link ? std::optional<Uuid>{link->swatch} : std::nullopt;
    if (swatch) {
      if (std::ranges::find(linked_swatches, *swatch) != linked_swatches.end()) continue;
      linked_swatches.push_back(*swatch);
    }
    const auto current_stops = [&]() -> std::vector<GradientStop> {
      if (!swatch) return *gradient_field_stops(editor_.session_.document, field);
      const auto* resource = editor_.session_.document.swatches.find_swatch(*swatch);
      return resource ? resource->stops : std::vector<GradientStop>{};
    };
    const auto before = current_stops();
    const auto selection = field_selection(editor_.session_.document, field, *ref);
    const auto result = ref->path ? editor_.appearance.add_path_gradient_stop(selection, offset, color)
                                  : editor_.appearance.add_gradient_stop(selection, offset, color);
    if (!result.ok) return result;
    for (const auto& stop : current_stops()) {
      if (std::ranges::find(before, stop.id, &GradientStop::id) != before.end()) continue;
      if (swatch) added.push_back({*swatch, swatch_stop_property(stop.id, "color")});
      else added.push_back({field.owner, gradient_stop_animation_property(ref->entry, stop.id, "color", ref->path)});
    }
  }
  return added.empty() ? failure("No gradient to add a stop to") : success();
}

ActionResult SwatchCommands::apply_gradient_swatch(const Uuid& id, const std::vector<AnimationPropertyAddress>& targets,
                                                   SwatchApplyMode mode) {
  const auto strokes = strokes_without_gradient(editor_.session_.document, targets);
  if (strokes.empty() || !editor_.session_.document.swatches.find_swatch(id)) return apply_gradient_swatch_fields(id, targets, mode);
  const bool own = !editor_.session_.transaction;
  if (own) if (auto begun = editor_.session.begin_transaction("Apply Gradient Swatch"); !begun.ok) return begun;
  // Per stroke: an ineligible one (e.g. a brush stroke) is skipped by the field apply below.
  for (const auto& stroke : strokes) (void)editor_.appearance.set_path_length_material({stroke}, true);
  auto result = apply_gradient_swatch_fields(id, targets, mode);
  if (!own) return result;
  if (!result.ok) { (void)editor_.session.cancel_transaction(); return result; }
  auto commit = editor_.session.commit_transaction();
  if (commit.ok && commit.message.empty()) commit.message = result.message;
  return commit;
}

ActionResult SwatchCommands::apply_gradient_swatch_fields(const Uuid& id, const std::vector<AnimationPropertyAddress>& targets,
                                                          SwatchApplyMode mode) {
  const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
  if (!swatch) return failure("Swatch is missing");
  const bool link = mode == SwatchApplyMode::link ||
      (mode == SwatchApplyMode::automatic && swatch->type != SwatchType::plain);
  if (link) {
    if (swatch->type == SwatchType::plain)
      return failure("Plain swatches copy their value; convert to Global to link");
    std::size_t linked = 0;
    auto result = swatch_action("Link Gradient Swatch", [&] {
      return (linked = editor_.session_.document.swatches.link_gradient_swatch(id, targets)) > 0;
    });
    if (!result.ok) return failure("No eligible gradient targets to link");
    return success(skipped_message(linked, targets.size()));
  }
  // Copy: the authored stops at the current frame become each field's local value.
  const auto stops = sampled_gradient_swatch_stops(editor_.session_.document, id, editor_.timeline_.current_frame);
  if (!stops) return failure("Gradient swatch is missing");
  const bool own = !editor_.session_.transaction;
  if (own) if (auto begun = editor_.session.begin_transaction("Apply Gradient Swatch"); !begun.ok) return begun;
  std::size_t copied = 0;
  for (const auto& target : targets) {
    const auto field = gradient_apply_field(editor_.session_.document, target);
    const auto ref = field ? parse_gradient_field_property(field->property) : std::nullopt;
    if (!ref) continue;
    const auto selection = field_selection(editor_.session_.document, *field, *ref);
    if (gradient_swatch_link(editor_.session_.document, *field) && !make_swatch_links_unique({*field}).ok) continue;
    if (!gradient_field_stops(editor_.session_.document, *field) &&
        !editor_.appearance.set_fill_material_type({selection}, FillMaterialType::linear_gradient).ok) continue;
    if (editor_.appearance.set_gradient_value({selection}, *stops, ref->path).ok) ++copied;
  }
  if (!own) return copied ? success(skipped_message(copied, targets.size())) : failure("No eligible gradient targets");
  if (!copied) { (void)editor_.session.cancel_transaction(); return failure("No eligible gradient targets"); }
  auto result = editor_.session.commit_transaction();
  if (result.ok && result.message.empty()) result.message = skipped_message(copied, targets.size());
  return result;
}

}  // namespace vecto::core
