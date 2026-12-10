#include "vecto/core/graph_effects.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/automation_appearance.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <unordered_map>

// API-014: entry structure, entry values, fill material type and parameters, gradient stops and colour
// components through the desktop's AppearanceCommands/ColorCommands over explicit entries
// (docs/slices/API-014-appearance.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal range(std::string message) { return {"out_of_range", std::move(message)}; }
bool finite_in(double value, double low, double high) { return std::isfinite(value) && value >= low && value <= high; }

template <typename T>
std::optional<T> parse_noise_token(std::string_view text) {
  if constexpr (std::is_same_v<T, ScalarNoiseFamily>) return parse_scalar_noise_family(text);
  else if constexpr (std::is_same_v<T, ScalarNoiseCellularOutput>) return parse_scalar_noise_cellular_output(text);
  else if constexpr (std::is_same_v<T, ScalarNoiseCellularMetric>) return parse_scalar_noise_cellular_metric(text);
  else return parse_scalar_noise_mapping(text);
}
// One noise signal field from its protocol value: tokens for enums, Booleans, bounded numbers (integers
// for the integral fields).
template <typename T>
Refusal assign_noise(std::optional<T>& slot, const AppearanceFieldValue& value, double low, double high, const std::string& name) {
  (void)low;
  (void)high;
  if constexpr (std::is_enum_v<T>) {
    const auto* token = std::get_if<std::string>(&value);
    const auto parsed = token ? parse_noise_token<T>(*token) : std::nullopt;
    if (!parsed) return invalid(name + " takes one of its tokens");
    slot = *parsed;
  } else if constexpr (std::is_same_v<T, bool>) {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return invalid(name + " is a Boolean");
    slot = *flag;
  } else {
    const auto* number = std::get_if<double>(&value);
    if (!number) return invalid(name + " is a number");
    if (!finite_in(*number, low, high)) return range(name + " is outside its range");
    if constexpr (std::is_integral_v<T>) {
      if (std::floor(*number) != *number) return invalid(name + " is an integer");
      slot = static_cast<T>(*number);
    } else {
      slot = *number;
    }
  }
  return std::nullopt;
}
Refusal noise_field(ScalarNoiseProperties& noise, std::string_view field, const AppearanceFieldValue& value, const std::string& name) {
#define NOISE_SIGNAL_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (field == #MEMBER) return assign_noise(noise.MEMBER, value, double(LOW), double(HIGH), name);
#include "vecto/core/noise_signal_fields.inc"
#undef NOISE_SIGNAL_FIELD
  if (field == "mapping") return assign_noise(noise.mapping, value, 0, 0, name);
  if (field == "seamless") return assign_noise(noise.seamless, value, 0, 1, name);
  return LifecycleRefusal{"unknown_property", "Not a material field: " + name};
}
// A gradient/mapping material field (not noise).
Refusal material_field(MaterialProperties& p, const std::string& name, const AppearanceFieldValue& value) {
  const auto* token = std::get_if<std::string>(&value);
  const auto* number = std::get_if<double>(&value);
  const auto ramp = [&](std::optional<double>& slot, double low, double high) -> Refusal {
    if (!number) return invalid(name + " is a number");
    if (!finite_in(*number, low, high)) return range(name + " is outside its range");
    slot = *number;
    return std::nullopt;
  };
  if (name == "extend") {
    p.extend = token ? parse_gradient_extend_mode(*token) : std::nullopt;
    return p.extend ? Refusal{} : invalid("extend is pad, repeat or reflect");
  }
  if (name == "interpolation") {
    p.interpolation = token ? parse_blend_color_space(*token) : std::nullopt;
    return p.interpolation ? Refusal{} : invalid("interpolation is oklch, oklab, lab, lch, srgb or linear_srgb");
  }
  if (name == "mapping_space") {
    p.mapping_space = token ? parse_mapping_space(*token) : std::nullopt;
    return p.mapping_space ? Refusal{} : invalid("mapping_space is object_bounds or world");
  }
  if (name == "longest_hue_route") {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return invalid(name + " is a Boolean");
    p.longest_hue_route = *flag;
    return std::nullopt;
  }
  // Data Gradient (API-041): the fluid channel and the values at the ramp's ends, as the fill panel edits them.
  if (name == "data_channel") {
    p.data_channel = token ? parse_data_gradient_channel(*token) : std::nullopt;
    return p.data_channel ? Refusal{} : invalid("data_channel is speed, vorticity, age, depth or foam");
  }
  if (name == "data_low") return ramp(p.data_low, -1000000, 1000000);
  if (name == "data_high") return ramp(p.data_high, -1000000, 1000000);
  if (name == "ramp_offset") return ramp(p.ramp_offset, -1000000, 1000000);
  if (name == "ramp_pivot") return ramp(p.ramp_pivot, -1000000, 1000000);
  if (name == "ramp_scale") return ramp(p.ramp_scale, 0.001, 1000);
  if (name == "mapping_transform") {
    const auto* m = std::get_if<std::vector<double>>(&value);
    if (!m || m->size() != 6) return invalid("mapping_transform is six numbers [a, b, c, d, tx, ty]");
    if (!std::ranges::all_of(*m, [](double v) { return finite_in(v, -1000000, 1000000); }))
      return range("mapping_transform is outside its range");
    p.mapping_transform = AffineTransform{(*m)[0], (*m)[1], (*m)[2], (*m)[3], (*m)[4], (*m)[5]};
    return std::nullopt;
  }
  return LifecycleRefusal{"unknown_property", "Not a material field: " + name};
}
// `set` accepts these values only; Stroke values refuse on fill entries.
Refusal set_refusal(const AppearanceProperties& p) {
  const AppearanceProperties allowed{.enabled = p.enabled, .color = p.color, .stroke_width = p.stroke_width,
      .stroke_alignment = p.stroke_alignment, .stroke_cap = p.stroke_cap, .stroke_fit_endpoints = p.stroke_fit_endpoints,
      .stroke_join = p.stroke_join, .miter_limit = p.miter_limit, .dash_pattern = p.dash_pattern,
      .dash_offset = p.dash_offset, .opacity = p.opacity, .blend_mode = p.blend_mode, .overprint = p.overprint};
  if (!(allowed == p)) return invalid("Only entry values listed by the API can be set");
  if (p == AppearanceProperties{}) return invalid("Give at least one entry value");
  if (p.color && !valid_color(*p.color)) return invalid("color is not a valid color");
  if (p.opacity && !finite_in(*p.opacity, 0, 1)) return range("opacity is between 0 and 1");
  if (p.stroke_width && !finite_in(*p.stroke_width, 0, 1000000)) return range("stroke_width is between 0 and 1000000");
  if (p.miter_limit && !finite_in(*p.miter_limit, 1, 1000000)) return range("miter_limit is between 1 and 1000000");
  if (p.dash_offset && !finite_in(*p.dash_offset, -1000000, 1000000)) return range("dash_offset is outside its range");
  if (p.dash_pattern) {
    if (p.dash_pattern->size() > kAppearanceDashValues) return LifecycleRefusal{"limit_exceeded", "At most 32 dash lengths"};
    if (!std::ranges::all_of(*p.dash_pattern, [](double v) { return finite_in(v, 0, 1000000); }))
      return range("dash lengths are between 0 and 1000000");
  }
  return std::nullopt;
}
bool stroke_values(const AppearanceProperties& p) {
  return p.stroke_width || p.stroke_alignment || p.stroke_cap || p.stroke_join || p.miter_limit ||
         p.stroke_fit_endpoints || p.dash_pattern || p.dash_offset;
}
bool paintable(FillMaterialType type) {
  using enum FillMaterialType;
  return type == solid || type == linear_gradient || type == radial_gradient || type == conic_gradient ||
         type == diamond_gradient || type == sdf_gradient || type == noise || type == data_gradient || type == pattern ||
         type == curvature || type == thickness;
}
// Fill types whose Source picker the Fill settings show (one AppearanceCommands source command each).
bool sourced(FillMaterialType type) {
  using enum FillMaterialType;
  return type == sdf_gradient || type == pattern || type == curvature || type == thickness;
}
}  // namespace

AppearanceEditReceipt AutomationCommands::edit_appearance(const AutomationState& expected, const AppearanceEditRequest& request) {
  auto& session = editor_.session_;
  AppearanceEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  // An editable, unlocked owner; refusals are recorded once per target name.
  std::unordered_map<std::string, std::optional<Uuid>> owners;
  // A target name is an object, or "<object>:<Rasterize node>" for that node's fills
  // (procedural-materials.md 4.1).
  const auto object_name = [](const std::string& name) { return name.substr(0, name.find(':')); };
  const auto owner = [&](const std::string& target_name) -> std::optional<Uuid> {
    const auto name = object_name(target_name);
    if (const auto known = owners.find(name); known != owners.end()) return known->second;
    std::optional<Uuid> id;
    const auto found = nodes.find(name);
    if (found == nodes.end()) receipt.refused.push_back({name, {}, "not_found"});
    else if (!appearance_editable(document, found->second)) receipt.refused.push_back({name, {}, "not_applicable"});
    else if (document.effective_lock(found->second, LockScope::full_branch)) receipt.refused.push_back({name, {}, "locked"});
    else id = found->second;
    owners.emplace(name, id);
    return id;
  };
  // The list a target name edits; nullopt when it names a node that is not a Rasterize node.
  const auto target_of = [&](const std::string& name, const Uuid& id) -> std::optional<AppearanceTarget> {
    const auto colon = name.find(':');
    if (colon == std::string::npos) return AppearanceTarget{AppearanceOwnerKind::base, id};
    // A node inside a Node Group is "<placement>/<node>"; its fills belong to the definition.
    return graph_appearance_target(document, id, name.substr(colon + 1));
  };
  const auto entries_of = [&](const AppearanceTarget& target) {
    static const std::vector<AppearanceEntry> none;
    const auto* entries = document.appearance.appearance_entries(target);
    return entries ? entries : &none;
  };
  const auto entry_index = [&](const AppearanceTarget& target, const std::string& entry) -> std::optional<std::size_t> {
    const auto* entries = entries_of(target);
    const auto found = std::ranges::find_if(*entries, [&](const AppearanceEntry& e) { return e.id.text() == entry; });
    if (found == entries->end()) return std::nullopt;
    return static_cast<std::size_t>(found - entries->begin());
  };
  const auto unknown_entry = [&](const std::string& entry) {
    return finish(LifecycleRefusal{"unknown_entry", "The target has no appearance entry " + entry});
  };
  const auto selection = session.selection;
  const auto history = session.history_revision;
  const auto kind = request.kind;
  ActionResult result{true, {}};
  std::optional<AppearanceTarget> structure;  // add/duplicate: the owner whose new entry is reported
  std::vector<Uuid> before_ids;

  if (kind == AppearanceEditKind::add || kind == AppearanceEditKind::duplicate || kind == AppearanceEditKind::remove ||
      kind == AppearanceEditKind::move) {
    const auto id = owner(request.target);
    if (!id) return refused();
    const auto resolved = target_of(request.target, *id);
    if (!resolved) return finish(LifecycleRefusal{"not_found", "No Rasterize node " + request.target});
    const auto target = *resolved;
    const auto count = entries_of(target)->size();
    std::optional<std::size_t> at;
    if (kind != AppearanceEditKind::add) {
      at = entry_index(target, request.entry);
      if (!at) return unknown_entry(request.entry);
    }
    if (request.index && *request.index > (kind == AppearanceEditKind::move ? count - 1 : count))
      return finish(range("index is past the end of the entry stack"));
    for (const auto& entry : *entries_of(target)) before_ids.push_back(entry.id);
    const auto entry = at ? (*entries_of(target))[*at].id : Uuid{};
    const auto index = request.index.value_or(static_cast<std::size_t>(-1));
    switch (kind) {
      case AppearanceEditKind::add:
        result = editor_.appearance.add_appearance_entry(target, request.entry_kind, index, request.part);
        break;
      case AppearanceEditKind::duplicate:
        result = editor_.appearance.duplicate_appearance_entry(target, entry, index);
        break;
      case AppearanceEditKind::remove: result = editor_.appearance.delete_appearance_entry(target, entry); break;
      default:
        if (!request.index) return finish(invalid("A move names its index"));
        if (*request.index == *at) { receipt.committed = true; return finish(); }  // nothing to change
        result = editor_.appearance.move_appearance_entry(target, entry, *request.index);
        break;
    }
    if (kind == AppearanceEditKind::add || kind == AppearanceEditKind::duplicate) structure = target;
  } else {
    if (request.entries.empty() || request.entries.size() > kAppearanceEntries)
      return finish(LifecycleRefusal{"limit_exceeded", "Name 1 to 32 entries"});
    std::vector<AppearanceEntrySelection> selected;
    std::vector<AnimationPropertyAddress> colors;
    std::vector<FillMaterialType> types;  // parallel to `selected`
    for (const auto& ref : request.entries) {
      const auto id = owner(ref.target);
      if (!id) continue;
      if (owners.size() > kAppearanceTargets) return finish(LifecycleRefusal{"limit_exceeded", "At most 16 targets"});
      const auto resolved = target_of(ref.target, *id);
      if (!resolved) return finish(LifecycleRefusal{"not_found", "No Rasterize node " + ref.target});
      const auto at = entry_index(*resolved, ref.entry);
      if (!at) return unknown_entry(ref.entry);
      const auto& entry = (*entries_of(*resolved))[*at];
      const AppearanceEntrySelection item{*resolved, entry.id};
      if (std::ranges::find(selected, item) != selected.end() && ref.stop.empty() && kind != AppearanceEditKind::component)
        return finish(invalid("An entry is listed twice"));
      selected.push_back(item);
      types.push_back(entry.material.type);
      const bool fill = entry.kind == AppearanceEntryKind::fill;
      const auto type = entry.material.type;
      if (!ref.stop.empty() && kind != AppearanceEditKind::component) return finish(invalid("Only component edits name a stop"));
      bool applicable = true;
      if (kind == AppearanceEditKind::set) applicable = fill ? !stroke_values(request.properties) : true;
      else if (kind == AppearanceEditKind::paint || kind == AppearanceEditKind::material) applicable = fill;
      else if (kind == AppearanceEditKind::source) applicable = fill && sourced(type);
      else if (kind == AppearanceEditKind::gradient)
        applicable = fill && type != FillMaterialType::solid && type != FillMaterialType::unknown;
      if (!applicable) { receipt.refused.push_back({ref.target, ref.entry, "not_applicable"}); continue; }
      if (kind == AppearanceEditKind::component) {
        auto property = appearance_color_animation_property(entry.id);
        if (!ref.stop.empty()) {
          const auto stop = std::ranges::find_if(entry.material.stops, [&](const GradientStop& s) { return s.id.text() == ref.stop; });
          if (!fill || stop == entry.material.stops.end())
            return finish(LifecycleRefusal{"unknown_stop", "The entry has no gradient stop " + ref.stop});
          property = gradient_stop_animation_property(entry.id, stop->id, "color", false);
        }
        AnimationPropertyAddress address{*id, std::move(property)};
        if (std::ranges::find(colors, address) != colors.end()) return finish(invalid("A colour is listed twice"));
        colors.push_back(std::move(address));
      }
    }
    if (!receipt.refused.empty()) return refused();
    switch (kind) {
      case AppearanceEditKind::set: {
        if (auto refusal = set_refusal(request.properties)) return finish(std::move(refusal));
        result = editor_.appearance.set_appearance_properties(selected, request.properties);
        break;
      }
      case AppearanceEditKind::paint:
        if (!paintable(request.type)) return finish(invalid("type is solid, a linear/radial/conic/diamond/SDF gradient, noise or data_gradient"));
        result = editor_.appearance.set_fill_material_type(selected, request.type);
        break;
      case AppearanceEditKind::material: {
        if (request.fields.empty() || request.fields.size() > kAppearanceMaterialEdits)
          return finish(LifecycleRefusal{"limit_exceeded", "Give 1 to 48 material fields"});
        MaterialProperties properties;
        ScalarNoiseProperties noise;
        std::size_t noise_fields{};
        for (const auto& [name, value] : request.fields) {
          if (std::ranges::count(request.fields, name, &AppearanceField::first) > 1) return finish(invalid("A field is listed twice: " + name));
          const bool is_noise = name.starts_with("noise.");
          noise_fields += is_noise ? 1 : 0;
          auto refusal = is_noise ? noise_field(noise, std::string_view(name).substr(6), value, name) : material_field(properties, name, value);
          if (refusal) return finish(std::move(refusal));
        }
        if (noise_fields && noise_fields != request.fields.size())
          return finish(invalid("Noise fields are edited in their own call"));
        if (noise_fields) {
          for (std::size_t i = 0; i < selected.size(); ++i)
            if (types[i] != FillMaterialType::noise)
              receipt.refused.push_back({request.entries[i].target, request.entries[i].entry, "not_applicable"});
          if (!receipt.refused.empty()) return refused();
          properties.noise_settings = noise;
        }
        if (properties.data_channel || properties.data_low || properties.data_high) {  // the Data fill rows only
          for (std::size_t i = 0; i < selected.size(); ++i)
            if (types[i] != FillMaterialType::data_gradient)
              receipt.refused.push_back({request.entries[i].target, request.entries[i].entry, "not_applicable"});
          if (!receipt.refused.empty()) return refused();
        }
        result = editor_.appearance.set_material_properties(selected, properties);
        break;
      }
      case AppearanceEditKind::gradient: {
        if (request.stops.size() < 2 || request.stops.size() > kAppearanceStops)
          return finish(LifecycleRefusal{"limit_exceeded", "Give 2 to 256 gradient stops"});
        std::vector<GradientStop> stops;
        for (const auto& stop : request.stops) {
          if (!finite_in(stop.offset, 0, 1)) return finish(range("Stop offsets are between 0 and 1"));
          if (!stops.empty() && stop.offset < stops.back().offset) return finish(invalid("Stop offsets are nondecreasing"));
          if (!valid_color(stop.color)) return finish(invalid("A stop color is not a valid color"));
          if (!valid_gradient_stop_shape(stop)) return finish(range("A stop midpoint is between 0.05 and 0.95"));
          stops.push_back(stop);
          stops.back().id = {};
        }
        result = editor_.appearance.set_gradient_value(selected, stops);
        break;
      }
      case AppearanceEditKind::component:
        if (!valid_color_component_value(request.component, request.value))
          return finish(range("alpha is 0-1, chroma at least 0, and every component finite"));
        result = editor_.colors.edit_color_component(colors, request.component, request.value);
        break;
      case AppearanceEditKind::source: {
        using enum FillMaterialType;
        const auto type = types.front();
        if (std::ranges::any_of(types, [&](FillMaterialType t) { return t != type; }))
          return finish(invalid("A source edit names fills of one type"));
        std::optional<Uuid> source;
        if (!request.source.empty()) {
          const auto found = nodes.find(request.source);
          if (found == nodes.end()) return finish(LifecycleRefusal{"not_found", "No object " + request.source});
          source = found->second;
          const auto* group = document.find_group(*source);
          // The commands' own rules: a Pattern object, else a geometry-producing source (valid_sdf_reference).
          if (type == pattern ? !(group && group->pattern) : !valid_sdf_reference(document, request.source))
            return finish(LifecycleRefusal{"wrong_kind", type == pattern ? "A Pattern fill reads a Pattern object"
                                                                          : "The source must produce geometry"});
        }
        if (type == pattern) {
          // The Pattern command refuses an edit that changes nothing; report it as unchanged instead.
          const bool same = std::ranges::all_of(selected, [&](const AppearanceEntrySelection& item) {
            const auto& list = *entries_of(item.target);
            const auto at = std::ranges::find(list, item.entry, &AppearanceEntry::id);
            return at != list.end() && at->material.pattern_source == source;
          });
          if (same) { receipt.committed = true; return finish(); }
          result = editor_.appearance.set_pattern_source(selected, source);
        } else if (type == sdf_gradient) result = editor_.appearance.set_sdf_source(selected, source);
        else if (type == curvature) result = editor_.appearance.set_curvature_source(selected, source);
        else result = editor_.appearance.set_thickness_source(selected, source);
        break;
      }
      default: return finish(invalid("Unknown appearance edit"));
    }
  }

  if (!result.ok) {
    session.selection = selection;
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  if (structure)
    for (const auto& entry : *entries_of(*structure))
      if (std::ranges::find(before_ids, entry.id) == before_ids.end()) receipt.created.push_back(entry.id);
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
