#include "automation_effect_fields.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/halftone_fx.hpp"
#include "vecto/core/masking.hpp"
#include "vecto/core/object_image_effect.hpp"
#include "vecto/core/reference_animation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <unordered_set>

// API-015: FX parameters by their address in the shared FX field table (effect_animation_fields.inc), the
// table that already drives FX sampling and the command's key extraction. Reads use the table's sampling
// visitor; writes fill the same EffectProperties slot the inspector writes, so the edit runs the desktop's
// set_effect_properties unchanged (docs/slices/API-015-styles-effects.md).
namespace vecto::core {
namespace {
// The table's edit expressions are `p.member`, `p.family && p.family->member` or `p.whole || p.axis`.
// Prefixed with `~` and evaluated with these operators they name the patch slot: `~` engages the family
// patch first (an overloaded && sequences its left operand first), `&&` yields the member slot and `||`
// yields the axis slot (the whole-vector slot `~` engaged is cleared again).
template <class P>
std::optional<P>& operator~(std::optional<P>& slot) {
  if (!slot) slot.emplace();
  return slot;
}
template <class P, class T>
std::optional<T>& operator&&(std::optional<P>&, std::optional<T>& member) {
  return member;
}
template <class A, class B>
std::optional<B>& operator||(std::optional<A>& whole, std::optional<B>& axis) {
  whole.reset();
  return axis;
}

template <class T>
struct optional_value {};
template <class T>
struct optional_value<std::optional<T>> { using type = T; };
template <class T>
concept Slot = requires { typename optional_value<std::remove_cvref_t<T>>::type; };
template <class T>
constexpr bool supported = std::is_enum_v<T> || std::is_arithmetic_v<T> || std::is_same_v<T, Color> ||
    std::is_same_v<T, std::string>;

// FX Baker settings (API-036): structural, not in the FX field table because they never animate.
constexpr std::string_view kBakerFormat = "fx_baker.format", kBakerRange = "fx_baker.range",
                           kBakerAutoRebake = "fx_baker.auto_rebake";
bool baker_field(std::string_view field) {
  return field == kBakerFormat || field == kBakerRange || field == kBakerAutoRebake;
}

// Lens Flare Library surface (seed and size on the frame): never keyed, like the FX Baker settings.
constexpr std::string_view kSurfaceSeed = "lens_flare.surface_seed", kSurfaceScale = "lens_flare.surface_scale";
bool surface_field(std::string_view field) { return field == kSurfaceSeed || field == kSurfaceScale; }

// Halftone FX Shape Set: the whole ordered list, as the inspector's list editor replaces it (never keyed).
bool shapes_field(std::string_view field) { return field == kEffectHalftoneShapesField; }

std::vector<std::string_view> split_ids(std::string_view text) {
  std::vector<std::string_view> ids;
  while (!text.empty()) {
    const auto comma = text.find(',');
    ids.push_back(text.substr(0, comma));
    if (comma == std::string_view::npos) break;
    text.remove_prefix(comma + 1);
  }
  return ids;
}

LifecycleRefusal unknown(std::string_view field) {
  return {"unknown_property", "Not an editable FX parameter: " + std::string(field)};
}

// Calls `use(slot, low, high)` with the address's patch slot (or a non-slot value when the table's edit
// expression names none).
template <class Use>
std::optional<LifecycleRefusal> with_slot(EffectProperties& patch, std::string_view field, Use&& use) {
#define FIELD(ID, MEMBER, EDIT, ELIGIBLE, LOW, HIGH) \
  if (field == ID) return use([](EffectProperties& p) -> decltype(auto) { return (~EDIT); }(patch), double(LOW), double(HIGH));
#include "vecto/core/effect_animation_fields.inc"
#undef FIELD
  return unknown(field);
}

template <class T>
std::optional<AnimationValue> as_value(const T& v) {
  if constexpr (std::is_enum_v<T>) return AnimationValue{std::string(effect_animation_enum_name(v))};
  else if constexpr (std::is_same_v<T, bool>) return AnimationValue{v};
  else if constexpr (std::is_integral_v<T>) return AnimationValue{static_cast<std::int64_t>(v)};
  else if constexpr (std::is_floating_point_v<T>) return AnimationValue{static_cast<double>(v)};
  else if constexpr (std::is_same_v<T, Color>) return AnimationValue{v};
  else if constexpr (std::is_same_v<T, std::string>) return AnimationValue{v};
  else return std::nullopt;
}

template <class T>
std::vector<std::string> choices(int last = 63) {
  std::vector<std::string> result;
  for (int i = 0; i <= last; ++i) {
    const auto value = static_cast<T>(i);
    const auto name = effect_animation_enum_name(value);
    if (name.empty() || effect_animation_enum_value<T>(name) != value) continue;
    if (std::ranges::find(result, name) == result.end()) result.emplace_back(name);
  }
  return result;
}

template <class T>
std::optional<LifecycleRefusal> assign(std::optional<T>& slot, const AnimationValue& value, double low, double high,
                                       std::string_view field) {
  const auto name = std::string(field);
  (void)low;
  (void)high;
  if constexpr (std::is_enum_v<T>) {
    const auto* token = std::get_if<std::string>(&value);
    const auto parsed = token ? effect_animation_enum_value<T>(*token) : std::nullopt;
    if (!parsed) return LifecycleRefusal{"invalid_request", name + " takes one of its mode tokens"};
    slot = *parsed;
  } else if constexpr (std::is_same_v<T, bool>) {
    const auto* flag = std::get_if<bool>(&value);
    if (!flag) return LifecycleRefusal{"invalid_request", name + " is a Boolean"};
    slot = *flag;
  } else if constexpr (std::is_arithmetic_v<T>) {
    double number{};
    if (const auto* d = std::get_if<double>(&value)) number = *d;
    else if (const auto* i = std::get_if<std::int64_t>(&value)) number = static_cast<double>(*i);
    else return LifecycleRefusal{"invalid_request", name + " is a number"};
    if (!std::isfinite(number)) return LifecycleRefusal{"invalid_request", name + " is a finite number"};
    if (low < high && (number < low || number > high)) return LifecycleRefusal{"out_of_range", name + " is outside its range"};
    if constexpr (std::is_integral_v<T>) {
      if (std::floor(number) != number) return LifecycleRefusal{"invalid_request", name + " is an integer"};
      if (number < static_cast<double>(std::numeric_limits<T>::lowest()) ||
          number > static_cast<double>(std::numeric_limits<T>::max()))
        return LifecycleRefusal{"out_of_range", name + " is outside its range"};
    }
    slot = static_cast<T>(number);
  } else if constexpr (std::is_same_v<T, Color>) {
    const auto* color = std::get_if<Color>(&value);
    if (!color || !valid_color(*color)) return LifecycleRefusal{"invalid_request", name + " is a valid colour"};
    slot = *color;
  } else if constexpr (std::is_same_v<T, std::string>) {
    // Free text (Halftone characters and font names): the document validates its content.
    const auto* text = std::get_if<std::string>(&value);
    if (!text) return LifecycleRefusal{"invalid_request", name + " is text"};
    slot = *text;
  } else {
    return unknown(field);
  }
  return std::nullopt;
}
// FX source references: the inspector's source pickers (make_fx_source_picker) write these EffectProperties
// slots; the command validates the target by the address's EffectSourceRule and keys it as a Step reference.
struct SourceField final {
  std::string_view field;
  EffectType type;
  std::optional<Uuid> EffectEntry::* entry;
  std::optional<std::optional<Uuid>> EffectProperties::* patch;
};
constexpr SourceField kSourceFields[] = {
    {"lens.source", EffectType::lens_blur, &EffectEntry::lens_source, &EffectProperties::lens_source},
    {"delta_keyer.clean_plate", EffectType::delta_keyer, &EffectEntry::keyer_clean_plate, &EffectProperties::keyer_clean_plate},
    {"delta_keyer.solid_source", EffectType::delta_keyer, &EffectEntry::keyer_solid_source, &EffectProperties::keyer_solid_source},
    {"delta_keyer.garbage_source", EffectType::delta_keyer, &EffectEntry::keyer_garbage_source, &EffectProperties::keyer_garbage_source},
    {"fx_reference.source", EffectType::fx_reference, &EffectEntry::fx_reference_source, &EffectProperties::fx_reference_source},
    {"object_image.source", EffectType::object_image, &EffectEntry::object_image_source, &EffectProperties::object_image_source},
    {"slope_blur.source", EffectType::slope_blur, &EffectEntry::texture_source, &EffectProperties::texture_source},
    {"texture_blend.source", EffectType::texture_blend, &EffectEntry::texture_source, &EffectProperties::texture_source},
    {"stroke.pattern", EffectType::stroke, &EffectEntry::texture_source, &EffectProperties::texture_source},
    {"st_map.source_object", EffectType::st_map, &EffectEntry::st_map_source, &EffectProperties::st_map_source},
    {"focus_blur.aperture_source", EffectType::focus_blur, &EffectEntry::lens_source, &EffectProperties::lens_source},
    {"focus_blur.depth_source", EffectType::focus_blur, &EffectEntry::focus_blur_source, &EffectProperties::focus_blur_source},
    {"surface_map.source_object", EffectType::surface_map, &EffectEntry::surface_source, &EffectProperties::surface_source},
    {"surface_map.reflection_object", EffectType::surface_map, &EffectEntry::surface_reflection_source, &EffectProperties::surface_reflection_source},
    {"light_wrap.source_object", EffectType::light_wrap, &EffectEntry::light_wrap_source, &EffectProperties::light_wrap_source},
    {"light_wrap.point_object", EffectType::light_wrap, &EffectEntry::light_wrap_point, &EffectProperties::light_wrap_point},
    {"tone.matte_source", EffectType::tone, &EffectEntry::tone_matte_source, &EffectProperties::tone_matte_source},
    {"tone.light_point", EffectType::tone, &EffectEntry::tone_light_point, &EffectProperties::tone_light_point},
    {"refine_matte.keep_source", EffectType::refine_matte, &EffectEntry::refine_matte_keep, &EffectProperties::refine_matte_keep},
    {"refine_matte.remove_source", EffectType::refine_matte, &EffectEntry::refine_matte_remove, &EffectProperties::refine_matte_remove},
    {"vignette.source_object", EffectType::vignette, &EffectEntry::vignette_source, &EffectProperties::vignette_source},
    {"speed_lines.center_object", EffectType::speed_lines, &EffectEntry::speed_lines_center, &EffectProperties::speed_lines_center},
    {"speed_lines.path_object", EffectType::speed_lines, &EffectEntry::speed_lines_path, &EffectProperties::speed_lines_path},
    {"lens_flare.light_object", EffectType::lens_flare, &EffectEntry::lens_flare_light, &EffectProperties::lens_flare_light},
    {"lens_flare.dirt_image", EffectType::lens_flare, &EffectEntry::lens_flare_dirt_image,
     &EffectProperties::lens_flare_dirt_image},
    {"slice.source", EffectType::slice, &EffectEntry::slice_source, &EffectProperties::slice_source},
    {"coordinate_space.source", EffectType::coordinate_space, &EffectEntry::coordinate_space_source, &EffectProperties::coordinate_space_source},
    {"mask.source", EffectType::mask, &EffectEntry::mask_source, &EffectProperties::mask_source},
    {"transition.shape_source", EffectType::transition, &EffectEntry::transition_shape_source, &EffectProperties::transition_shape_source},
    {"transition.luma_source", EffectType::transition, &EffectEntry::transition_luma_source, &EffectProperties::transition_luma_source},
};
const SourceField* source_field(std::string_view field) {
  const auto found = std::ranges::find(kSourceFields, field, &SourceField::field);
  return found == std::end(kSourceFields) ? nullptr : &*found;
}
}  // namespace

const std::vector<std::string_view>& effect_noise_fields() {
  static const std::vector<std::string_view> fields{
#define NOISE_FIELD(MEMBER, LOW, HIGH) std::string_view("noise." #MEMBER),
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  };
  return fields;
}

bool effect_noise_owner(EffectType type) noexcept {
  return type == EffectType::noise || type == EffectType::noise_deform;
}

const std::vector<std::string_view>& effect_table_fields() {
  static const auto fields = [] {
    std::vector<std::string_view> result;
    const std::string_view all[] = {
#define FIELD(ID, MEMBER, EDIT, ELIGIBLE, LOW, HIGH) std::string_view(ID),
#include "vecto/core/effect_animation_fields.inc"
#undef FIELD
    };
    for (const auto field : all)
      if (std::ranges::find(result, field) == result.end()) result.push_back(field);
    return result;
  }();
  return fields;
}

bool effect_field_editable(std::string_view field) {
  if (source_field(field) || baker_field(field) || surface_field(field) || shapes_field(field)) return true;
  if (std::ranges::find(effect_noise_fields(), field) != effect_noise_fields().end()) return true;
  static const auto editable = [] {
    std::unordered_set<std::string_view> result;
    for (const auto candidate : effect_table_fields()) {
      EffectProperties scratch;
      const auto refusal = with_slot(scratch, candidate, [](auto&& slot, double, double) -> std::optional<LifecycleRefusal> {
        (void)slot;
        using S = std::remove_cvref_t<decltype(slot)>;
        if constexpr (Slot<S>) {
          if constexpr (supported<typename optional_value<S>::type>) return std::nullopt;
          else return LifecycleRefusal{};
        } else {
          return LifecycleRefusal{};
        }
      });
      if (!refusal) result.insert(candidate);
    }
    return result;
  }();
  return editable.contains(field);
}

std::optional<AnimationValue> effect_field_value(const EffectEntry& effect, std::string_view field) {
  if (const auto* source = source_field(field)) {
    if (effect.type != source->type) return {};
    const auto& value = effect.*(source->entry);
    return value ? std::string(value->text()) : std::string{};
  }
  if (shapes_field(field)) {
    if (effect.type != EffectType::halftone) return {};
    std::string ids;
    for (const auto& shape : effect.halftone_shapes) {
      if (!ids.empty()) ids += ',';
      ids += shape.text();
    }
    return ids;
  }
  if (surface_field(field)) {
    if (effect.type != EffectType::lens_flare) return {};
    if (field == kSurfaceSeed) return static_cast<std::int64_t>(effect.lens_flare.surface_seed);
    return effect.lens_flare.surface_scale;
  }
  if (baker_field(field)) {
    if (effect.type != EffectType::fx_baker) return {};
    const auto& value = effect.fx_baker;
    if (field == kBakerFormat) return std::string(fx_baker_format_name(value.format));
    if (field == kBakerRange) return std::string(fx_baker_range_name(value.range));
    return value.auto_rebake;
  }
  if (!effect_field_editable(field)) return std::nullopt;
  std::optional<AnimationValue> result;
  (void)visit_effect_animation_field(effect, field, [&](const auto& member, double, double) {
    result = as_value(member);
    return true;
  });
  return result;
}

std::optional<LifecycleRefusal> write_effect_field(EffectProperties& patch, std::string_view field,
                                                   const AnimationValue& value, EffectType noise_owner) {
  if (std::ranges::find(effect_noise_fields(), field) != effect_noise_fields().end()) {
    // The noise card's own patch: the editor keys it through the shared noise animation path.
    auto& slot = noise_owner == EffectType::noise_deform ? patch.noise_deform_settings : patch.texture_noise_settings;
    auto& noise = slot ? *slot : slot.emplace();
    const auto member = field.substr(6);
#define NOISE_FIELD(MEMBER, LOW, HIGH) \
  if (member == #MEMBER) return assign(noise.MEMBER, value, double(LOW), double(HIGH), field);
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
    return unknown(field);
  }
  if (const auto* source = source_field(field)) {
    const auto* id = std::get_if<std::string>(&value);
    if (!id || (!id->empty() && !is_uuid_v7(*id)))
      return LifecycleRefusal{"invalid_reference", std::string(field) + " is an object ID or null"};
    (patch.*(source->patch)).emplace(id->empty() ? std::nullopt : std::optional{Uuid{*id}});
    return {};
  }
  if (shapes_field(field)) {
    const auto* list = std::get_if<std::string>(&value);
    if (!list) return LifecycleRefusal{"invalid_reference", std::string(field) + " is a list of object IDs"};
    std::vector<Uuid> shapes;
    for (const auto id : split_ids(*list)) {
      if (!is_uuid_v7(id))
        return LifecycleRefusal{"invalid_reference", std::string(field) + " is a list of object IDs"};
      shapes.emplace_back(id);
    }
    if (shapes.size() > kHalftoneMaxGlyphs)
      return LifecycleRefusal{"limit_exceeded", "A Shape Set holds at most 64 objects"};
    if (!valid_halftone_shape_list(shapes))
      return LifecycleRefusal{"invalid_request", "A Shape Set lists each object once"};
    patch.halftone_shapes = std::move(shapes);
    return {};
  }
  // A single custom mark is a one-entry Shape Set, so the FX does not offer Custom.
  if (field == "halftone.shape") {
    const auto* token = std::get_if<std::string>(&value);
    if (token && *token == "custom")
      return LifecycleRefusal{"invalid_request", "halftone.shape takes one of its mode tokens"};
  }
  if (surface_field(field)) {
    // Written into the same LensFlarePatch the inspector's Seed and Scale controls send.
    auto& flare = patch.lens_flare ? *patch.lens_flare : patch.lens_flare.emplace();
    if (field == kSurfaceSeed)
      return assign(flare.surface_seed, value, double(kLensFlareSurfaceSeedMin), double(kLensFlareSurfaceSeedMax), field);
    return assign(flare.surface_scale, value, kLensFlareSurfaceScaleMin, kLensFlareSurfaceScaleMax, field);
  }
  if (baker_field(field)) {
    // FX Baker storage settings: persisted, never keyed (fx-baker.md "Animation"), written into the same
    // FxBakerPatch the inspector's Format / Range / Auto Re-bake controls send.
    auto& baker = patch.fx_baker ? *patch.fx_baker : patch.fx_baker.emplace();
    const auto name = std::string(field);
    if (field == kBakerAutoRebake) {
      const auto* flag = std::get_if<bool>(&value);
      if (!flag) return LifecycleRefusal{"invalid_request", name + " is a Boolean"};
      baker.auto_rebake = *flag;
      return {};
    }
    const auto* token = std::get_if<std::string>(&value);
    if (field == kBakerFormat) {
      baker.format = token ? parse_fx_baker_format(*token) : std::nullopt;
      if (!baker.format) return LifecycleRefusal{"invalid_request", name + " takes one of its mode tokens"};
    } else {
      baker.range = token ? parse_fx_baker_range(*token) : std::nullopt;
      if (!baker.range) return LifecycleRefusal{"invalid_request", name + " takes one of its mode tokens"};
    }
    return {};
  }
  if (!effect_field_editable(field)) return unknown(field);
  return with_slot(patch, field, [&](auto&& slot, double low, double high) -> std::optional<LifecycleRefusal> {
    (void)slot;
    (void)low;
    (void)high;
    using S = std::remove_cvref_t<decltype(slot)>;
    if constexpr (Slot<S>) return assign(slot, value, low, high, field);
    else return unknown(field);
  });
}

namespace {
// A catalog entry for one address of `probe`'s kind: its value type, numeric range and mode tokens.
std::optional<EffectParameterInfo> parameter_info(const EffectEntry& probe, std::string_view field) {
  std::optional<EffectParameterInfo> info;
  (void)visit_effect_animation_field(probe, field, [&](const auto& member, double low, double high) {
    using T = std::remove_cvref_t<decltype(member)>;
    (void)member;
    (void)low;
    (void)high;
    EffectParameterInfo item{std::string(field), EffectParameterType::number, {}, {}};
    if constexpr (std::is_enum_v<T>) {
      item.type = EffectParameterType::token;
      // The noise enums' name functions do not check bounds: probe only their declared value range.
      item.choices = field.starts_with("noise.") ? choices<T>(static_cast<int>(high)) : choices<T>();
    } else if constexpr (std::is_same_v<T, bool>) {
      item.type = EffectParameterType::boolean;
    } else if constexpr (std::is_same_v<T, Color>) {
      item.type = EffectParameterType::color;
    } else if constexpr (std::is_same_v<T, std::string>) {
      item.type = EffectParameterType::text;
    } else if constexpr (std::is_arithmetic_v<T>) {
      item.type = std::is_integral_v<T> ? EffectParameterType::integer : EffectParameterType::number;
      if (low < high) item.range = std::pair{low, high};
    } else {
      return true;
    }
    info = std::move(item);
    return true;
  });
  return info;
}
}  // namespace

const std::vector<EffectKindInfo>& effect_catalog() {
  static const auto catalog = [] {
    std::vector<EffectKindInfo> kinds;
    for (int i = 0; i < static_cast<int>(EffectType::unknown); ++i) {
      EffectKindInfo kind;
      kind.type = static_cast<EffectType>(i);
      kind.container = effect_container(kind.type);
      // Step only inside FX Groups (add_fx_step); graph-only kinds only inside FX Graphs
      // (add_fx_graph_node); object-graph sources (Rasterize, Object Image, Rasterize
      // Attribute) only as node members; OCIO File needs a file.
      kind.addable = kind.type != EffectType::step && kind.type != EffectType::ocio_file &&
          !fx_graph_only_effect(kind.type) && !object_graph_only_effect(kind.type);
      EffectEntry probe;
      probe.type = kind.type;
      probe.type_discriminator = std::string(effect_type_name(kind.type));
      for (const auto field : effect_table_fields()) {
        if (!effect_field_editable(field)) continue;
        if (kind.type == EffectType::fx_baker && field == "opacity") continue;  // the inspector hides it
        auto info = parameter_info(probe, field);
        if (!info) continue;
        if (field == "halftone.shape") std::erase(info->choices, std::string("custom"));
        kind.parameters.push_back(std::move(*info));
      }
      if (kind.type == EffectType::halftone)
        kind.parameters.push_back({std::string(kEffectHalftoneShapesField), EffectParameterType::reference_list, {}, {}, false});
      if (effect_noise_owner(kind.type))
        for (const auto field : effect_noise_fields())
          if (auto info = parameter_info(probe, field)) kind.parameters.push_back(std::move(*info));
      for (const auto& source : kSourceFields)
        if (kind.type == source.type) kind.parameters.push_back({std::string(source.field), EffectParameterType::reference, {}, {}});
      if (kind.type == EffectType::lens_flare) {
        kind.parameters.push_back({std::string(kSurfaceSeed), EffectParameterType::integer,
                                   std::pair{double(kLensFlareSurfaceSeedMin), double(kLensFlareSurfaceSeedMax)}, {}, false});
        kind.parameters.push_back({std::string(kSurfaceScale), EffectParameterType::number,
                                   std::pair{kLensFlareSurfaceScaleMin, kLensFlareSurfaceScaleMax}, {}, false});
      }
      if (kind.type == EffectType::fx_baker) {
        kind.parameters.push_back({std::string(kBakerFormat), EffectParameterType::token, {},
                                   {fx_baker_format_names.begin(), fx_baker_format_names.end()}, false});
        kind.parameters.push_back({std::string(kBakerRange), EffectParameterType::token, {},
                                   {fx_baker_range_names.begin(), fx_baker_range_names.end()}, false});
        kind.parameters.push_back({std::string(kBakerAutoRebake), EffectParameterType::boolean, {}, {}, false});
      }
      kinds.push_back(std::move(kind));
    }
    return kinds;
  }();
  return catalog;
}

std::span<const std::string> effect_parameter_choices(EffectType type, std::string_view field) {
  // A node's Mask input settings (mask.*, masking.hpp) take the same mode tokens on every FX.
  static const auto mask_modes = [] {
    std::vector<std::pair<std::string, std::vector<std::string>>> modes;
#define MASK_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH)                                     \
  if constexpr (mask_enum_names<TYPE>.size() > 0)                                        \
    modes.emplace_back("mask." #MEMBER, std::vector<std::string>(mask_enum_names<TYPE>.begin(), \
                                                                 mask_enum_names<TYPE>.end()));
#include "vecto/core/mask_fields.inc"
#undef MASK_FIELD
    return modes;
  }();
  if (field.starts_with("mask.")) {
    const auto found = std::ranges::find(mask_modes, field, &std::pair<std::string, std::vector<std::string>>::first);
    return found == mask_modes.end() ? std::span<const std::string>{} : std::span<const std::string>{found->second};
  }
  const auto& catalog = effect_catalog();
  const auto index = static_cast<std::size_t>(type);
  if (index >= catalog.size()) return {};
  const auto& parameters = catalog[index].parameters;
  const auto found = std::ranges::find(parameters, field, &EffectParameterInfo::field);
  if (found == parameters.end() || found->type != EffectParameterType::token) return {};
  return found->choices;
}

std::optional<LifecycleRefusal> effect_source_refusal(const Document& document, std::string_view field,
                                                     const AnimationValue& value) {
  if (shapes_field(field)) {
    // Each Shape Set entry is a vector object the marks can be drawn from, as the inspector's list accepts.
    const auto* list = std::get_if<std::string>(&value);
    if (!list) return std::nullopt;
    for (const auto id : split_ids(*list)) {
      if (!is_uuid_v7(id)) continue;
      const Uuid target{id};
      if (!document.object_of(target)) return LifecycleRefusal{"not_found", "No object " + std::string(id)};
      if (!is_curve_reference_source(document, target))
        return LifecycleRefusal{"wrong_kind", std::string(field) + " takes vector objects"};
    }
    return std::nullopt;
  }
  const auto* id = std::get_if<std::string>(&value);
  if (!source_field(field) || !id || id->empty() || !is_uuid_v7(*id)) return std::nullopt;
  const Uuid target{*id};
  if (!document.object_of(target) && !document.find_fx_branch_source(target))
    return LifecycleRefusal{"not_found", "No object or FX branch output " + *id};
  if (!valid_effect_source_reference(document, field, value))
    return LifecycleRefusal{"wrong_kind", std::string(field) + " cannot read this object"};
  return std::nullopt;
}

}  // namespace vecto::core
