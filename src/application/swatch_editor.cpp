#include "vecto/core/editor_core.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/swatch.hpp"
#include "swatch_color_routing.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {
ActionResult success(std::string message = {}) { return {true, std::move(message)}; }
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::string skipped_message(std::size_t applied, std::size_t requested) {
  return applied < requested ? std::to_string(requested - applied) + " ineligible target(s) skipped"
                             : std::string{};
}

std::string_view type_label(SwatchType type) noexcept {
  switch (type) {
    case SwatchType::plain: return "Convert to Plain";
    case SwatchType::spot: return "Convert to Spot";
    case SwatchType::global: break;
  }
  return "Convert to Global";
}
}  // namespace

SwatchColorRoute route_swatch_color_edit(const Document& document,
    std::vector<AnimationSample> values, bool force_local,
    std::span<const ColorComponentHueHint> powerless_hues) {
  std::vector<AnimationPropertyAddress> linked;
  std::vector<Uuid> swatches;
  bool local = false;
  // SWATCH-002: stops of a gradient-linked field edit the gradient swatch's stops.
  for (auto& value : values)
    if (auto stop = linked_gradient_stop_address(document, {value.owner, value.property})) {
      value.owner = std::move(stop->owner);
      value.property = std::move(stop->property);
    }
  std::vector<std::optional<double>> routed_hues;
  if (!powerless_hues.empty()) {
    routed_hues.resize(values.size());
    for (const auto& hint : powerless_hues) {
      const auto address = linked_gradient_stop_address(document, hint.color).value_or(hint.color);
      for (std::size_t i = 0; i < values.size(); ++i)
        if (!routed_hues[i] && values[i].owner == address.owner && values[i].property == address.property)
          routed_hues[i] = hint.hue;
    }
  }
  for (const auto& value : values) {
    const auto* link = swatch_link(document, {value.owner, value.property});
    if (!link) { local = true; continue; }
    linked.push_back(link->target);
    if (std::ranges::find(swatches, link->swatch) == swatches.end()) swatches.push_back(link->swatch);
  }
  if (linked.empty()) return {std::move(values), std::nullopt, std::move(routed_hues)};
  if (!force_local && !local && swatches.size() == 1)
    return {{{{}, swatches.front(), std::string(kSwatchColorProperty), values.front().value}}, std::nullopt,
        routed_hues.empty() ? std::vector<std::optional<double>>{} : std::vector{routed_hues.front()}};
  SwatchColorRoute route{std::move(values), document, std::move(routed_hues)};
  (void)route.unlinked->swatches.unlink_swatch(linked);
  return route;
}

void SwatchCommands::note_recent_colors(const std::vector<AnimationSample>& values) {
  std::vector<Color> colors;
  for (const auto& value : values)
    if (const auto* color = std::get_if<Color>(&value.value)) colors.push_back(*color);
  if (editor_.session_.transaction) { editor_.session_.transaction->recent_colors = std::move(colors); return; }
  for (auto color = colors.rbegin(); color != colors.rend(); ++color) editor_.session_.document.swatches.note_recent_color(*color);
}

void SwatchCommands::note_recent_color(Color color) { editor_.session_.document.swatches.note_recent_color(color); }

ActionResult SwatchCommands::swatch_action(std::string label, const std::function<bool()>& mutation) {
  if (!editor_.session_.transaction) return editor_.structural_action(std::move(label), mutation);
  if (!editor_.session_.document_open) return failure("cannot edit a closed document");
  if (!mutation()) return failure("operation made no change");
  editor_.repair_selection();
  editor_.evaluate();
  return success();
}

ActionResult SwatchCommands::begin_swatch_edit(const std::vector<Uuid>& swatches) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || editor_.tools_.pencil_stroke)
    return failure("Finish or cancel the active edit before editing swatches");
  if (swatches.empty() || !std::ranges::all_of(swatches, [&](const Uuid& id) { return editor_.session_.document.swatches.find_swatch(id); }))
    return failure("Swatch is missing");
  editor_.session_.transaction = Transaction{"Edit Swatch", editor_.snapshot(), swatches, std::nullopt};
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  return success();
}

ActionResult SwatchCommands::create_swatch(std::string name, Color color, SwatchType type,
                                           const Uuid& group, Uuid* created) {
  Uuid id;
  auto result = swatch_action("New Swatch", [&] {
    id = editor_.session_.document.swatches.create_swatch({{}, std::move(name), type, SwatchKind::color, group, color});
    return !id.empty();
  });
  if (result.ok && created) *created = id;
  return result;
}

ActionResult SwatchCommands::create_swatch_group(std::string name, Uuid* created) {
  Uuid id;
  auto result = swatch_action("New Swatch Group", [&] {
    id = editor_.session_.document.swatches.create_swatch_group(std::move(name));
    return !id.empty();
  });
  if (result.ok && created) *created = id;
  return result;
}

ActionResult SwatchCommands::rename_swatch(const Uuid& swatch, std::string name) {
  const auto* found = editor_.session_.document.swatches.find_swatch(swatch);
  if (!found || found->name == name) return failure("Swatch rename made no change");
  return swatch_action("Rename Swatch", [&] { return editor_.session_.document.swatches.rename_swatch(swatch, std::move(name)); });
}

ActionResult SwatchCommands::rename_swatch_group(const Uuid& group, std::string name) {
  const auto* found = editor_.session_.document.swatches.find_swatch_group(group);
  if (!found || found->name == name) return failure("Swatch group rename made no change");
  return swatch_action("Rename Swatch Group",
                           [&] { return editor_.session_.document.swatches.rename_swatch_group(group, std::move(name)); });
}

ActionResult SwatchCommands::set_swatch_group_collapsed(const Uuid& group, bool collapsed) {
  const auto* found = editor_.session_.document.swatches.find_swatch_group(group);
  if (!found || found->collapsed == collapsed) return failure("Swatch group state made no change");
  return swatch_action(collapsed ? "Collapse Swatch Group" : "Expand Swatch Group",
                           [&] { return editor_.session_.document.swatches.set_swatch_group_collapsed(group, collapsed); });
}

ActionResult SwatchCommands::duplicate_swatch(const Uuid& swatch, Uuid* created) {
  Uuid id;
  auto result = swatch_action("Duplicate Swatch", [&] {
    id = editor_.session_.document.swatches.duplicate_swatch(swatch);
    return !id.empty();
  });
  if (result.ok && created) *created = id;
  return result;
}

ActionResult SwatchCommands::move_swatch(const Uuid& swatch, const Uuid& group, std::size_t index) {
  const auto previous = editor_.session_.document.swatches.swatches();
  return swatch_action("Move Swatch", [&] {
    return editor_.session_.document.swatches.move_swatch(swatch, group, index) && !(editor_.session_.document.swatches.swatches() == previous);
  });
}

ActionResult SwatchCommands::delete_swatches(const std::vector<Uuid>& swatches) {
  return swatch_action(swatches.size() == 1 ? "Delete Swatch" : "Delete Swatches",
                           [&] {
                             return editor_.session_.document.swatches.delete_swatches(
                                 swatches, editor_.timeline_.current_frame);
                           });
}

ActionResult SwatchCommands::delete_swatch_group(const Uuid& group, bool delete_members) {
  return swatch_action("Delete Swatch Group",
                           [&] { return editor_.session_.document.swatches.delete_swatch_group(group, delete_members); });
}

ActionResult SwatchCommands::set_swatch_type(const Uuid& swatch, SwatchType type) {
  const auto* found = editor_.session_.document.swatches.find_swatch(swatch);
  if (!found || found->type == type) return failure("Swatch type made no change");
  return swatch_action(std::string(type_label(type)),
                           [&] {
                             return editor_.session_.document.swatches.set_swatch_type(
                                 swatch, type, editor_.timeline_.current_frame);
                           });
}

ActionResult SwatchCommands::edit_swatch_color(const std::vector<Uuid>& swatches, Color color) {
  std::vector<AnimationSample> values;
  for (const auto& id : swatches) {
    if (!editor_.session_.document.swatches.find_swatch(id)) return failure("Swatch is missing");
    values.push_back({{}, id, std::string(kSwatchColorProperty), color});
  }
  return editor_.colors.edit_color_values(values, "Edit Swatch");
}

ActionResult SwatchCommands::apply_swatch(const Uuid& id, const std::vector<AnimationPropertyAddress>& targets,
                                          SwatchApplyMode mode) {
  const auto* swatch = editor_.session_.document.swatches.find_swatch(id);
  if (!swatch) return failure("Swatch is missing");
  if (swatch->kind == SwatchKind::gradient) return apply_gradient_swatch(id, targets, mode);
  const bool link = mode == SwatchApplyMode::link ||
      (mode == SwatchApplyMode::automatic && swatch->type != SwatchType::plain);
  if (link) {
    if (swatch->type == SwatchType::plain)
      return failure("Plain swatches copy their value; convert to Global to link");
    std::size_t linked = 0;
    const auto color = swatch->color;
    auto result = swatch_action("Link Swatch", [&] {
      return (linked = editor_.session_.document.swatches.link_swatch(id, targets)) > 0;
    });
    if (!result.ok) return failure("No eligible color targets to link");
    // Inside a preview/picker transaction Recent updates only when it commits.
    if (editor_.session_.transaction) editor_.session_.transaction->recent_colors = {color};
    else editor_.session_.document.swatches.note_recent_color(color);
    return success(skipped_message(linked, targets.size()));
  }
  // Copy applies the color the chip shows: the swatch's animation at the current frame.
  const auto copied = sampled_swatch_color(editor_.session_.document, id, editor_.timeline_.current_frame)
                          .value_or(swatch->color);
  std::vector<AnimationSample> values;
  for (const auto& requested : targets)
    if (const auto target = canonical_color_address(editor_.session_.document, requested);
        animatable_property_type(editor_.session_.document, target.owner, target.property) == AnimationValueType::color &&
        (swatch_link(editor_.session_.document, target) || animation_component_editable(editor_.session_.document, target)))
      values.push_back({{}, target.owner, target.property, copied});
  if (values.empty()) return failure("No eligible color targets");
  const auto count = values.size();
  editor_.session_.swatch_force_local = true;
  struct Reset { bool& flag; ~Reset() { flag = false; } } reset{editor_.session_.swatch_force_local};
  auto result = editor_.colors.edit_color_values(values, "Apply Swatch");
  if (result.ok && result.message.empty()) result.message = skipped_message(count, targets.size());
  return result;
}

ActionResult SwatchCommands::link_colors(const AnimationPropertyAddress& requested,
                                         const std::vector<AnimationPropertyAddress>& targets, Uuid* created) {
  auto& document = editor_.session_.document;
  const auto source = canonical_color_address(document, requested);
  if (const auto* link = swatch_link(document, source)) {
    const auto* swatch = document.swatches.find_swatch(link->swatch);
    if (swatch && swatch->type != SwatchType::plain) return apply_swatch(swatch->id, targets, SwatchApplyMode::link);
  }
  if (!swatch_link_source_eligible(document, source))
    return failure("The sampled color can't be linked: 3D material, light and locked colors stay unlinked");
  // A source linked to a Plain swatch shows that swatch's value; otherwise its own base color.
  std::optional<Color> value = linked_color_value(document, source);
  if (!value) {
    const auto base = animation_base_value(document, source.owner, source.property);
    if (const auto* color = base ? std::get_if<Color>(&*base) : nullptr) value = *color;
  }
  if (!value) return failure("The sampled property is not a color");
  std::vector<AnimationPropertyAddress> uses{source};
  for (const auto& requested_target : targets) {
    const auto target = canonical_color_address(document, requested_target);
    if (target != source && swatch_linkable(document, target) && std::ranges::find(uses, target) == uses.end())
      uses.push_back(target);
  }
  if (uses.size() < 2)
    return failure("No eligible color targets to link: a keyed color can't follow a swatch; remove its keys first");

  // The source's own keys (whole color and OKLCH components) move onto the new swatch,
  // so the animation is shared by every use instead of being dropped. Prepared on a
  // copy: the document changes only when every step succeeds.
  Document candidate = document;
  const auto id = candidate.swatches.create_swatch(
      {{}, color_hex(*value), SwatchType::global, SwatchKind::color, {}, *value});
  if (id.empty()) return failure("The swatch could not be created");
  for (const auto& track : color_field_tracks(candidate, source)) {
    std::string property(kSwatchColorProperty);
    if (const auto component = parse_color_component_property(track.property))
      property = color_component_animation_property(property, component->component);
    if (!candidate.paste_animation_track(track, {id, std::move(property)}) ||
        !candidate.delete_animation_track(track.id))
      return failure("The sampled color's keys could not move onto the swatch");
  }
  const auto linked = candidate.swatches.link_swatch(id, uses);
  if (const auto source_uses = swatch_uses(candidate, id); std::ranges::find(source_uses, source) == source_uses.end())
    return failure("The sampled color can't be linked");
  auto result = swatch_action("Link Colors", [&] {
    document = std::move(candidate);
    return true;
  });
  if (!result.ok) return result;
  if (created) *created = id;
  if (editor_.session_.transaction) editor_.session_.transaction->recent_colors = {*value};
  else document.swatches.note_recent_color(*value);
  return success(skipped_message(linked > 0 ? linked - 1 : 0, targets.size()));
}

ActionResult SwatchCommands::make_swatch_links_unique(const std::vector<AnimationPropertyAddress>& targets) {
  // Uses keep the value they display at the current frame.
  auto result = swatch_action("Make Unique", [&] {
    return editor_.session_.document.swatches.unlink_swatch(targets, editor_.timeline_.current_frame) > 0;
  });
  return result.ok ? result : failure("No linked color targets");
}

ActionResult SwatchCommands::replace_swatch(const Uuid& from, const Uuid& to) {
  auto result = swatch_action("Replace Swatch", [&] { return editor_.session_.document.swatches.replace_swatch(from, to) > 0; });
  return result.ok ? result : failure("Replace requires a used swatch and a Global or Spot swatch");
}

ActionResult SwatchCommands::convert_color_to_global_swatch(Color color, std::string name, Uuid* created) {
  if (!valid_color(color)) return failure("Color must be finite with valid coverage alpha");
  Uuid id;
  auto result = swatch_action("Convert to Global", [&] {
    std::vector<AnimationPropertyAddress> uses;
    for (const auto& address : document_color_addresses(editor_.session_.document)) {
      if (swatch_link(editor_.session_.document, address)) continue;
      const auto value = animation_base_value(editor_.session_.document, address.owner, address.property);
      if (value && std::get_if<Color>(&*value) && std::get<Color>(*value) == color) uses.push_back(address);
    }
    id = editor_.session_.document.swatches.create_swatch({{}, std::move(name), SwatchType::global, SwatchKind::color, {}, color});
    if (id.empty()) return false;
    (void)editor_.session_.document.swatches.link_swatch(id, uses);
    return true;
  });
  if (result.ok && created) *created = id;
  return result;
}

ActionResult SwatchCommands::apply_swatch_sort_order(SwatchSort sort) {
  const auto order = sorted_swatch_ids(editor_.session_.document, sort);
  if (std::ranges::equal(order, editor_.session_.document.swatches.swatches().swatches, {}, {}, &SwatchIntent::id))
    return success("Swatch order already matches");
  return swatch_action("Apply Sort Order", [&] { return editor_.session_.document.swatches.reorder_swatches(order); });
}

}  // namespace vecto::core
