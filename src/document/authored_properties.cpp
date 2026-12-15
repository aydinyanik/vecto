#include "vecto/core/authored_property.hpp"
#include "vecto/core/base_paint.hpp"

#include "authored_records.hpp"
#include "audio_fx_properties.hpp"
#include "artboard_audio_properties.hpp"
#include "node_graph_parameter_properties.hpp"
#include "animation_clip_authored_properties.hpp"
#include "animation_layer_authored_properties.hpp"
#include "area_light_authored_properties.hpp"
#include "spectral_refraction_authored_properties.hpp"
#include "lens_flare_authored_properties.hpp"
#include "layer_3d_authored_properties.hpp"
#include "particles_3d_authored_properties.hpp"
#include "mask_object_authored_properties.hpp"
#include "null_display_authored_properties.hpp"
#include "dimension_authored_properties.hpp"
#include "fracture_authored_properties.hpp"
#include "instance_override_properties.hpp"
#include "custom_property_authored_properties.hpp"
#include "paint_index_authored_properties.hpp"
#include "object_constraint_authored_properties.hpp"
#include "surface_material_properties.hpp"
#include "tracking_authored_properties.hpp"
#include "layer_3d_document.hpp"
#include "plane_authored_properties.hpp"
#include "gltf_authored_properties.hpp"
#include "gaussian_splat_authored_properties.hpp"
#include "automata_authored_properties.hpp"
#include "solid_authored_properties.hpp"
#include "parametric_3d_authored_properties.hpp"
#include "primitive_property_kinds.hpp"

#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/blend_alignment_animation.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/blend_spacing_animation.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/character_draw_order.hpp"  // GAME-035
#include "vecto/core/circle_packing_intent.hpp"
#include "vecto/core/clip_intent.hpp"
#include "vecto/core/color_component_animation.hpp"
#include "vecto/core/cloner_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/filter_layer_animation.hpp"
#include "vecto/core/fractal_curve.hpp"
#include "vecto/core/growth_intent.hpp"
#include "vecto/core/halftone_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/pattern_grid.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/point_loom.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/qr_code.hpp"
#include "barcode_authored_properties.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/sampler_animation.hpp"
#include "vecto/core/sound_effector.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/stroke_animation.hpp"
#include "vecto/core/stroke_dash_animation.hpp"
#include "vecto/core/stroke_width_animation.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/trim_intent.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_force.hpp"

#include <algorithm>
#include <initializer_list>
#include <array>
#include <charconv>
#include <deque>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

// A descriptor whose write maintains sampling state, with the plain assignment
// decoding stores (AuthoredProperty::store).
constexpr AuthoredProperty with_store(AuthoredProperty property, AuthoredProperty::Write store) {
  property.store = store;
  return property;
}
// A descriptor over state that serialized records hold elsewhere (AuthoredProperty::alias).
constexpr AuthoredProperty as_alias(AuthoredProperty property) {
  property.alias = true;
  return property;
}

#include "bone_authored_properties.inc"
#include "cloner_authored_properties.inc"
#include "color_authored_properties.inc"
#include "component_authored_properties.inc"
#include "constraint_authored_properties.inc"
#include "deformer_authored_properties.inc"
#include "effect_authored_properties.inc"
#include "effector_authored_properties.inc"
#include "field_layer_authored_properties.inc"
#include "generate_authored_properties.inc"
#include "group_authored_properties.inc"
#include "layout_authored_properties.inc"
#include "material_authored_properties.inc"
#include "media_authored_properties.inc"
#include "mode_authored_properties.inc"
#include "modifier_input_authored_properties.inc"
#include "node_authored_properties.inc"
#include "noise_authored_properties.inc"
#include "particle_authored_properties.inc"
#include "path_point_authored_properties.inc"
#include "physics_authored_properties.inc"
#include "physics_force_authored_properties.inc"
#include "primitive_authored_properties.inc"
#include "procedural_authored_properties.inc"
#include "reference_authored_properties.inc"
#include "spatial_authored_properties.inc"
#include "stroke_authored_properties.inc"
#include "text_authored_properties.inc"
#include "transform_authored_properties.inc"

struct PropertyIndex final {
  std::unordered_map<std::string_view, const AuthoredProperty*> exact;
  // Patterns whose wildcards are whole '*' or '#' segments, by id; an address finds
  // its candidate through its shape (address_shape).
  std::unordered_map<std::string_view, const AuthoredProperty*> shapes;
  // Other patterns, such as a trailing '$' or a range id '@', tried in order after the shapes.
  std::vector<const AuthoredProperty*> patterns;
};

// Whether every wildcard of a pattern is a whole '*' or '#' segment.
bool segment_pattern(std::string_view id) noexcept {
  for (std::size_t start = 0;;) {
    const auto end = std::min(id.find('.', start), id.size());
    const auto segment = id.substr(start, end - start);
    if (segment.find_first_of("*#$%@") != std::string_view::npos && segment != "*" && segment != "#") return false;
    if (end == id.size()) return true;
    start = end + 1;
  }
}
// The address with UUIDv7 segments as '*' and, when `indices`, decimal segments as '#'.
std::string address_shape(std::string_view address, bool indices) {
  std::string shape;
  shape.reserve(address.size());
  for (std::size_t start = 0;;) {
    const auto end = std::min(address.find('.', start), address.size());
    const auto segment = address.substr(start, end - start);
    if (segment.size() == 36 && is_uuid_v7(segment)) shape += '*';
    else if (indices && !segment.empty() && std::ranges::all_of(segment, [](char c) { return c >= '0' && c <= '9'; }))
      shape += '#';
    else shape += segment;
    if (end == address.size()) return shape;
    shape += '.';
    start = end + 1;
  }
}

// Unranged text typography, built once from the registry; the text record holds it.
std::span<const AuthoredProperty> text_table_properties() {
  static const std::vector<AuthoredProperty> properties = [] {
    std::vector<AuthoredProperty> result;
    for (const auto& spec : text_typography_properties()) result.push_back(text_property_of(spec));
    result.push_back(text_content_property());
    return result;
  }();
  return properties;
}

// Families whose channels come from runtime spec tables, built once.
template <auto Append>
std::span<const AuthoredProperty> appended_properties() {
  static const std::vector<AuthoredProperty> properties = [] {
    std::vector<AuthoredProperty> result;
    Append(result);
    return result;
  }();
  return properties;
}
void append_ranged_text_properties(std::vector<AuthoredProperty>& result) {
  for (const auto& spec : text_typography_properties()) result.push_back(ranged_text_property_of(spec));
}

// Every descriptor family.
std::vector<std::span<const AuthoredProperty>> property_families() {
  return {std::span<const AuthoredProperty>{kBoneNumberProperties},
          std::span<const AuthoredProperty>{kLivePaintFillProperties},
          std::span<const AuthoredProperty>{kBoneBooleanProperties},
          std::span<const AuthoredProperty>{kClonerProperties},
          std::span<const AuthoredProperty>{kColorTargetProperties},
          std::span<const AuthoredProperty>{kComponentProperties},
          std::span<const AuthoredProperty>{kSelectionOutputProperties},
          std::span<const AuthoredProperty>{kRopeProperties},
          std::span<const AuthoredProperty>{kConstraintProperties},
          std::span<const AuthoredProperty>{kDeformerProperties},
          std::span<const AuthoredProperty>{kEffectFieldProperties},
          std::span<const AuthoredProperty>{kEffectNoiseProperties},
          std::span<const AuthoredProperty>{kEffectChannelProperties},
          std::span<const AuthoredProperty>{kEffectorProperties},
          std::span<const AuthoredProperty>{kFieldLayerProperties},
          std::span<const AuthoredProperty>{kFieldLayerPointProperties},
          std::span<const AuthoredProperty>{kGenerateProperties},
          std::span<const AuthoredProperty>{kGroupProperties},
          std::span<const AuthoredProperty>{kLayoutProperties},
          std::span<const AuthoredProperty>{kMaterialFieldProperties},
          std::span<const AuthoredProperty>{kMaterialNoiseProperties},
          std::span<const AuthoredProperty>{kMaterialPointProperties},
          std::span<const AuthoredProperty>{kMediaProperties},
          std::span<const AuthoredProperty>{kModeProperties},
          std::span<const AuthoredProperty>{kGeometryOutputProperties},
          std::span<const AuthoredProperty>{kModifierInputProperties},
          std::span<const AuthoredProperty>{kInputRowProperties},
          std::span<const AuthoredProperty>{kNodeProperties},
          std::span<const AuthoredProperty>{kNodeNoiseMembers},
          std::span<const AuthoredProperty>{kNodeNoiseAliasProperties},
          std::span<const AuthoredProperty>{kForceNoiseProperties},
          std::span<const AuthoredProperty>{kParticleBodyProperties},
          std::span<const AuthoredProperty>{kParticleComponentProperties},
          std::span<const AuthoredProperty>{kPathPointProperties},
          std::span<const AuthoredProperty>{kPhysicsProperties},
          fracture_authored_properties(),
          std::span<const AuthoredProperty>{kForceNumberProperties},
          std::span<const AuthoredProperty>{kForceSettingProperties},
          std::span<const AuthoredProperty>{kPrimitiveProperties},
          std::span<const AuthoredProperty>{kPrimitiveGridSpacingProperties},
          primitive_table_properties(),
          std::span<const AuthoredProperty>{kProceduralProperties},
          solid_authored_properties(),
          parametric_3d_authored_properties(),
          plane_authored_properties(),
          gltf_authored_properties(),
          splat_authored_properties(),
          automata_authored_properties(),
          area_light_authored_properties(),
          animation_layer_authored_properties(),
          animation_clip_authored_properties(),
          spectral_refraction_authored_properties(),
          lens_flare_authored_properties(),
          layer_3d_authored_properties(),
          particles_3d_authored_properties(),
          object_constraint_authored_properties(),
          surface_material_properties(),
          audio_fx_properties(),
          artboard_audio_properties(),
          tracking_authored_properties(),
          mask_object_authored_properties(),
          null_display_authored_properties(),
          dimension_authored_properties(),
          instance_override_authored_properties(),
          custom_property_authored_properties(),
          paint_index_authored_properties(),
          std::span<const AuthoredProperty>{kReferenceProperties},
          std::span<const AuthoredProperty>{kSpatialProperties},
          std::span<const AuthoredProperty>{kStrokeProperties},
          std::span<const AuthoredProperty>{kTransformProperties},
          std::span<const AuthoredProperty>{kTransformPrefixProperties},
          node_graph_parameter_properties(),
          text_table_properties(),
          appended_properties<append_ranged_text_properties>(),
          appended_properties<append_effect_profile_properties>(),
          appended_properties<append_node_profile_properties>(),
          appended_properties<append_sound_properties>(),
          appended_properties<append_text_output_properties>(),
          appended_properties<append_stroke_brush_properties>()};
}

PropertyIndex build_property_index() {
  PropertyIndex index;
  for (const auto family : property_families())
    for (const auto& property : family) {
      if (property.id.find_first_of("*#$%@") == std::string_view::npos) index.exact.emplace(property.id, &property);
      else if (segment_pattern(property.id)) index.shapes.emplace(property.id, &property);
      else index.patterns.push_back(&property);
    }
  return index;
}

// Each '*' in the pattern matches one UUIDv7 text, '#' one decimal index, '%' one
// clone path, '@' one text range id and a final '$' the rest of the address. Ids,
// paths and range ids are interned only after the whole address matched.
PropertyBinding match_pattern(const AuthoredProperty& property, std::string_view address) {
  std::array<std::string_view, std::tuple_size_v<decltype(PropertyBinding::ids)>> texts;
  std::size_t count = 0;
  std::optional<std::uint32_t> index;
  for (std::string_view pattern = property.id;;) {
    const auto wildcard = pattern.find_first_of("*#$%@");
    const auto literal = pattern.substr(0, wildcard);
    if (!address.starts_with(literal)) return {};
    address.remove_prefix(literal.size());
    if (wildcard == std::string_view::npos) {
      if (!address.empty()) return {};
      break;
    }
    if (pattern[wildcard] == '$') {
      const auto name = property.name_index ? property.name_index(address) : std::nullopt;
      if (index || !name) return {};
      index = *name;
      break;
    }
    if (pattern[wildcard] == '#') {
      std::uint32_t value{};
      const auto parsed = std::from_chars(address.data(), address.data() + address.size(), value);
      const auto digits = static_cast<std::size_t>(parsed.ptr - address.data());
      if (index || parsed.ec != std::errc{} || (digits > 1 && address.front() == '0')) return {};
      index = value;
      address.remove_prefix(digits);
    } else if (pattern[wildcard] == '%' || pattern[wildcard] == '@') {
      const auto segment = address.substr(0, address.find('.'));
      if (count == texts.size() || (pattern[wildcard] == '%' && !valid_clone_bake_path(segment))) return {};
      texts[count++] = segment;
      address.remove_prefix(segment.size());
    } else {
      if (count == texts.size() || address.size() < 36 || !is_uuid_v7(address.substr(0, 36))) return {};
      texts[count++] = address.substr(0, 36);
      address.remove_prefix(36);
    }
    pattern.remove_prefix(wildcard + 1);
  }
  PropertyBinding binding{&property};
  for (std::size_t i = 0; i < count; ++i) binding.ids[i] = Uuid{texts[i]};
  binding.index = index.value_or(0);
  return binding;
}

}  // namespace

namespace {

struct RecordTable final {
  std::vector<AuthoredRecordField> fields;
  std::unordered_map<std::string_view, std::size_t> keys;
};
// Owner stores whose record holds their addresses, not the owner's node record.
constexpr std::string_view kOwnerStorePrefixes[]{"fluid.", "solid.", "plane.", "area_light.", "layer_3d."};
// The descriptors of `families` that start with `prefix`, the record's id segments,
// and have no wildcard after it; aliases and `hand_written` addresses (or address
// prefixes, ending in '.') are skipped, and node records (no prefix) skip
// owner-store addresses. An address listed by two families keeps its first
// descriptor. A prefix that is a whole address gives the record one field with an
// empty key, written as a bare value.
RecordTable record_table(std::string_view prefix,
                         std::initializer_list<std::span<const AuthoredProperty>> families,
                         std::initializer_list<std::string_view> hand_written = {}) {
  RecordTable table;
  std::unordered_map<std::string_view, bool> seen;
  for (const auto family : families)
    for (const auto& property : family) {
      if (property.alias || !property.id.starts_with(prefix) ||
          std::ranges::any_of(hand_written, [&](std::string_view skipped) {
            return skipped.ends_with('.') ? property.id.starts_with(skipped) : property.id == skipped;
          })) continue;
      if (prefix.empty() && std::ranges::any_of(kOwnerStorePrefixes, [&](std::string_view store) {
            return property.id.starts_with(store);
          })) continue;
      const auto key = property.id.substr(prefix.size());
      if (key.find_first_of("*#$%@") == std::string_view::npos && seen.emplace(key, true).second)
        table.fields.push_back({key, &property});
    }
  std::ranges::stable_sort(table.fields, {}, [](const AuthoredRecordField& field) { return field.property->pass; });
  for (std::size_t index = 0; index < table.fields.size(); ++index) table.keys.emplace(table.fields[index].key, index);
  return table;
}
// The families every node record holds.
#define OBJECT_FAMILIES kTransformProperties, kSpatialProperties, kNodeProperties, kSelectionOutputProperties, \
    kGeometryOutputProperties
const RecordTable& record_table(AuthoredRecord record) noexcept {
  static const std::array<RecordTable, static_cast<std::size_t>(AuthoredRecord::profile_point)> tables{
      record_table("", {OBJECT_FAMILIES}),
      // Every Generate kind stores its frame size (the modifier mapping bounds);
      // only Grid Split animates it.
      record_table("", {OBJECT_FAMILIES, kGenerateProperties, kParticleBodyProperties, kProceduralProperties,
                        kReferenceProperties, kClonerProperties, kComponentProperties, kModeProperties,
                        kParticleComponentProperties, kColorTargetProperties, kModifierInputProperties,
                        automata_authored_properties()},
                   {kGridWidth, kGridHeight}),
      record_table("", {OBJECT_FAMILIES, kMediaProperties, gltf_authored_properties(), splat_authored_properties()}),
      record_table("transform.prefix.*.", {kTransformPrefixProperties}),
      record_table("", {OBJECT_FAMILIES, kPrimitiveProperties, primitive_table_properties(),
                        parametric_3d_authored_properties()}),
      record_table("particle.burst.*.", {kParticleComponentProperties}),
      record_table("particle.prototype.*.", {kParticleComponentProperties}),
      record_table("", {OBJECT_FAMILIES, kClonerProperties, kReferenceProperties, kProceduralProperties,
                        kColorTargetProperties}),
      record_table("fluid.", {kProceduralProperties, kReferenceProperties}),
      // Every deformer kind stores its frame size (the modifier mapping bounds).
      record_table("", {OBJECT_FAMILIES, kDeformerProperties, kProceduralProperties, kReferenceProperties,
                        kModeProperties, kModifierInputProperties},
                   {kBendWidth, kBendHeight}),
      record_table("", {OBJECT_FAMILIES, kGroupProperties, kBoneNumberProperties, kBoneBooleanProperties,
                         kLivePaintFillProperties, dimension_authored_properties(), particles_3d_authored_properties()}),
      record_table("", {OBJECT_FAMILIES, kReferenceProperties}),
      record_table("", {OBJECT_FAMILIES, kModeProperties}),
      record_table("", {OBJECT_FAMILIES, kProceduralProperties, kReferenceProperties, kEffectorProperties,
                        appended_properties<append_sound_properties>()}),
      record_table("", {OBJECT_FAMILIES, kProceduralProperties, kReferenceProperties, kComponentProperties,
                        kModeProperties, appended_properties<append_sound_properties>(), automata_authored_properties()},
                   {kFieldKind}),
      record_table("", {OBJECT_FAMILIES, kForceNumberProperties, kForceSettingProperties}),
      record_table("physics.force.target.*.", {kForceSettingProperties}),
      record_table("", {OBJECT_FAMILIES, kPhysicsProperties, kConstraintProperties}),
      record_table("", {kPhysicsProperties, fracture_authored_properties()}, {"physics.gravity_scale"}),
      record_table("physics.world.", {kPhysicsProperties}),
      record_table("physics.clone.%.", {kPhysicsProperties}),
      record_table("", {kRopeProperties}),
      record_table("scalar_noise.", {kNodeNoiseMembers}),
      record_table("physics.force.noise.", {kForceNoiseProperties}),
      record_table("", {OBJECT_FAMILIES, text_table_properties(), kComponentProperties, kModeProperties}),
      record_table("layout.", {kLayoutProperties}),
      record_table("layout.variant.*.", {kLayoutProperties}),
      record_table("layout.column.#.", {kLayoutProperties}),
      record_table("layout.row.#.", {kLayoutProperties}),
      record_table("layout.variant.*.override.column.#.", {kLayoutProperties}),
      record_table("layout.variant.*.override.row.#.", {kLayoutProperties}),
      record_table("layout_item.", {kLayoutProperties}),
      record_table("path.point.*.", {kPathPointProperties}),
      // Every entry kind stores a Fill material and noise; only Fills animate them.
      record_table("appearance.entry.*.", {kColorTargetProperties, kStrokeProperties, kMaterialFieldProperties},
                   {"appearance.entry.*.material."}),
      record_table("appearance.entry.*.dash.*.", {kStrokeProperties}),
      record_table("appearance.entry.*.width.point.*.", {kStrokeProperties}),
      record_table("appearance.entry.*.stop.*.", {kMaterialPointProperties}),
      record_table("appearance.entry.*.path_stop.*.", {kMaterialPointProperties}),
      record_table("appearance.entry.*.freeform.*.", {kMaterialPointProperties}),
      // Every effect stores a shadow offset (radiance effects read it as their light
      // center offset, inner glows for their bounds); only shadows animate it.
      record_table("effect.*.", {kEffectFieldProperties, kEffectNoiseProperties, kEffectChannelProperties,
                                 kReferenceProperties, spectral_refraction_authored_properties()},
                   {"effect.*.shadow_x", "effect.*.shadow_y"}),
      record_table("effect.*.ramp.stop.*.", {kEffectChannelProperties}),
      record_table("effect.*.spectral_refraction.light.*.", {spectral_refraction_authored_properties()}),
      record_table("effect.*.neighborhood.weights.#", {kEffectChannelProperties}),
      record_table("effect.*.neighborhood.enabled.#", {kEffectChannelProperties}),
      record_table("swatch.", {kColorTargetProperties}),
      record_table("swatch.stop.*.", {kComponentProperties}),
      record_table("field.layer.*.", {kFieldLayerProperties}),
      record_table("effect.*.field.layer.*.", {kFieldLayerProperties}),
      record_table("surface_material_tag.*.field.layer.*.", {kFieldLayerProperties}),
      record_table("graph_node.*.field.layer.*.", {kFieldLayerProperties}),
      record_table("effector.sound.beat.*.", {kEffectorProperties}),
      record_table("", {appended_properties<append_text_output_properties>()}),
      record_table("effector.assignment.*.", {kEffectorProperties}),
      record_table("grid_warp.point.*.", {kDeformerProperties}),
      // A node's kind is its structure; group value and Geometry Property nodes also
      // store an integer, which only Integer nodes animate.
      record_table("graph.*.*.", {node_graph_parameter_properties()},
                   {"graph.*.*.mode", "graph.*.*.integer", "graph.*.*.noise."}),
      record_table("graph.*.*.noise.", {node_graph_parameter_properties()}),
      record_table("graph.*.*.input.#", {node_graph_parameter_properties()}),
      record_table("graph.*.*.vector.#.", {node_graph_parameter_properties()}),
      record_table("graph.*.*.boolean.#", {node_graph_parameter_properties()}),
      record_table("graph.*.*.string.#", {node_graph_parameter_properties()}),
      record_table("graph.*.*.$", {node_graph_parameter_properties()}),
      record_table("graph.*.*.socket.*", {node_graph_parameter_properties()},
                   {"graph.*.*.socket.*.x", "graph.*.*.socket.*.y", "graph.*.*.socket.*.z"}),
      record_table("graph.*.*.socket.*.x", {node_graph_parameter_properties()}),
      record_table("graph.*.*.socket.*.y", {node_graph_parameter_properties()}),
      record_table("graph.*.*.socket.*.z", {node_graph_parameter_properties()}),
      record_table("solid.", {solid_authored_properties()}),
      record_table("plane.", {plane_authored_properties()}),
      record_table("area_light.", {area_light_authored_properties()}),
      record_table("layer_3d.", {layer_3d_authored_properties()}),
      record_table("constraint_tag.*.", {object_constraint_authored_properties()}),
      record_table("constraint_tag.*.target.*.", {object_constraint_authored_properties()}),
      record_table("", {OBJECT_FAMILIES, mask_object_authored_properties()}),
      record_table("rig_binding.bone.*.", {kDeformerProperties}),
      record_table("null.", {null_display_authored_properties()}),
      record_table("live_paint.fill.*.", {kLivePaintFillProperties}),
      record_table("paint.index.*.", {paint_index_authored_properties()}),
      record_table("input.row.*.", {kInputRowProperties}),
      record_table("effect.*.lens_flare.element.*.", {lens_flare_authored_properties()}),
      record_table("effect.*.lens_flare.element.*.stop.*.", {lens_flare_authored_properties()}),
      record_table("effect.*.lens_flare.group.*.", {lens_flare_authored_properties()}),
  };
  return tables[static_cast<std::size_t>(record)];
}
#undef OBJECT_FAMILIES

}  // namespace

std::span<const AuthoredProperty* const> authored_property_descriptors() {
  static const auto properties = [] {
    std::vector<const AuthoredProperty*> result;
    std::unordered_map<std::string_view, bool> seen;
    for (const auto family : property_families())
      for (const auto& property : family)
        if (seen.emplace(property.id, true).second) result.push_back(&property);
    return result;
  }();
  return properties;
}

// A profile point record's fields depend on its profile (profile_point_fields).
std::span<const AuthoredRecordField> authored_record_fields(AuthoredRecord record) noexcept {
  if (record == AuthoredRecord::profile_point) return {};
  return record_table(record).fields;
}

const AuthoredRecordField* find_authored_record_field(AuthoredRecord record, std::string_view key) noexcept {
  if (record == AuthoredRecord::profile_point) return nullptr;
  const auto& table = record_table(record);
  const auto found = table.keys.find(key);
  return found == table.keys.end() ? nullptr : &table.fields[found->second];
}

PropertyBinding bind_authored_property(std::string_view address) noexcept {
  static const PropertyIndex index = build_property_index();
  if (const auto found = index.exact.find(address); found != index.exact.end()) return {found->second};
  for (const bool indices : {false, true}) {
    const auto shape = address_shape(address, indices);
    if (const auto found = index.shapes.find(shape); found != index.shapes.end())
      if (auto binding = match_pattern(*found->second, address)) return binding;
  }
  for (const auto* pattern : index.patterns)
    if (auto binding = match_pattern(*pattern, address)) return binding;
  // A color component wraps the binding of its color address.
  if (const auto component = parse_color_component_property(address))
    if (auto binding = bind_authored_property(component->color_property);
        binding && (binding.property->type == AnimationValueType::color || binding.property->type_of)) {
      binding.color = binding.property;
      binding.property = &kColorComponentProperties[static_cast<std::size_t>(component->component)];
      return binding;
    }
  return {};
}

void normalize_procedural_ranges(Document& document, const std::vector<AnimationSample>& samples) {
  using procedural::RangePair;
  const auto range_group = [](const AnimationSample& sample) -> const procedural::Group* {
    if (!sample.binding || sample.binding.property->finalize != SampleFinalize::procedural_range) return nullptr;
    return &procedural::group_of(sample.binding);
  };
  for (const auto& sample : samples) {
    const auto* group = range_group(sample);
    if (!group) continue;
    const bool both = std::ranges::any_of(samples, [&](const AnimationSample& other) {
      const auto* companion = other.owner == sample.owner ? range_group(other) : nullptr;
      return companion && companion->range == group->range && companion->range_end != group->range_end;
    });
    const auto normalize = [&](double& start, double& end, bool strict) {
      if (strict ? start < end : start <= end) return;
      // Never mutate an unanimated companion in a retained evaluation snapshot.
      if (both) std::swap(start, end);
      else if (!group->range_end) start = end;
      else end = start;
      if (strict && start == end) {
        if ((!both && !group->range_end) || (both && end == 1.0)) start = std::nextafter(end, 0.0);
        else end = std::nextafter(start, 1.0);
      }
    };
    switch (group->range) {
      case RangePair::bend:
        if (auto* value = document.mutable_find<BendIntent>(sample.owner)) normalize(value->start, value->end, false);
        break;
      case RangePair::effector_spline:
        if (auto* value = document.mutable_find<EffectorIntent>(sample.owner))
          normalize(value->spline_start, value->spline_end, true);
        break;
      case RangePair::field_path:
        if (auto* value = document.mutable_find<FieldIntent>(sample.owner)) normalize(value->path_start, value->path_end, true);
        break;
      case RangePair::packing_scale:
        if (auto* value = document.mutable_find<GenerateModifierIntent>(sample.owner))
          normalize(value->packing.minimum_scale, value->packing.maximum_scale, false);
        break;
      case RangePair::packing_rotation:
        if (auto* value = document.mutable_find<GenerateModifierIntent>(sample.owner))
          normalize(value->packing.rotation_min, value->packing.rotation_max, false);
        break;
      case RangePair::none: break;
    }
  }
}

namespace {

// Profile point tables by point pattern ("profile.remap.point.*."), one per
// pattern whose position descriptor exists.
struct ProfileTables final {
  std::vector<std::string_view> patterns;
  std::unordered_map<std::string_view, RecordTable> tables;
};
const ProfileTables& profile_tables() {
  static const ProfileTables profiles = [] {
    ProfileTables result;
    constexpr std::string_view kLast = ".point.*.out.y";
    const auto families = property_families();
    for (const auto family : families)
      for (const auto& property : family)
        if (property.id.ends_with(kLast) && !property.alias) {
          const auto pattern = property.id.substr(0, property.id.size() - kLast.size() + std::string_view{".point.*."}.size());
          if (result.tables.contains(pattern)) continue;
          RecordTable table;
          for (const auto source : families)
            for (const auto& field : source)
              if (field.id.starts_with(pattern) && !field.alias &&
                  std::ranges::none_of(table.fields, [&](const AuthoredRecordField& known) {
                    return known.key == field.id.substr(pattern.size());
                  }))
                table.fields.push_back({field.id.substr(pattern.size()), &field});
          result.patterns.push_back(pattern);
          result.tables.emplace(pattern, std::move(table));
        }
    return result;
  }();
  return profiles;
}

}  // namespace

std::span<const AuthoredRecordField> profile_point_fields(std::string_view profile) noexcept {
  const auto& tables = profile_tables().tables;
  const auto found = tables.find(profile);
  return found == tables.end() ? std::span<const AuthoredRecordField>{} : std::span{found->second.fields};
}

std::span<const std::string_view> profile_point_patterns() noexcept { return profile_tables().patterns; }

bool rigid_body_record_number(std::string_view id) noexcept { return soft_body_number(id) != nullptr; }

}  // namespace vecto::core
