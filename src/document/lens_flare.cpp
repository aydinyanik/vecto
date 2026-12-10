#include "vecto/core/lens_flare.hpp"
#include "lens_flare_look_builders.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace vecto::core {
namespace {
using Kind = LensFlareElementKind;
// The attribute tables' KIND tokens: the set of element kinds an attribute acts on.
template <Kind... Kinds>
constexpr LensFlareFamily kinds = static_cast<LensFlareFamily>(((1u << static_cast<unsigned>(Kinds)) | ...));
constexpr LensFlareFamily all = LensFlareFamily::all;
constexpr LensFlareFamily lens_dirt = LensFlareFamily::lens_dirt;
constexpr LensFlareFamily dirt_kinds = LensFlareFamily::dirt_kinds;
constexpr LensFlareFamily glow = LensFlareFamily::glow;
constexpr LensFlareFamily hoop = kinds<Kind::hoop>;
constexpr LensFlareFamily caustic = kinds<Kind::caustic>;
constexpr LensFlareFamily core_kinds = kinds<Kind::glow, Kind::glint>;
constexpr LensFlareFamily line_kinds =
    kinds<Kind::streak, Kind::multi_streak, Kind::starburst, Kind::glint, Kind::sparkle, Kind::shimmer>;
constexpr LensFlareFamily streak_kinds = kinds<Kind::streak, Kind::multi_streak>;
constexpr LensFlareFamily tapered = kinds<Kind::streak, Kind::multi_streak, Kind::glint, Kind::chroma_fan>;
constexpr LensFlareFamily angled = kinds<Kind::streak, Kind::multi_streak, Kind::glint, Kind::sparkle, Kind::glow>;
constexpr LensFlareFamily ghost_kinds = kinds<Kind::ghost_chain, Kind::iris, Kind::image_ghost>;
constexpr LensFlareFamily sweep_kinds = kinds<Kind::ghost_chain, Kind::iris, Kind::textured>;
// LF-7 Lens Orbs are ghosts too (an aperture body and rim), without the lens-rim optics.
constexpr LensFlareFamily orb_ghosts = kinds<Kind::ghost_chain, Kind::iris, Kind::lens_orbs>;
constexpr LensFlareFamily orbs_only = kinds<Kind::lens_orbs>;
constexpr LensFlareFamily rimmed = orb_ghosts;
constexpr LensFlareFamily edged = kinds<Kind::ghost_chain, Kind::iris, Kind::lens_orbs, Kind::image_ghost>;
constexpr LensFlareFamily aperture_kinds =
    kinds<Kind::ghost_chain, Kind::iris, Kind::starburst, Kind::lens_orbs, Kind::image_ghost>;
constexpr LensFlareFamily rotated =
    kinds<Kind::ghost_chain, Kind::iris, Kind::starburst, Kind::caustic, Kind::textured, Kind::lens_orbs, Kind::moon,
          Kind::image_ghost>;
constexpr LensFlareFamily filled = kinds<Kind::ghost_chain, Kind::iris, Kind::caustic, Kind::lens_orbs, Kind::image_ghost>;
constexpr LensFlareFamily soft_kinds =
    kinds<Kind::ghost_chain, Kind::iris, Kind::ring, Kind::hoop, Kind::caustic, Kind::lens_orbs>;
constexpr LensFlareFamily chromatic_kinds =
    kinds<Kind::ghost_chain, Kind::iris, Kind::ring, Kind::hoop, Kind::caustic, Kind::textured, Kind::image_ghost>;
constexpr LensFlareFamily chromatic_or_dirt = static_cast<LensFlareFamily>(
    static_cast<std::uint32_t>(chromatic_kinds) | static_cast<std::uint32_t>(LensFlareFamily::lens_dirt) |
    static_cast<std::uint32_t>(kinds<Kind::lens_orbs>));
constexpr LensFlareFamily varied =
    kinds<Kind::ghost_chain, Kind::multi_streak, Kind::starburst, Kind::sparkle, Kind::shimmer, Kind::lens_orbs,
          Kind::image_ghost>;
constexpr LensFlareFamily counted =
    kinds<Kind::ghost_chain, Kind::multi_streak, Kind::glint, Kind::sparkle, Kind::lens_orbs, Kind::image_ghost>;
constexpr LensFlareFamily seeded = kinds<Kind::ghost_chain, Kind::streak, Kind::multi_streak, Kind::starburst,
                                         Kind::sparkle, Kind::shimmer, Kind::lens_orbs, Kind::ring, Kind::hoop, Kind::moon,
                                         Kind::image_ghost>;
constexpr LensFlareFamily on_axis =
    kinds<Kind::ring, Kind::hoop, Kind::iris, Kind::caustic, Kind::textured, Kind::lens_orbs, Kind::chroma_fan,
          Kind::moon>;
constexpr LensFlareFamily radial =
    kinds<Kind::ring, Kind::hoop, Kind::iris, Kind::caustic, Kind::sparkle, Kind::textured, Kind::lens_orbs, Kind::moon>;
constexpr LensFlareFamily rings = kinds<Kind::ring, Kind::hoop>;
constexpr LensFlareFamily animated_kinds = kinds<Kind::sparkle, Kind::shimmer>;
constexpr LensFlareFamily rayed = kinds<Kind::starburst, Kind::shimmer>;
constexpr LensFlareFamily sparkle = kinds<Kind::sparkle>;
constexpr LensFlareFamily moon = kinds<Kind::moon>;
constexpr LensFlareFamily image_ghost = kinds<Kind::image_ghost>;
constexpr LensFlareFamily chain_kinds = kinds<Kind::ghost_chain, Kind::image_ghost>;
constexpr LensFlareFamily dirt_or_image_ghost = kinds<Kind::lens_dirt, Kind::image_ghost>;
// LF-7: Lens Orbs reuse the ghost chain's size range and the dirt's Reach; a Chroma Fan
// the rays' length and taper; ghosts take a Texture inside; a Glow takes Aspect and Angle.
constexpr LensFlareFamily ghost_chain_or_orbs = kinds<Kind::ghost_chain, Kind::lens_orbs>;
constexpr LensFlareFamily dirt_or_orbs = kinds<Kind::lens_dirt, Kind::lens_orbs>;
constexpr LensFlareFamily lengths =
    kinds<Kind::streak, Kind::multi_streak, Kind::starburst, Kind::glint, Kind::sparkle, Kind::shimmer, Kind::chroma_fan>;
constexpr LensFlareFamily textured_kinds = kinds<Kind::textured, Kind::ghost_chain, Kind::iris, Kind::lens_orbs>;
constexpr LensFlareFamily aspect_kinds = kinds<Kind::textured, Kind::glow, Kind::lens_orbs>;
// The LF-7 ray block: the ray kinds, with the Glow (its hole, radial ramp and rainbow)
// and the Chroma Fan (its cone and fade-in).
constexpr LensFlareFamily inner_kinds = kinds<Kind::streak, Kind::multi_streak, Kind::starburst, Kind::glint,
                                              Kind::sparkle, Kind::shimmer, Kind::glow, Kind::chroma_fan>;
constexpr LensFlareFamily coned = kinds<Kind::streak, Kind::multi_streak, Kind::starburst, Kind::glint, Kind::sparkle,
                                        Kind::shimmer, Kind::chroma_fan>;
constexpr LensFlareFamily fan_kinds = kinds<Kind::chroma_fan>;
constexpr LensFlareFamily jittered = kinds<Kind::multi_streak, Kind::starburst, Kind::sparkle, Kind::shimmer>;

#define VECTO_LENS_FLARE_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX) \
  LensFlareProperty{"lens_flare." #MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, \
      &LensFlareSettings::MEMBER, &LensFlarePatch::MEMBER},
const std::array properties{VECTO_LENS_FLARE_PROPERTIES(VECTO_LENS_FLARE_DESCRIPTOR)};
#undef VECTO_LENS_FLARE_DESCRIPTOR

#define VECTO_LENS_FLARE_ELEMENT_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX, KIND) \
  LensFlareElementProperty{#MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, KIND, \
      &LensFlareElement::MEMBER, &LensFlareElementPatch::MEMBER},
const std::array element_properties{VECTO_LENS_FLARE_ELEMENT_PROPERTIES(VECTO_LENS_FLARE_ELEMENT_DESCRIPTOR)};
#undef VECTO_LENS_FLARE_ELEMENT_DESCRIPTOR

#define VECTO_LENS_FLARE_ELEMENT_INT_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, KIND) \
  LensFlareElementInteger{#MEMBER, LABEL, LOW, HIGH, DEFAULT, KIND, \
      &LensFlareElement::MEMBER, &LensFlareElementPatch::MEMBER},
constexpr std::array element_integers{VECTO_LENS_FLARE_ELEMENT_INTEGERS(VECTO_LENS_FLARE_ELEMENT_INT_DESCRIPTOR)};
#undef VECTO_LENS_FLARE_ELEMENT_INT_DESCRIPTOR

template <std::size_t N>
std::string_view name(const std::array<std::string_view, N>& names, std::size_t index) noexcept {
  return index < N ? names[index] : std::string_view{};
}
template <class T, std::size_t N>
std::optional<T> parse(const std::array<std::string_view, N>& names, std::string_view value) noexcept {
  for (std::size_t i = 0; i < N; ++i)
    if (names[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
bool finite_color(const Color& color) noexcept {
  return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue) &&
      std::isfinite(color.alpha) && color.alpha >= 0 && color.alpha <= 1;
}
bool valid_curves(const LensFlareElement& element) noexcept {
  return valid_lens_flare_curve(element.center_response) && valid_lens_flare_curve(element.edge_response) &&
      valid_lens_flare_curve(element.angle_response);
}
bool valid_ramp(const std::vector<GradientStop>& ramp) noexcept {
  if (ramp.size() > kLensFlareMaxRampStops || ramp.size() == 1) return false;
  std::set<std::string> ids;
  for (const auto& stop : ramp)
    if (!is_uuid_v7(stop.id.text()) || !ids.insert(stop.id.text()).second || !std::isfinite(stop.offset) ||
        stop.offset < 0 || stop.offset > 1 || !finite_color(stop.color) || !valid_gradient_stop_shape(stop))
      return false;
  return true;
}
std::string_view default_name(LensFlareElementKind kind) noexcept {
  return name(lens_flare_element_kind_labels, std::size_t(kind));
}
} // namespace

std::string_view lens_flare_enum_name(LensFlareSourceMode value) noexcept {
  return name(lens_flare_source_mode_names, std::size_t(value));
}
std::string_view lens_flare_enum_name(LensFlareShow value) noexcept {
  return name(lens_flare_show_names, std::size_t(value));
}
std::string_view lens_flare_enum_name(LensFlareElementKind value) noexcept {
  return name(lens_flare_element_kind_names, std::size_t(value));
}
std::string_view lens_flare_enum_name(LensFlareDirtSource value) noexcept {
  return name(lens_flare_dirt_source_names, std::size_t(value));
}
std::string_view lens_flare_enum_name(LensFlareFlickerStyle value) noexcept {
  return name(lens_flare_flicker_style_names, std::size_t(value));
}
std::string_view lens_flare_enum_name(LensFlareQuality value) noexcept {
  return name(lens_flare_quality_names, std::size_t(value));
}
std::string_view lens_flare_enum_name(LensFlareSurface value) noexcept {
  return name(lens_flare_surface_names, std::size_t(value));
}
template <> std::optional<LensFlareSourceMode> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareSourceMode>(lens_flare_source_mode_names, value);
}
template <> std::optional<LensFlareShow> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareShow>(lens_flare_show_names, value);
}
template <> std::optional<LensFlareElementKind> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareElementKind>(lens_flare_element_kind_names, value);
}
template <> std::optional<LensFlareDirtSource> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareDirtSource>(lens_flare_dirt_source_names, value);
}
template <> std::optional<LensFlareFlickerStyle> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareFlickerStyle>(lens_flare_flicker_style_names, value);
}
template <> std::optional<LensFlareQuality> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareQuality>(lens_flare_quality_names, value);
}
template <> std::optional<LensFlareSurface> parse_lens_flare_enum(std::string_view value) noexcept {
  return parse<LensFlareSurface>(lens_flare_surface_names, value);
}
std::optional<LensFlareLook> parse_lens_flare_look(std::string_view value) noexcept {
  return parse<LensFlareLook>(lens_flare_look_names, value);
}

std::span<const LensFlareProperty> lens_flare_properties() noexcept { return properties; }
const LensFlareProperty* find_lens_flare_property(std::string_view id) noexcept {
  const auto found = std::ranges::find(properties, id, &LensFlareProperty::id);
  return found == properties.end() ? nullptr : &*found;
}
std::span<const LensFlareElementProperty> lens_flare_element_properties() noexcept { return element_properties; }
std::span<const LensFlareElementInteger> lens_flare_element_integers() noexcept { return element_integers; }

bool lens_flare_family_applies(LensFlareFamily family, LensFlareElementKind kind) noexcept {
  return std::size_t(kind) < kLensFlareElementKinds && ((std::uint32_t(family) >> std::uint32_t(kind)) & 1u) != 0;
}

bool lens_flare_uses_aperture(LensFlareElementKind kind) noexcept {
  return lens_flare_family_applies(aperture_kinds, kind);
}

bool lens_flare_uses_texture(LensFlareElementKind kind) noexcept {
  return lens_flare_family_applies(textured_kinds, kind);
}

bool lens_flare_faces_light(LensFlareElementKind kind) noexcept {
  return kind == Kind::hoop || kind == Kind::textured || kind == Kind::moon || lens_flare_family_applies(coned, kind);
}

std::string_view lens_flare_element_label(LensFlareElementKind kind, const LensFlareElementProperty& property) noexcept {
  const std::string_view field = property.field;
  if (field == "variation" && lens_flare_family_applies(jittered, kind)) return "Length Jitter";
  if (kind == Kind::glow && field == "inner_radius") return "Inner Hole";
  if (kind == Kind::glow && field == "inner_softness") return "Hole Softness";
  if (kind == Kind::chroma_fan) {
    if (field == "cone_direction") return "Direction";
    if (field == "cone_spread") return "Spread";
    if (field == "cone_softness") return "Edge Softness";
  }
  if (kind == Kind::lens_orbs) {
    if (field == "size_from") return "Min Size";
    if (field == "size_to") return "Max Size";
    if (field == "radius") return "Scatter Radius";
    if (field == "aspect") return "Scatter Aspect";
    if (field == "axis") return "Scatter Center";
  }
  return property.label;
}

double lens_flare_element_default(LensFlareElementKind kind, const LensFlareElementProperty& property) {
  LensFlareElement element = make_lens_flare_element(kind);
  return element.*property.member;
}

bool lens_flare_property_applies(const LensFlareSettings& settings, std::string_view property) noexcept {
  const bool point = settings.source_mode == LensFlareSourceMode::point;
  const bool spots = settings.source_mode == LensFlareSourceMode::bright_spots;
  if (property == "lens_flare.position_x" || property == "lens_flare.position_y") return point;
  if (property == "lens_flare.offset_x" || property == "lens_flare.offset_y") return !point;
  if (property == "lens_flare.light_object") return settings.source_mode == LensFlareSourceMode::object;
  // Bright Spots (LF-4b): its detection values; the Use Member toggles read a Light
  // Object's members, which spots do not have.
  if (property.starts_with("lens_flare.spot_")) return spots;
  if (property.starts_with("lens_flare.use_member_")) return !spots;
  // Normalize counts the lights on the CPU; Bright Spots are only found on the GPU.
  if (property == "lens_flare.normalize") return !spots;
  // The generator values act with Generated, the image with Image, the surface texture
  // with Library (LF-5).
  const auto dirt = settings.dirt_source;
  if (property == "lens_flare.dirt_image") return dirt == LensFlareDirtSource::image;
  if (property == "lens_flare.dirt_surface" || property.starts_with("lens_flare.surface_"))
    return dirt == LensFlareDirtSource::library;
  if (property.starts_with("lens_flare.dirt_") && property != "lens_flare.dirt_source")
    return dirt == LensFlareDirtSource::generated;
  return true;
}

std::string lens_flare_element_field(const Uuid& element, std::string_view field) {
  return std::string(kLensFlareElementPrefix) + element.text() + "." + std::string(field);
}
std::string lens_flare_ramp_stop_field(const Uuid& element, const Uuid& stop, std::string_view field) {
  return lens_flare_element_field(element, "stop.") + stop.text() + "." + std::string(field);
}
bool lens_flare_element_image_field(std::string_view field) {
  const auto address = parse_lens_flare_element_field(field);
  return address && address->field == "image" && !address->stop && !address->point;
}

std::optional<LensFlareElementAddress> parse_lens_flare_element_field(std::string_view field) {
  if (!field.starts_with(kLensFlareElementPrefix)) return std::nullopt;
  field.remove_prefix(kLensFlareElementPrefix.size());
  const auto dot = field.find('.');
  if (dot == std::string_view::npos || !is_uuid_v7(field.substr(0, dot))) return std::nullopt;
  LensFlareElementAddress address{Uuid{std::string(field.substr(0, dot))}, field.substr(dot + 1), std::nullopt,
                                  std::nullopt, {}};
  // A response curve point: "<curve>.point.<point id>.<coordinate>".
  for (const auto& curve : lens_flare_curves()) {
    if (!address.field.starts_with(curve.field) || !address.field.substr(curve.field.size()).starts_with(".point."))
      continue;
    auto rest = address.field.substr(curve.field.size() + 7);
    const auto end = rest.find('.');
    if (end == std::string_view::npos || !is_uuid_v7(rest.substr(0, end))) return std::nullopt;
    address.point = Uuid{std::string(rest.substr(0, end))};
    address.coordinate = rest.substr(end + 1);
    address.field = curve.field;
    return address;
  }
  constexpr std::string_view stop = "stop.";
  if (address.field.starts_with(stop)) {
    auto rest = address.field.substr(stop.size());
    const auto end = rest.find('.');
    if (end == std::string_view::npos || !is_uuid_v7(rest.substr(0, end))) return std::nullopt;
    address.stop = Uuid{std::string(rest.substr(0, end))};
    address.field = rest.substr(end + 1);
    if (address.field != "offset" && address.field != "color") return std::nullopt;
  }
  return address;
}

std::string lens_flare_curve_point_field(const Uuid& element, std::string_view curve, const Uuid& point,
                                        std::string_view coordinate) {
  return lens_flare_element_field(element, curve) + ".point." + point.text() + "." + std::string(coordinate);
}

std::string lens_flare_occluder_field(const Uuid& slot) {
  return std::string(kLensFlareOccluderPrefix) + slot.text();
}
std::optional<Uuid> parse_lens_flare_occluder_field(std::string_view field) {
  if (!field.starts_with(kLensFlareOccluderPrefix)) return std::nullopt;
  field.remove_prefix(kLensFlareOccluderPrefix.size());
  if (!is_uuid_v7(field)) return std::nullopt;
  return Uuid{std::string(field)};
}

bool valid_lens_flare_occluders(const std::vector<LensFlareOccluder>& occluders) noexcept {
  if (occluders.size() > kLensFlareMaxOccluders) return false;
  std::set<std::string> ids, objects;
  for (const auto& occluder : occluders) {
    if (!is_uuid_v7(occluder.id.text()) || !ids.insert(occluder.id.text()).second) return false;
    if (!occluder.object) continue;
    if (!is_uuid_v7(occluder.object->text()) || !objects.insert(occluder.object->text()).second) return false;
  }
  return true;
}

bool apply_lens_flare_occluders_edit(std::vector<LensFlareOccluder>& occluders, const LensFlareOccludersEdit& edit) {
  auto next = occluders;
  std::erase_if(next, [&](const LensFlareOccluder& occluder) {
    return (occluder.object && std::ranges::find(edit.remove, *occluder.object) != edit.remove.end()) ||
        std::ranges::find(edit.remove_slots, occluder.id) != edit.remove_slots.end();
  });
  for (const auto& object : edit.add)
    if (std::ranges::find(next, std::optional{object}, &LensFlareOccluder::object) == next.end())
      next.push_back({make_uuid_v7(), object});
  if (!valid_lens_flare_occluders(next)) return false;
  occluders = std::move(next);
  return true;
}

bool valid_lens_flare_element(const LensFlareElement& element) noexcept {
  if (!is_uuid_v7(element.id.text()) || std::size_t(element.kind) >= kLensFlareElementKinds ||
      element.name.size() > kLensFlareMaxNameLength || !finite_color(element.color) || !valid_ramp(element.ramp) ||
      !valid_curves(element))
    return false;
  for (const auto& property : element_properties) {
    const double value = element.*property.member;
    if (!std::isfinite(value) || value < property.minimum || value > property.maximum) return false;
  }
  for (const auto& property : element_integers) {
    const auto value = element.*property.member;
    if (value < property.minimum || value > property.maximum) return false;
  }
  if (element.image && !is_uuid_v7(element.image->text())) return false;
  return element.blades == 0 || element.blades >= 3;
}

bool valid_lens_flare(const LensFlareSettings& settings) noexcept {
  if (settings.source_mode > LensFlareSourceMode::bright_spots || settings.show > LensFlareShow::flare_only ||
      settings.dirt_source > LensFlareDirtSource::library || std::size_t(settings.dirt_surface) >= kLensFlareSurfaces ||
      settings.surface_seed < kLensFlareSurfaceSeedMin || settings.surface_seed > kLensFlareSurfaceSeedMax ||
      !std::isfinite(settings.surface_scale) || settings.surface_scale < kLensFlareSurfaceScaleMin ||
      settings.surface_scale > kLensFlareSurfaceScaleMax ||
      settings.flicker_style > LensFlareFlickerStyle::pulse ||
      settings.quality > LensFlareQuality::fast || !finite_color(settings.light_color) ||
      settings.elements.size() > kLensFlareMaxElements) return false;
  for (const auto& property : properties) {
    const double value = settings.*property.member;
    if (!std::isfinite(value) || value < property.minimum || value > property.maximum) return false;
  }
  std::set<std::string> ids;
  for (const auto& element : settings.elements) {
    if (!valid_lens_flare_element(element) || !ids.insert(element.id.text()).second) return false;
    for (const auto& stop : element.ramp)
      if (!ids.insert(stop.id.text()).second) return false;
    for (const auto& curve : lens_flare_curves())
      for (const auto& point : element.*curve.member)
        if (!ids.insert(point.id.text()).second) return false;
  }
  // Groups (LF-2b): unique IDs, valid values, and every membership names one.
  if (settings.groups.size() > kLensFlareMaxGroups) return false;
  for (const auto& group : settings.groups)
    if (!valid_lens_flare_group(group) || !ids.insert(group.id.text()).second) return false;
  return std::ranges::all_of(settings.elements, [&](const LensFlareElement& element) {
    return !element.group || find_lens_flare_group(settings, *element.group);
  });
}

void apply_lens_flare_patch(LensFlareSettings& settings, const LensFlarePatch& patch) {
  if (patch.source_mode) settings.source_mode = *patch.source_mode;
  if (patch.show) settings.show = *patch.show;
  if (patch.dirt_source) settings.dirt_source = *patch.dirt_source;
  if (patch.flicker_style) settings.flicker_style = *patch.flicker_style;
  if (patch.quality) settings.quality = *patch.quality;
  if (patch.dirt_surface) settings.dirt_surface = *patch.dirt_surface;
  if (patch.surface_seed) settings.surface_seed = *patch.surface_seed;
  if (patch.surface_scale) settings.surface_scale = *patch.surface_scale;
  if (patch.use_member_color) settings.use_member_color = *patch.use_member_color;
  if (patch.use_member_opacity) settings.use_member_opacity = *patch.use_member_opacity;
  if (patch.use_member_size) settings.use_member_size = *patch.use_member_size;
  if (patch.normalize) settings.normalize = *patch.normalize;
  for (const auto& property : properties)
    if (const auto& value = patch.*property.patch) settings.*property.member = *value;
  if (patch.light_color) settings.light_color = *patch.light_color;
}

bool apply_lens_flare_element_patch(LensFlareSettings& settings, const LensFlareElementPatch& patch) {
  const auto found = std::ranges::find(settings.elements, patch.element, &LensFlareElement::id);
  if (found == settings.elements.end()) return false;
  auto element = *found;
  if (patch.name) element.name = *patch.name;
  if (patch.enabled) element.enabled = *patch.enabled;
  for (const auto& property : element_properties)
    if (const auto& value = patch.*property.patch) element.*property.member = *value;
  for (const auto& property : element_integers)
    if (const auto& value = patch.*property.patch) element.*property.member = *value;
  if (patch.color) element.color = *patch.color;
  if (patch.ramp) element.ramp = *patch.ramp;
  if (patch.use_aperture) element.use_aperture = *patch.use_aperture;
  if (patch.face_light) element.face_light = *patch.face_light;
  if (patch.image) element.image = *patch.image;
  for (const auto& curve : lens_flare_curves())
    if (const auto& points = patch.*curve.patch) element.*curve.member = *points;
  if (!valid_lens_flare_element(element)) return false;
  *found = std::move(element);
  return true;
}

namespace {
// LF-7: the kinds whose rays had no thickness spread start without one, and the new
// kinds, tuned for a 1920x1080 frame. Lens Orbs are dust discs lit by the light (steep
// like ghosts); a Chroma Fan belongs to the light and fades with the visible fraction.
void apply_lf7_kind_defaults(LensFlareElement& element) {
  auto& e = element;
  switch (e.kind) {
    case Kind::multi_streak:
    case Kind::sparkle:
      e.thickness_jitter = 0;
      break;
    case Kind::lens_orbs:
      e.amount = .45;
      e.count = 14;
      e.seed = 7;
      e.size_from = 16;
      e.size_to = 64;
      e.axis = .75;
      e.radius = 620;
      e.aspect = 1.7;
      e.reach = .6;
      e.edge = .5;
      e.fill = .35;
      e.softness = .55;
      e.chromatic_spread = .3;
      e.variation = .6;
      e.edge_wobble = .15;
      e.use_aperture = true;
      e.color = Color{220, 235, 255, 255};
      e.occlusion_response = 3;
      break;
    case Kind::moon:
      e.axis = 1;
      e.radius = 150;
      e.occlusion_response = 1;
      break;
    case Kind::chroma_fan:
      e.amount = .25;
      e.axis = 1;
      e.length = 620;
      e.taper = .5;
      e.inner_radius = 120;
      e.inner_softness = 100;
      e.cone_direction = 180;
      e.cone_spread = 46;
      e.cone_softness = 14;
      e.rainbow = 1;
      e.occlusion_response = 1;
      break;
    default: break;
  }
}

// LF-2a kinds, tuned for a 1920x1080 frame. Occlusion Response follows the physics:
// internal reflections (Ring, Hoop, Iris, Caustic) are steep like ghosts; aperture
// diffraction (Starburst, Glint) and Sparkle fade with the visible fraction; the
// Shimmer rays belong to the source's glow and fade gently.
void apply_lf2_kind_defaults(LensFlareElement& element) {
  auto& e = element;
  switch (e.kind) {
    case Kind::ring:
      e.amount = .25;
      e.axis = -.35;
      e.radius = 160;
      e.ring_width = 6;
      e.softness = .5;
      e.chromatic_spread = .5;
      e.color = Color{200, 220, 255, 255};
      break;
    case Kind::hoop:
      e.amount = .18;
      e.axis = 0;
      e.radius = 520;
      e.ring_width = 10;
      e.softness = .6;
      e.chromatic_spread = .4;
      e.color = Color{255, 220, 190, 255};
      break;
    case Kind::multi_streak:
      e.amount = .8;
      e.count = 4;
      e.length = 700;
      e.thickness = 2;
      e.taper = .85;
      e.angle = 15;
      e.stretch = 0;
      e.variation = .3;
      e.occlusion_response = 1;
      break;
    case Kind::iris:
      e.amount = .3;
      e.axis = -.45;
      e.radius = 70;
      e.blades = 6;
      e.edge = .45;
      e.fill = .25;
      e.softness = .3;
      e.chromatic_spread = .15;
      e.use_aperture = true;
      e.color = Color{150, 210, 255, 255};
      break;
    case Kind::starburst:
      e.amount = .5;
      e.rays = 64;
      e.length = 380;
      e.thickness = 1.2;
      e.variation = .6;
      e.blades = 6;
      e.use_aperture = true;
      e.color = Color{255, 240, 225, 255};
      e.occlusion_response = 1;
      break;
    case Kind::glint:
      e.amount = .8;
      e.count = 4;
      e.length = 160;
      e.thickness = 1.5;
      e.taper = .9;
      e.core_radius = 4;
      e.occlusion_response = 1;
      break;
    case Kind::sparkle:
      e.amount = .5;
      e.count = 12;
      e.radius = 160;
      e.length = 34;
      e.thickness = 1;
      e.speed = 1.5;
      e.variation = .6;
      e.occlusion_response = 1;
      break;
    case Kind::shimmer:
      e.amount = .35;
      e.rays = 140;
      e.length = 420;
      e.thickness = 1.4;
      e.speed = 1.2;
      e.variation = .7;
      e.color = Color{255, 236, 214, 255};
      e.occlusion_response = .5;
      break;
    case Kind::caustic:
      e.amount = .3;
      e.axis = -.75;
      e.radius = 80;
      e.folds = 3;
      e.depth = .35;
      e.thickness = 2.5;
      e.fill = .15;
      e.softness = .3;
      e.chromatic_spread = .3;
      e.color = Color{255, 210, 160, 255};
      break;
    case Kind::textured:
      // At the light, facing it, steep like the other internal reflections.
      e.amount = .5;
      e.axis = 1;
      e.radius = 220;
      e.chromatic_spread = .1;
      e.color = Color{255, 245, 235, 255};
      e.occlusion_response = 2;
      e.texture = 0;
      break;
    default: break;
  }
  apply_lf7_kind_defaults(element);
}
} // namespace

LensFlareElement make_lens_flare_element(LensFlareElementKind kind) {
  return make_lens_flare_element_with(kind, [] { return make_uuid_v7(); });
}

LensFlareElement make_lens_flare_element_with(LensFlareElementKind kind, const std::function<Uuid()>& next_id) {
  LensFlareElement element;
  element.id = next_id();
  element.kind = kind;
  element.name = std::string(default_name(kind));
  if (kind == LensFlareElementKind::ghost_chain) {
    element.amount = .3;
    element.ramp = {
        GradientStop{next_id(), 0., Color{120, 220, 255, 255}},
        GradientStop{next_id(), .5, Color{160, 255, 170, 255}},
        GradientStop{next_id(), 1., Color{255, 150, 220, 255}}};
  }
  if (kind == LensFlareElementKind::streak) element.amount = .6;
  if (kind == LensFlareElementKind::image_ghost) {
    // Warm, then neutral, then the cool coating: each bounce walks on along this ramp.
    element.ramp = {
        GradientStop{next_id(), 0., Color{255, 178, 110, 255}},
        GradientStop{next_id(), .35, Color{150, 255, 185, 255}},
        GradientStop{next_id(), .7, Color{205, 150, 255, 255}},
        GradientStop{next_id(), 1., Color{125, 205, 255, 255}}};
    element.amount = .8;
    element.count = 5;
    element.seed = 7;
    element.axis_from = -.62;
    element.axis_to = -1.5;
    element.blades = 7;
    element.roundness = .55;
    element.edge = 1.;
    element.fill = .4;
    element.clip = .55;
    element.clip_softness = .6;
    element.side_falloff = .55;
    element.chromatic_spread = .2;
    element.coating_shift = .35;
    element.size_dims = .7;
    element.variation = .6;
    element.veil = .08;
  }
  if (kind == LensFlareElementKind::lens_dirt) {
    element.amount = .5;
    element.chromatic_spread = .35;
  }
  // Occlusion: the glow fades gently, streaks with the visible fraction, ghosts and
  // dirt drop fast once the light starts to disappear.
  element.occlusion_response = kind == LensFlareElementKind::glow ? .5 :
      kind == LensFlareElementKind::streak ? 1. : 3.;
  apply_lf2_kind_defaults(element);
  return element;
}

LensFlareElement duplicate_lens_flare_element(const LensFlareElement& source) {
  auto copy = source;
  copy.id = make_uuid_v7();
  for (auto& stop : copy.ramp) stop.id = make_uuid_v7();
  for (const auto& curve : lens_flare_curves())
    for (auto& point : copy.*curve.member) point.id = make_uuid_v7();
  return copy;
}

LensFlareSettings default_lens_flare() {
  LensFlareSettings settings;
  auto look = lens_flare_look(LensFlareLook::clean_spherical);
  apply_lens_flare_patch(settings, look.look);
  settings.elements = std::move(look.elements);
  return settings;
}

std::optional<LensFlareLook> matching_lens_flare_look(const LensFlareSettings& settings) {
  const auto same_values = [](LensFlareElement a, LensFlareElement b) {
    a.id = b.id;
    if (a.ramp.size() != b.ramp.size()) return false;
    for (std::size_t i = 0; i < a.ramp.size(); ++i) a.ramp[i].id = b.ramp[i].id;
    for (const auto& curve : lens_flare_curves()) {
      auto& points = a.*curve.member;
      const auto& other = b.*curve.member;
      if (points.size() != other.size()) return false;
      for (std::size_t i = 0; i < points.size(); ++i) points[i].id = other[i].id;
    }
    return a == b;
  };
  for (std::size_t i = 0; i < lens_flare_look_names.size(); ++i) {
    const auto look = lens_flare_look(static_cast<LensFlareLook>(i));
    if (look.elements.size() != settings.elements.size()) continue;
    bool same = true;
    for (const auto& property : properties)
      if (const auto& value = look.look.*property.patch; value && settings.*property.member != *value) same = false;
    for (std::size_t e = 0; e < look.elements.size() && same; ++e)
      same = same_values(look.elements[e], settings.elements[e]);
    if (same) return static_cast<LensFlareLook>(i);
  }
  return std::nullopt;
}

std::optional<LensFlareLook> reference_lens_flare_look(const LensFlareSettings& settings) {
  if (const auto exact = matching_lens_flare_look(settings)) return exact;
  for (std::size_t i = 0; i < lens_flare_look_names.size(); ++i) {
    const auto look = lens_flare_look(static_cast<LensFlareLook>(i));
    const bool same = std::ranges::equal(look.elements, settings.elements, [](const auto& a, const auto& b) {
      return a.kind == b.kind && a.name == b.name;
    });
    if (same) return static_cast<LensFlareLook>(i);
  }
  return std::nullopt;
}
} // namespace vecto::core
