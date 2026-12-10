#include "vecto/core/automation_lens_flare.hpp"
#include "vecto/application/lens_flare_spot_reports.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

// LF-1: Lens Flare element describe and edits over explicit FX (docs/features/lens-flare.md). Every edit is one
// EffectProperties change (lens_flare_element / lens_flare_elements / lens_flare) through
// EffectCommands::set_effect_properties, the inspector's path, so keying, validation and undo are the desktop's.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;

LifecycleRefusal invalid(std::string message) {
  return {"invalid_request", std::move(message)};
}

LifecycleRefusal range(std::string message) {
  return {"out_of_range", std::move(message)};
}

// Bright Spots (LF-4b): the published frame's report, or the newest one (asynchronous:
// none before the GPU has reported a render).
void describe_spots(LensFlareEffectDescription& description, const Uuid& effect, const LensFlareSpots& spots) {
  description.spot_candidates = std::size_t(spots.grid.columns) * std::size_t(spots.grid.rows);
  description.lights = 0;
  const auto& reports = application::LensFlareSpotReports::instance();
  auto report = reports.find(effect, spots.key);
  description.spots_current = bool(report);
  if (!report) report = reports.latest(effect);
  if (!report) return;
  description.detected_lights = report->active();
  description.lights = report->active();
  description.spots.clear();
  description.spots_spaced = description.spots_over_max = 0;
  for (const auto& spot : report->spots) {
    if (spot.state == application::LensFlareSpotState::active) description.spots.push_back(spot.position);
    if (spot.state == application::LensFlareSpotState::spaced) ++description.spots_spaced;
    if (spot.state == application::LensFlareSpotState::over_max) ++description.spots_over_max;
  }
}

struct Located final {
  const StyleDefinitionIntent* definition{};
  const EffectEntry* effect{};
};

// A Style tag or definition ID and an FX ID in it, as API-015 addresses FX.
Refusal locate(const Document& document, const EffectRef& ref, Located& out) {
  const StyleDefinitionIntent* definition = nullptr;
  for (const auto& tag : document.appearance.style_tags())
    if (tag.id.text() == ref.style) definition = document.appearance.find_style_definition(tag.definition);
  if (!definition)
    for (const auto& candidate : document.appearance.style_definitions())
      if (candidate.id.text() == ref.style) definition = &candidate;
  if (!definition) return LifecycleRefusal{"unknown_style", "No Style tag or definition " + ref.style};
  const auto entry = std::ranges::find_if(definition->effects, [&](const EffectEntry& effect) {
    return effect.id.text() == ref.effect;
  });
  if (entry == definition->effects.end()) return LifecycleRefusal{"unknown_effect", "The Style has no FX " + ref.effect};
  out = {definition, &*entry};
  return std::nullopt;
}

std::optional<double> number_of(const AnimationValue& value) {
  if (const auto* number = std::get_if<double>(&value)) return *number;
  if (const auto* integer = std::get_if<std::int64_t>(&value)) return static_cast<double>(*integer);
  return std::nullopt;
}

// One `set` field of `element` written into `patch`: the element tables' ranges and families, Enabled and Color.
// A family attribute of another family is recorded as `not_applicable`.
Refusal write_element_field(const LensFlareElement& element, const std::string& field, const AnimationValue& value,
                            LensFlareElementPatch& patch, std::vector<PropertyTargetRefusal>& refused) {
  const std::string element_id{element.id.text()};
  if (field == "enabled") {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return invalid("enabled is a Boolean");
    patch.enabled = *flag;
    return std::nullopt;
  }
  if (field == "use_aperture") {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return invalid("use_aperture is a Boolean");
    if (!lens_flare_uses_aperture(element.kind)) refused.push_back({element_id, field, "not_applicable"});
    patch.use_aperture = *flag;
    return std::nullopt;
  }
  if (field == "face_light") {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return invalid("face_light is a Boolean");
    if (!lens_flare_faces_light(element.kind)) refused.push_back({element_id, field, "not_applicable"});
    patch.face_light = *flag;
    return std::nullopt;
  }
  if (field == "color") {
    const auto* color = std::get_if<Color>(&value);
    if (!color || !valid_color(*color)) return invalid("color is a valid colour");
    patch.color = *color;
    return std::nullopt;
  }
  // Textured (LF-5) and the ghosts' Texture inside (LF-7): Texture by its library name
  // ("none": -1) as well as its index (below); Image is a document image ID, "" for none
  // (the Texture).
  if (field == "texture") {
    if (const auto* name = std::get_if<std::string>(&value)) {
      const auto found = std::ranges::find(lens_flare_optical_texture_names, *name);
      if (*name != "none" && found == lens_flare_optical_texture_names.end())
        return invalid("texture is a library texture name, \"none\" or an index");
      if (!lens_flare_uses_texture(element.kind)) refused.push_back({element_id, field, "not_applicable"});
      patch.texture = *name == "none" ? -1 : std::int32_t(found - lens_flare_optical_texture_names.begin());
      return std::nullopt;
    }
  }
  if (field == "image") {
    const auto* id = std::get_if<std::string>(&value);
    if (!id || (!id->empty() && !is_uuid_v7(*id))) return invalid("image is a document image ID or \"\"");
    if (!lens_flare_uses_texture(element.kind)) refused.push_back({element_id, field, "not_applicable"});
    patch.image = id->empty() ? std::nullopt : std::optional<Uuid>{Uuid{*id}};
    return std::nullopt;
  }
  for (const auto& property : lens_flare_element_properties()) {
    if (property.field != field) continue;
    const auto number = number_of(value);
    if (!number || !std::isfinite(*number)) return invalid(field + " is a finite number");
    if (*number < property.minimum || *number > property.maximum) return range(field + " is outside its range");
    if (!lens_flare_family_applies(property.family, element.kind))
      refused.push_back({element_id, field, "not_applicable"});
    patch.*property.patch = *number;
    return std::nullopt;
  }
  for (const auto& property : lens_flare_element_integers()) {
    if (property.field != field) continue;
    const auto number = number_of(value);
    if (!number || !std::isfinite(*number) || std::floor(*number) != *number) return invalid(field + " is an integer");
    if (*number < property.minimum || *number > property.maximum) return range(field + " is outside its range");
    if (field == "blades" && *number > 0 && *number < 3) return range("blades is 0 (circles) or 3 to 16");
    if (!lens_flare_family_applies(property.family, element.kind))
      refused.push_back({element_id, field, "not_applicable"});
    patch.*property.patch = static_cast<std::int32_t>(*number);
    return std::nullopt;
  }
  return LifecycleRefusal{"unknown_property", "Not a Lens Flare element field: " + field};
}

// One `set_group` field written into `patch`: the group table's ranges, Enabled and Tint.
Refusal write_group_field(const std::string& field, const AnimationValue& value, LensFlareGroupPatch& patch) {
  if (field == "enabled") {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return invalid("enabled is a Boolean");
    patch.enabled = *flag;
    return std::nullopt;
  }
  if (field == "tint") {
    const auto* color = std::get_if<Color>(&value);
    if (!color || !valid_color(*color)) return invalid("tint is a valid colour");
    patch.tint = *color;
    return std::nullopt;
  }
  for (const auto& property : lens_flare_group_properties()) {
    if (property.field != field) continue;
    const auto number = number_of(value);
    if (!number || !std::isfinite(*number)) return invalid(field + " is a finite number");
    if (*number < property.minimum || *number > property.maximum) return range(field + " is outside its range");
    patch.*property.patch = *number;
    return std::nullopt;
  }
  return LifecycleRefusal{"unknown_property", "Not a Lens Flare group field: " + field};
}

// A whole ramp; one with the element's stop count keeps its stop IDs so the stop tracks follow.
Refusal write_ramp(const LensFlareElement& element, const std::vector<GradientStop>& stops,
                   LensFlareElementPatch& patch, std::vector<PropertyTargetRefusal>& refused) {
  if (stops.size() == 1 || stops.size() > kLensFlareMaxRampStops)
    return LifecycleRefusal{"limit_exceeded", "A ramp has no stops (use Color) or 2 to 16 stops"};
  if (element.kind != LensFlareElementKind::ghost_chain && element.kind != LensFlareElementKind::image_ghost)
    refused.push_back({std::string(element.id.text()), "ramp", "not_applicable"});
  std::vector<GradientStop> ramp;
  ramp.reserve(stops.size());
  const bool keep_ids = stops.size() == element.ramp.size();
  for (std::size_t i = 0; i < stops.size(); ++i) {
    auto stop = stops[i];
    if (!std::isfinite(stop.offset) || stop.offset < 0 || stop.offset > 1) return range("Ramp stop offsets are 0 to 1");
    if (!valid_color(stop.color)) return invalid("Ramp stop colours are valid colours");
    if (!valid_gradient_stop_shape(stop)) return range("Ramp stop midpoints are 0.05 to 0.95");
    stop.id = keep_ids ? element.ramp[i].id : make_uuid_v7();
    ramp.push_back(std::move(stop));
  }
  patch.ramp = std::move(ramp);
  return std::nullopt;
}
// A response curve from (position, value) points with smooth handles; a curve with the
// element's point count keeps its point IDs so the point tracks follow.
Refusal write_curve(const LensFlareElement& element, const std::string& field,
                    const std::vector<std::pair<double, double>>& points, LensFlareElementPatch& patch) {
  const auto* curve = find_lens_flare_curve(field);
  if (!curve) return LifecycleRefusal{"unknown_property", "Not a Lens Flare response curve: " + field};
  if (points.size() == 1 || points.size() > kLensFlareMaxCurvePoints)
    return LifecycleRefusal{"limit_exceeded", "A response curve is empty (flat) or has 2 to 16 points"};
  const auto& existing = element.*curve->member;
  std::vector<SplineProfilePoint> result;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto [position, value] = points[i];
    const double previous = i == 0 ? 0. : points[i - 1].first;
    const double next = i + 1 == points.size() ? 1. : points[i + 1].first;
    SplineProfilePoint point;
    point.id = existing.size() == points.size() ? existing[i].id : make_uuid_v7();
    point.position = position;
    point.value = value;
    if (i > 0) point.in_handle = {-(position - previous) / 3., 0.};
    if (i + 1 < points.size()) point.out_handle = {(next - position) / 3., 0.};
    result.push_back(point);
  }
  if (!valid_lens_flare_curve(result))
    return range("Curve points run from position 0 to 1 in order, with values 0 to 1");
  patch.*curve->patch = std::move(result);
  return std::nullopt;
}
}  // namespace

LensFlareDescribeResult AutomationCommands::describe_lens_flares(std::span<const EffectRef> effects) const {
  LensFlareDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) {
    result.refusal = LifecycleRefusal{"document_closed", "No document is open"};
    return result;
  }
  if (effects.empty() || effects.size() > kLensFlareDescribed) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Name 1 to 16 Lens Flare FX"};
    return result;
  }
  const auto& document = session.document;
  for (const auto& ref : effects) {
    Located located;
    if (auto refusal = locate(document, ref, located)) {
      result.refusal = std::move(refusal);
      result.effects.clear();
      return result;
    }
    const auto& entry = *located.effect;
    const auto listed = [&](const LensFlareEffectDescription& d) { return d.effect == entry.id; };
    if (std::ranges::any_of(result.effects, listed) ||
        std::ranges::any_of(result.refused, [&](const PropertyTargetRefusal& r) { return r.target == ref.effect; })) {
      result.refusal = invalid("A Lens Flare FX is listed twice");
      result.effects.clear();
      return result;
    }
    if (entry.type != EffectType::lens_flare) {
      result.refused.push_back({ref.effect, {}, "not_applicable"});
      continue;
    }
    LensFlareEffectDescription description{ref, located.definition->id, entry.id, entry.enabled, entry.lens_flare,
                                           matching_lens_flare_look(entry.lens_flare), {}, entry.lens_flare_occluders,
                                           entry.fields.size(), 0, {}, 0, std::nullopt, {}, false, 0, 0};
    // The published frame's lights (LF-4a).
    description.source_kind = std::string(lens_flare_enum_name(entry.lens_flare.source_mode));
    for (const auto& item : editor_.frame.scene().items)
      for (const auto& style : item.style_program)
        for (const auto& value : style.effects) {
          if (value.effect != entry.id || !value.lens_flare_render.data) continue;
          const auto& flare = *value.lens_flare_render.data;
          description.lights = flare.lights.empty() ? (flare.instances.empty() ? 0 : 1) : flare.lights.size();
          if (flare.population != PopulationKind::none)
            description.source_kind = std::string(population_kind_name(flare.population));
          if (flare.spots) describe_spots(description, entry.id, *flare.spots);
        }
    // A Group or Filter Layer carries its FX on its paint scope.
    for (const auto& scope : editor_.frame.scene().paint_scopes)
      for (const auto& style : scope.filters)
        for (const auto& value : style.effects)
          if (value.effect == entry.id && value.lens_flare_render.data && value.lens_flare_render.data->spots)
            describe_spots(description, entry.id, *value.lens_flare_render.data->spots);
    // The definition's element, group and occluder tracks, as FX-relative fields.
    for (const auto relative : {kLensFlareElementPrefix, kLensFlareGroupPrefix, kLensFlareOccluderPrefix}) {
      const auto prefix = effect_animation_property(entry.id, relative);
      for (const auto& track : document.container_animation_tracks())
        if (track.owner == located.definition->id && track.property.starts_with(prefix))
          description.animated.push_back(track.property.substr(prefix.size() - relative.size()));
    }
    result.effects.push_back(std::move(description));
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "One or more FX are not Lens Flares; nothing was described"};
    result.effects.clear();
  }
  return result;
}

EffectEditReceipt AutomationCommands::edit_lens_flare(const AutomationState& expected,
                                                      const LensFlareEditRequest& request) {
  auto& session = editor_.session_;
  EffectEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  const auto no_change = [&] {
    receipt.committed = true;
    return finish();
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  Located located;
  if (auto refusal = locate(document, request.effect, located)) return finish(std::move(refusal));
  const auto& entry = *located.effect;
  if (entry.type != EffectType::lens_flare) return finish(LifecycleRefusal{"wrong_kind", "The FX is not a Lens Flare"});
  for (const auto& owner : document.appearance.style_owners(located.definition->id))
    if (document.effective_lock(owner, LockScope::full_branch)) {
      receipt.refused.push_back({request.effect.style, {}, "locked"});
      return refused();
    }

  const auto& elements = entry.lens_flare.elements;
  const auto count = elements.size();
  const auto kind = request.kind;
  std::size_t at{};
  const bool occluder_kind = kind == LensFlareEditKind::add_occluder || kind == LensFlareEditKind::remove_occluder ||
      kind == LensFlareEditKind::set_occluder;
  const auto& slots = entry.lens_flare_occluders;
  std::optional<Uuid> slot;
  if (kind == LensFlareEditKind::remove_occluder || kind == LensFlareEditKind::set_occluder) {
    const auto found = std::ranges::find_if(slots, [&](const LensFlareOccluder& o) { return o.id.text() == request.occluder; });
    if (found == slots.end())
      return finish(LifecycleRefusal{"unknown_occluder", "The Lens Flare has no occluder slot " + request.occluder});
    slot = found->id;
  }
  std::optional<Uuid> object;
  if (kind == LensFlareEditKind::add_occluder || (kind == LensFlareEditKind::set_occluder && !request.object.empty())) {
    const auto owners = document.appearance.style_owners(located.definition->id);
    if (!is_uuid_v7(request.object) || !valid_lens_flare_occluder_object(document, Uuid{request.object}) ||
        std::ranges::find(owners, Uuid{request.object}) != owners.end())
      return finish(LifecycleRefusal{"invalid_reference", "An occluder is another drawn object of the document "
                                                          "(Fields occlude as Field layers)"});
    object = Uuid{request.object};
  }
  // The named group (ungroup, set_group, and join_group unless it leaves its group).
  const auto& groups = entry.lens_flare.groups;
  std::optional<Uuid> group;
  if (kind == LensFlareEditKind::ungroup || kind == LensFlareEditKind::set_group ||
      (kind == LensFlareEditKind::join_group && !request.group.empty())) {
    const auto found = std::ranges::find_if(groups, [&](const LensFlareGroup& g) { return g.id.text() == request.group; });
    if (found == groups.end())
      return finish(LifecycleRefusal{"unknown_group", "The Lens Flare has no group " + request.group});
    group = found->id;
  }
  const bool group_kind = kind == LensFlareEditKind::group || kind == LensFlareEditKind::ungroup ||
      kind == LensFlareEditKind::set_group;
  const bool preset_kind = kind == LensFlareEditKind::apply_preset || kind == LensFlareEditKind::merge_preset;
  if (!occluder_kind && !group_kind && !preset_kind && kind != LensFlareEditKind::add &&
      kind != LensFlareEditKind::apply_look && kind != LensFlareEditKind::vary) {
    const auto found = std::ranges::find_if(elements, [&](const LensFlareElement& element) {
      return element.id.text() == request.element;
    });
    if (found == elements.end())
      return finish(LifecycleRefusal{"unknown_element", "The Lens Flare has no element " + request.element});
    at = static_cast<std::size_t>(found - elements.begin());
  }
  const auto full = [&] {
    return finish(LifecycleRefusal{"limit_exceeded", "A Lens Flare holds at most 32 elements"});
  };

  if (preset_kind) {
    // The gallery's Apply / Add Its Elements: the same command as the desktop.
    if (!request.preset) return finish(invalid("Name a Lens Flare preset"));
    const auto mode = kind == LensFlareEditKind::merge_preset ? LensFlarePresetMode::merge
        : request.keep ? LensFlarePresetMode::keep : LensFlarePresetMode::replace;
    const EffectSelection target{located.definition->id, entry.id};
    const auto history = session.history_revision;
    const auto result = editor_.effects.apply_lens_flare_preset({target}, *request.preset, mode,
        mode == LensFlarePresetMode::merge ? "Add Lens Flare Preset Elements" : "Apply Lens Flare Preset");
    if (!result.ok)
      return finish(LifecycleRefusal{mode == LensFlarePresetMode::merge ? "limit_exceeded" : "operation_failed",
                                     result.message});
    receipt.committed = true;
    if (const auto* after = session.document.effects.effect_entries(target.definition, target.effect))
      for (const auto& value : *after)
        if (value.id == target.effect)
          for (std::size_t i = mode == LensFlarePresetMode::merge ? count : 0; i < value.lens_flare.elements.size(); ++i)
            receipt.created.push_back(value.lens_flare.elements[i].id);
    receipt.history_recorded = session.history_revision != history;
    if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
    return finish();
  }
  EffectProperties properties;
  std::string label;
  auto list = elements;
  const auto structural = [&] { properties.lens_flare_elements = LensFlareElementsEdit{entry.id, list, std::nullopt}; };
  switch (kind) {
    case LensFlareEditKind::add: {
      if (count >= kLensFlareMaxElements) return full();
      if (request.index && *request.index > count) return finish(range("index is past the end of the element list"));
      auto element = make_lens_flare_element(request.element_kind);
      receipt.created.push_back(element.id);
      list.insert(list.begin() + static_cast<std::ptrdiff_t>(request.index.value_or(count)), std::move(element));
      structural();
      label = "Add Lens Flare Element";
      break;
    }
    case LensFlareEditKind::remove:
      list.erase(list.begin() + static_cast<std::ptrdiff_t>(at));
      structural();
      label = "Remove Lens Flare Element";
      break;
    case LensFlareEditKind::duplicate: {
      if (count >= kLensFlareMaxElements) return full();
      if (request.index && *request.index > count) return finish(range("index is past the end of the element list"));
      auto copy = duplicate_lens_flare_element(elements[at]);
      receipt.created.push_back(copy.id);
      list.insert(list.begin() + static_cast<std::ptrdiff_t>(request.index.value_or(at + 1)), std::move(copy));
      structural();
      label = "Duplicate Lens Flare Element";
      break;
    }
    case LensFlareEditKind::move: {
      if (!request.index) return finish(invalid("An element move names its index"));
      if (*request.index > count - 1) return finish(range("index is past the end of the element list"));
      if (*request.index == at) return no_change();
      auto moved = std::move(list[at]);
      list.erase(list.begin() + static_cast<std::ptrdiff_t>(at));
      list.insert(list.begin() + static_cast<std::ptrdiff_t>(*request.index), std::move(moved));
      structural();
      label = "Move Lens Flare Element";
      break;
    }
    case LensFlareEditKind::rename: {
      if (request.name.empty() || request.name.size() > kLensFlareMaxNameLength)
        return finish(invalid("An element name is 1 to 64 bytes"));
      if (elements[at].name == request.name) return no_change();
      auto& patch = properties.lens_flare_element.emplace();
      patch.source_effect = entry.id;
      patch.element = elements[at].id;
      patch.name = request.name;
      label = "Rename Lens Flare Element";
      break;
    }
    case LensFlareEditKind::set: {
      if ((request.parameters.empty() && !request.ramp && request.curves.empty()) ||
          request.parameters.size() > kLensFlareElementParameters || request.curves.size() > lens_flare_curves().size())
        return finish(LifecycleRefusal{"limit_exceeded", "Give 1 to 48 element fields, a ramp or curves"});
      const auto& element = elements[at];
      auto& patch = properties.lens_flare_element.emplace();
      patch.source_effect = entry.id;
      patch.element = element.id;
      for (auto it = request.parameters.begin(); it != request.parameters.end(); ++it) {
        if (std::any_of(request.parameters.begin(), it, [&](const auto& item) { return item.first == it->first; }))
          return finish(invalid("A field is listed twice"));
        if (auto refusal = write_element_field(element, it->first, it->second, patch, receipt.refused))
          return finish(std::move(refusal));
      }
      if (request.ramp)
        if (auto refusal = write_ramp(element, *request.ramp, patch, receipt.refused)) return finish(std::move(refusal));
      for (const auto& [field, points] : request.curves)
        if (auto refusal = write_curve(element, field, points, patch)) return finish(std::move(refusal));
      if (!receipt.refused.empty()) return refused();
      label = "Set Lens Flare Element";
      break;
    }
    case LensFlareEditKind::apply_look: {
      const auto look = parse_lens_flare_look(request.look);
      if (!look) return finish(LifecycleRefusal{"unknown_look", "Unknown Lens Flare look " + request.look});
      // Values already matching the look stay as they are (the same values with fresh element IDs).
      if (matching_lens_flare_look(entry.lens_flare) == look) return no_change();
      auto values = lens_flare_look(*look);
      properties.lens_flare = values.look;
      // A look has no groups: its elements replace the list and every group goes.
      properties.lens_flare_elements = LensFlareElementsEdit{entry.id, std::move(values.elements),
                                                             std::vector<LensFlareGroup>{}};
      label = "Apply Lens Flare Look";
      break;
    }
    case LensFlareEditKind::vary: {
      // The inspector's Variations: the same elements (and IDs) with a seeded take.
      auto values = vary_lens_flare_look(entry.lens_flare, request.seed);
      properties.lens_flare = values.look;
      properties.lens_flare_elements = LensFlareElementsEdit{entry.id, std::move(values.elements), std::nullopt};
      label = "Lens Flare Variation";
      break;
    }
    case LensFlareEditKind::group: {
      // Group Selected: the elements move together into a new neutral group.
      if (request.elements.empty() || request.elements.size() > kLensFlareMaxElements)
        return finish(invalid("Name 1 to 32 elements to group"));
      if (groups.size() >= kLensFlareMaxGroups)
        return finish(LifecycleRefusal{"limit_exceeded", "A Lens Flare holds at most 16 groups"});
      std::vector<Uuid> members;
      for (const auto& name : request.elements) {
        const auto found = std::ranges::find_if(elements, [&](const LensFlareElement& e) { return e.id.text() == name; });
        if (found == elements.end())
          return finish(LifecycleRefusal{"unknown_element", "The Lens Flare has no element " + name});
        if (std::ranges::find(members, found->id) != members.end()) return finish(invalid("An element is listed twice"));
        members.push_back(found->id);
      }
      if (request.name.size() > kLensFlareMaxNameLength) return finish(invalid("A group name is at most 64 bytes"));
      auto settings = entry.lens_flare;
      const auto created = group_lens_flare_elements(settings, members, request.name.empty() ? "Group" : request.name);
      if (!created) return finish(invalid("The group cannot be made"));
      receipt.created.push_back(*created);
      properties.lens_flare_elements = LensFlareElementsEdit{entry.id, std::move(settings.elements),
                                                             std::move(settings.groups)};
      label = "Group Lens Flare Elements";
      break;
    }
    case LensFlareEditKind::ungroup: {
      auto settings = entry.lens_flare;
      if (!ungroup_lens_flare(settings, *group)) return finish(invalid("The group cannot be removed"));
      properties.lens_flare_elements = LensFlareElementsEdit{entry.id, std::move(settings.elements),
                                                             std::move(settings.groups)};
      label = "Ungroup Lens Flare Elements";
      break;
    }
    case LensFlareEditKind::set_group: {
      if ((request.parameters.empty() && request.name.empty()) || request.parameters.size() > 8)
        return finish(LifecycleRefusal{"limit_exceeded", "Give 1 to 8 group fields or a name"});
      if (request.name.size() > kLensFlareMaxNameLength) return finish(invalid("A group name is at most 64 bytes"));
      auto& patch = properties.lens_flare_group.emplace();
      patch.source_effect = entry.id;
      patch.group = *group;
      if (!request.name.empty()) patch.name = request.name;
      for (auto it = request.parameters.begin(); it != request.parameters.end(); ++it) {
        if (std::any_of(request.parameters.begin(), it, [&](const auto& item) { return item.first == it->first; }))
          return finish(invalid("A field is listed twice"));
        if (auto refusal = write_group_field(it->first, it->second, patch)) return finish(std::move(refusal));
      }
      label = "Set Lens Flare Group";
      break;
    }
    case LensFlareEditKind::join_group: {
      // Into a group: the element moves after the group's last member (drag in);
      // out of it: the element stays where it is (drag out).
      if (list[at].group == group) return no_change();
      auto moved = list[at];
      moved.group = group;
      list.erase(list.begin() + static_cast<std::ptrdiff_t>(at));
      std::size_t place = at;
      if (group) {
        place = list.size();
        for (std::size_t i = list.size(); i-- > 0;)
          if (list[i].group == group) {
            place = i + 1;
            break;
          }
      }
      list.insert(list.begin() + static_cast<std::ptrdiff_t>(place), std::move(moved));
      structural();
      label = group ? "Move Lens Flare Element Into Group" : "Move Lens Flare Element Out of Group";
      break;
    }
    case LensFlareEditKind::add_occluder:
      if (std::ranges::find(slots, object, &LensFlareOccluder::object) != slots.end()) return no_change();
      if (slots.size() >= kLensFlareMaxOccluders)
        return finish(LifecycleRefusal{"limit_exceeded", "A Lens Flare holds at most 16 occluders"});
      properties.lens_flare_occluders = LensFlareOccludersEdit{{*object}, {}, {}};
      label = "Add Lens Flare Occluder";
      break;
    case LensFlareEditKind::remove_occluder:
      properties.lens_flare_occluders = LensFlareOccludersEdit{{}, {}, {*slot}};
      label = "Remove Lens Flare Occluder";
      break;
    case LensFlareEditKind::set_occluder: {
      const auto current = std::ranges::find(slots, *slot, &LensFlareOccluder::id);
      if (current->object == object) return no_change();
      if (object && std::ranges::find(slots, object, &LensFlareOccluder::object) != slots.end())
        return finish(invalid("The object already occludes this Lens Flare"));
      properties.lens_flare_occluder = LensFlareOccluderPatch{*slot, object};
      label = "Set Lens Flare Occluder";
      break;
    }
    case LensFlareEditKind::apply_preset:
    case LensFlareEditKind::merge_preset:
      break;  // handled above
  }

  const auto history = session.history_revision;
  const EffectSelection selection{located.definition->id, entry.id};
  const auto result = editor_.effects.set_effect_properties({selection}, properties, label);
  if (!result.ok) {
    receipt.created.clear();
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  receipt.committed = true;
  // The new slot's ID (the edit creates it).
  if (kind == LensFlareEditKind::add_occluder)
    if (const auto* after = session.document.effects.effect_entries(selection.definition, selection.effect))
      for (const auto& value : *after)
        if (value.id == selection.effect)
          for (const auto& occluder : value.lens_flare_occluders)
            if (occluder.object == object) receipt.created.push_back(occluder.id);
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
