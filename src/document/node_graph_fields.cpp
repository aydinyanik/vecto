#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/field_property_eligibility.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/reference_animation.hpp"
#include <algorithm>
#include <cctype>
#include <numeric>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
struct Source { Document document{Document::make_new()}; Uuid owner; NativeGraphNodeType type; };
template<class Range> std::string choices(const Range& names) {
  std::string result;
  for (std::string_view name : names) { if (!result.empty()) result += '|'; result += name; }
  return result;
}
void metadata(NativeGraphProperty& spec, const FieldIntent& field) {
  const auto& id = spec.id;
  const double positive = 1e-6;
#define VECTO_PARAMETER_NUMBER(P, M, L, H, E) if (id == P) { spec.minimum = L; spec.maximum = H; }
#define VECTO_PARAMETER_INTEGER VECTO_PARAMETER_NUMBER
#define VECTO_PARAMETER_BOOL(P, M, E)
#define VECTO_PARAMETER_CHOICE(P, M, NAME, PARSE, E) if (id == P) { spec.choices.clear(); \
  for (int i = 0; i < 256; ++i) { const auto name = NAME(static_cast<std::remove_cvref_t<decltype(field.M)>>(i)); \
    const auto parsed = PARSE(name); if (!parsed || int(*parsed) != i) break; if (i) spec.choices += '|'; spec.choices += name; } }
#include "vecto/core/field_animation_properties.inc"
#undef VECTO_PARAMETER_NUMBER
#undef VECTO_PARAMETER_INTEGER
#undef VECTO_PARAMETER_BOOL
#undef VECTO_PARAMETER_CHOICE
  if (id == kFieldKind) {
    spec.choices.clear();
    for (int i = 0; i <= int(kLastFieldKind); ++i) {
      if (i) spec.choices += '|';
      spec.choices += field_kind_name(static_cast<FieldKind>(i));
    }
  }
  graph_procedural_property_metadata(spec, field.noise, field);
}
}
void graph_procedural_property_metadata(NativeGraphProperty& spec, const ScalarNoiseSettings& noise, const SoundObjectIntent& sound) {
  const auto& id = spec.id;
  visit_noise_animation_field(noise, node_noise_animation_field(id), [&](const auto& member, double low, double high) {
    spec.minimum = low; spec.maximum = high;
    using T = std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<T>) {
      spec.choices.clear();
      for (int i = int(low); i <= int(high); ++i) {
        if (!spec.choices.empty()) spec.choices += '|';
        spec.choices += noise_animation_enum_name(static_cast<T>(i));
      }
    }
    return true;
  });
  visit_sound_property(sound, id, [&](const auto& member) {
    using T = std::remove_cvref_t<decltype(member)>;
    if constexpr (std::is_enum_v<T>) spec.choices = choices(sound_enum_names<T>());
    return true;
  });
  const auto bounds = [&](const auto& numbers) { for (const auto& number : numbers)
    if (id == number.id) { spec.minimum = double(number.minimum); spec.maximum = double(number.maximum); } };
  bounds(kSoundRhythmNumbers); bounds(kSoundAudioNumbers);
  bounds(kSoundPatternNumbers); bounds(kSoundPatternIntegers);
  for (const auto prefix : kSoundBandPrefixes) for (const auto& number : kSoundBandNumbers)
    if (id.starts_with(prefix) && id.substr(prefix.size()) == number.suffix) { spec.minimum = number.minimum; spec.maximum = number.maximum; }
  for (const auto prefix : kSoundSectionPrefixes) for (const auto& number : kSoundSectionNumbers)
    if (id.starts_with(prefix) && id.substr(prefix.size()) == number.suffix) { spec.minimum = number.minimum; spec.maximum = number.maximum; }
  if (std::ranges::find(kSoundAccentProperties, id) != kSoundAccentProperties.end()) { spec.minimum = 0; spec.maximum = 1; }
  if (id == "effector.sound.phrase_bars") { spec.minimum = 1; spec.maximum = 1024; }
  if (id == "effector.sound.beats_per_bar") { spec.minimum = 1; spec.maximum = 32; }
  if (id == "effector.sound.item_seed") { spec.minimum = 0; spec.maximum = INT32_MAX; }
}
namespace {
// Noise settings in the Noise node's order: Signal, Mapping, then Evolution.
constexpr std::string_view kNoiseOrder[]{
    "family", "seed", "frequency", "octaves", "roughness", "contrast", "cellular_output", "cellular_metric",
    "minkowski_exponent", "cellular_smoothness", "gabor_bandwidth", "gabor_frequency", "gabor_anisotropy",
    "gabor_angle", "phasor_normalization", "phasor_phase", "box_softness", "ripple_spacing", "ripple_damping",
    "ripple_phase", "spot_density", "spot_radius", "spot_softness", "scratch_width", "scratch_waviness",
    "scratch_density", "stone_distortion", "wave_frequency", "wave_frequency_variation", "wave_angle",
    "wave_angle_variation", "wave_phase", "offset_x", "offset_y", "scale_x", "scale_y", "rotation", "mapping",
    "use_w", "w", "speed"};
std::size_t noise_rank(std::string_view member) {
  const auto rank = [](std::string_view name) {
    return std::size_t(std::ranges::find(kNoiseOrder, name) - std::begin(kNoiseOrder));
  };
  return rank(member);
}
// A Field node's settings in card order: Type, the settings of each type, Invert, then the
// node's Enabled and transform. Only the settings of the node's type show.
std::size_t field_property_rank(std::string_view id) {
  if (id == kFieldKind) return 0;
  if (id.starts_with("scalar_noise.")) return 1000 + noise_rank(node_noise_animation_field(id));
  if (id == kFieldInvert) return 5000;
  if (id == kNodeEnabled) return 6000;
  if (id.starts_with("transform.")) return 7000;
  return 500;
}
const std::vector<Source>& sources() {
  static const auto all = [] {
    std::vector<Source> result;
    for (int i = 0; i <= int(kLastFieldKind); ++i) {
      const auto kind = static_cast<FieldKind>(i);
      Source source; source.owner = source.document.create_field(kind, {source.document.artboard().id, {}});
      source.type.id = "field." + std::string(field_kind_name(kind));
      source.type.label = std::string(field_kind_name(kind));
      std::replace(source.type.label.begin(), source.type.label.end(), '_', ' ');
      if (!source.type.label.empty()) source.type.label[0] = char(std::toupper(source.type.label[0]));
      source.type.label += " Field";
      for (const auto& property : property_definitions()) {
        const auto id = property.id;
        if (!(id.starts_with("field.") || id.starts_with("scalar_noise.") || id.starts_with("effector.sound.") ||
            id == kNodeEnabled || id == kTransformPositionX || id == kTransformPositionY ||
            id == kTransformRotation || id == kTransformScaleX || id == kTransformScaleY ||
            id == kTransformOriginX || id == kTransformOriginY)) continue;
        auto probe = source.document;
        auto field = *probe.find_field(source.owner);
        if (id.starts_with("effector.sound.")) field.kind = FieldKind::sound;
        if (id.starts_with("scalar_noise.")) field.kind = FieldKind::noise;
        if (!probe.replace_field(source.owner, field)) continue;
        if (const auto initial = animation_base_value(probe, source.owner, id)) {
          NativeGraphProperty spec{std::string(id), std::string(property.label), *initial, property.choices,
              property.minimum, property.maximum, property.step};
          metadata(spec, field); source.type.properties.push_back(std::move(spec));
        }
      }
      std::ranges::stable_sort(source.type.properties, {}, [](const NativeGraphProperty& spec) {
        return field_property_rank(spec.id);
      });
      result.push_back(std::move(source));
    }
    return result;
  }();
  return all;
}
const Source* source_for(std::string_view id) {
  const auto& all = sources();
  const auto at = std::ranges::find_if(all, [&](const auto& source) { return source.type.id == id; });
  return at == all.end() ? nullptr : &*at;
}
bool apply_values(Document& doc, const Uuid& owner, const NativeGraphNodeType& type,
    std::span<const AnimationValue> values, bool references) {
  if (values.size() != type.properties.size()) return false;
  // The kind applies first: kind-specific settings (Automata Data) exist only on their own kind.
  std::vector<std::size_t> order(values.size());
  std::iota(order.begin(), order.end(), std::size_t{});
  std::ranges::stable_partition(order, [&](std::size_t i) { return type.properties[i].id == kFieldKind; });
  for (const auto i : order) {
    const auto& spec = type.properties[i]; const auto& value = values[i];
    if (value.index() != spec.initial.index() || !finite_animation_value(value)) return false;
    if (const auto* v = std::get_if<double>(&value); v && (*v < spec.minimum || *v > spec.maximum)) return false;
    if (const auto* v = std::get_if<std::int64_t>(&value); v && (*v < spec.minimum || *v > spec.maximum)) return false;
    auto field = *doc.find_field(owner);
    if (spec.id == kFieldImageReference || spec.id == kFieldPathReference || spec.id == kFieldPointReference) {
      const auto& id = std::get<std::string>(value);
      if (!id.empty() && (!is_uuid_v7(id) || (references && !valid_graph_field_reference(doc,spec.id,value)))) return false;
      (spec.id == kFieldImageReference ? field.image_reference : spec.id == kFieldPointReference ? field.point_reference : field.path_reference) = id.empty() ? std::optional<Uuid>{} : Uuid{id};
      if (!doc.replace_field(owner, field)) return false;
      continue;
    }
    const auto kind = field.kind;
    if (spec.id.starts_with("effector.sound.")) field.kind = FieldKind::sound;
    if (spec.id.starts_with("scalar_noise.")) field.kind = FieldKind::noise;
    if (field.kind != kind && !doc.replace_field(owner, field)) return false;
    const bool ok = apply_graph_property_sample(doc, {{}, owner, spec.id, value});
    field = *doc.find_field(owner);
    if (spec.id != kFieldKind && field.kind != kind) { field.kind = kind; if (!doc.replace_field(owner, field)) return false; }
    if (!ok) return false;
  }
  return valid_field_intent(*doc.find_field(owner));
}
}
std::span<const NativeGraphNodeType> graph_field_types() {
  static const auto types = [] {
    std::vector<NativeGraphNodeType> out;
    for (const auto& source : sources()) out.push_back(source.type);
    return out;
  }();
  return types;
}
bool valid_graph_field_reference(const Document& document, std::string_view property, const AnimationValue& value) {
  const auto* id = std::get_if<std::string>(&value);
  if (!id || (!id->empty() && !is_uuid_v7(*id))) return false;
  if (id->empty()) return true;
  const Uuid target{*id};
  if (property == kFieldPointReference) {
    const auto* generator=document.find_generate_modifier(target);
    return document.point_source(target) || document.find_path(target) || document.find_primitive(target) ||
        (generator && generator->kind==GenerateModifierKind::particle_system);
  }
  return property == kFieldImageReference ? is_image_field_source(document, target) :
      property == kFieldPathReference && is_path_field_source(document, target);
}
const NativeGraphNodeType* graph_field_type(std::string_view id) {
  const auto* source = source_for(id); return source ? &source->type : nullptr;
}
bool configure_graph_field(PropertyGraphNode& node, std::string_view id) {
  const auto* type = graph_field_type(id); if (!type) return false;
  node.kind = K::field; node.native_type = id; node.native_values.clear();
  node.input_properties = {"field.data"}; node.input_outputs.clear();
  for (const auto& spec : type->properties) { node.input_properties.push_back(spec.id); node.native_values.push_back(spec.initial); }
  node.inputs.assign(node.input_properties.size(), {});
  const auto& field = *source_for(id)->document.find_field(source_for(id)->owner);
  node.field_profiles = {field.remap, field.path_along_remap, field.sound_envelope, field.sound_response, field.noise.remap};
  for (auto& profile : node.field_profiles) for (auto& point : profile) point.id = make_uuid_v7();
  return true;
}
bool valid_graph_field(const PropertyGraphNode& node) {
  const auto* source = source_for(node.native_type);
  if (!source || node.input_properties.size() != source->type.properties.size() + 1 || node.input_properties[0] != "field.data") return false;
  for (std::size_t i = 0; i < source->type.properties.size(); ++i)
    if (node.input_properties[i + 1] != source->type.properties[i].id) return false;
  auto doc = source->document;
  if (!apply_values(doc, source->owner, source->type, node.native_values, false)) return false;
  auto field = *doc.find_field(source->owner);
  field.remap = node.field_profiles[0]; field.path_along_remap = node.field_profiles[1];
  field.sound_envelope = node.field_profiles[2]; field.sound_response = node.field_profiles[3];
  field.noise.remap = node.field_profiles[4];
  return valid_field_intent(field);
}
bool valid_graph_field_profile(std::string_view name, const std::vector<SplineProfilePoint>& points) {
  const auto* source = source_for(name == "noise-remap" ? "field.noise" : name == "field-path-along" ? "field.path" : "field.linear");
  auto field = *source->document.find_field(source->owner);
  if (name == "field-remap") field.remap = points;
  else if (name == "field-path-along") field.path_along_remap = points;
  else if (name == "sound-envelope") field.sound_envelope = points;
  else if (name == "sound-response") field.sound_response = points;
  else if (name == "noise-remap") field.noise.remap = points;
  else return false;
  return valid_field_intent(field);
}
bool valid_graph_field_value(const PropertyGraphNode& node, std::string_view id, const AnimationValue& value) {
  const auto at = graph_native_property_index(node, id); if (at >= node.native_values.size()) return false;
  auto next = node; next.native_values[at] = value; return valid_graph_field(next);
}
FieldKind graph_field_node_kind(const PropertyGraphNode& node) {
  const auto at = graph_native_property_index(node, kFieldKind);
  const auto* name = at < node.native_values.size() ? std::get_if<std::string>(&node.native_values[at]) : nullptr;
  return name ? parse_field_kind(*name).value_or(FieldKind::linear) : FieldKind::linear;
}
bool graph_field_profile_used(FieldKind kind, std::size_t profile) {
  switch (profile) {
    case 1: return kind == FieldKind::path;
    case 2: case 3: return kind == FieldKind::sound;
    case 4: return kind == FieldKind::noise;
    default: return true;
  }
}
bool graph_field_reads_data(FieldKind kind) {
  using F = FieldKind;
  return kind == F::paint || kind == F::selection_set || kind == F::sound || kind == F::time || kind == F::object ||
      kind == F::curvature || kind == F::growth || kind == F::image || kind == F::color_range ||
      kind == F::optical_flow || kind == F::depth_ai || kind == F::path || kind == F::point;
}
std::vector<bool> graph_field_visible_properties(const PropertyGraphNode& node) {
  const auto* type = graph_field_type(node.native_type); if (!type) return {};
  const auto kind = graph_field_node_kind(node);
  // A Noise Field shows the rows its noise family uses, like the Noise node.
  ScalarNoiseSettings noise;
  if (kind == FieldKind::noise) {
    for (std::size_t i = 0; i < type->properties.size() && i < node.native_values.size(); ++i) {
      const auto member = node_noise_animation_field(type->properties[i].id);
      if (!member.empty()) (void)apply_noise_animation_value(noise, member, node.native_values[i]);
    }
  }
  std::vector<bool> visible(type->properties.size(), true);
  for (std::size_t i = 0; i < visible.size(); ++i) {
    const auto& id = type->properties[i].id;
    if (id == kNodeEnabled || id.starts_with("transform.")) continue;
    bool shown = field_property_eligible(kind, id);
    // Linear and Radial Fields have one size: Width or Diameter.
    if (id == kFieldSizeY) shown = shown && kind != FieldKind::linear && kind != FieldKind::radial;
    if (shown && id.starts_with("scalar_noise.")) shown = scalar_noise_member_used(noise, node_noise_animation_field(id));
    visible[i] = shown;
  }
  return visible;
}
bool apply_graph_field_values(Document& document, const Uuid& field, const NativeGraphNodeType& type,
    std::span<const AnimationValue> settings, bool references) {
  return apply_values(document, field, type, settings, references);
}
}
