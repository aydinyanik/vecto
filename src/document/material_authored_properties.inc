// Included by authored_properties.cpp: the materials of appearance entries, by
// entry id (appearance.entry.<entry id>.…): Fill material fields of fill entries
// (material.<field>, material_animation_fields.inc), path-length material fields
// of strokes (path_material.<field>), the entry's scalar noise members and remap
// points (noise.<member>, noise.remap.point.*.<coordinate>), gradient and path
// gradient stops (stop.*.offset|color|interpolation|midpoint, path_stop.* the same) and freeform
// points (freeform.*.u|v|opacity|color). Material numbers accept any finite value
// except the index fields, which reject values outside their bounds; a sampled
// zero or negative distance or SDF scale is held at its positive minimum. Noise,
// stop and freeform numbers clamp; noise integers outside their bounds and unknown
// choice names are rejected. Samples sync the legacy base entry and sort ramps.
template <class T>
constexpr bool material_noise_enum = std::is_same_v<T, ScalarNoiseFamily> || std::is_same_v<T, ScalarNoiseMapping> ||
    std::is_same_v<T, ScalarNoiseCellularOutput> || std::is_same_v<T, ScalarNoiseCellularMetric>;
template <class T>
std::string_view material_enum_name(T value) {
  if constexpr (material_noise_enum<T>) return noise_animation_enum_name(value);
  else return material_animation_enum_name(value);
}
template <class T>
std::optional<T> material_enum_value(std::string_view name) {
  if constexpr (material_noise_enum<T>) return noise_animation_enum_value<T>(name);
  else return material_animation_enum_value<T>(name);
}

// The entry named by the binding's first id.
template <class D>
auto* bound_entry_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entries = color_entries_of(document, owner, binding.index, &binding.ids[0]);
  using Entry = std::remove_reference_t<decltype(entries->front())>;
  if (!entries) return static_cast<Entry*>(nullptr);
  const auto found = std::ranges::find(*entries, binding.ids[0], &AppearanceEntry::id);
  return found == entries->end() ? static_cast<Entry*>(nullptr) : &*found;
}

// Access(document, binding, owner) gives the channel's storage, or null when the
// owner or its entry does not carry the channel. Numbers outside the bounds clamp
// when `clamp`; integers and other numbers outside them are rejected. A positive
// Floor holds sampled zero or negative numbers at Floor.
template <auto Access, double Floor = 0.0>
constexpr AuthoredProperty material_property(std::string_view id, double minimum, double maximum, bool clamp) {
  using T = std::remove_cvref_t<decltype(*Access(std::declval<Document&>(), std::declval<const PropertyBinding&>(),
                                                 std::declval<const Uuid&>()))>;
  AuthoredProperty property{id, effect_member_type<T>()};
  if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
    property.minimum = minimum;
    property.maximum = maximum;
    property.clamp = clamp && std::is_floating_point_v<T>;
  }
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* member = Access(document, binding, owner);
    if (!member) return std::nullopt;
    if constexpr (std::is_enum_v<T>) return std::string(material_enum_name(*member));
    else if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) return static_cast<std::int64_t>(*member);
    else return *member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!Access(std::as_const(document), binding, owner)) return false;
    auto& member = *Access(document, binding, owner);
    if constexpr (std::is_enum_v<T>) {
      const auto parsed = material_enum_value<T>(std::get<std::string>(value));
      if (!parsed) return false;
      member = *parsed;
      // The Fill material type keeps its serialized discriminator in step.
      if constexpr (std::is_same_v<T, FillMaterialType>) {
        auto& material = bound_entry_in(document, binding, owner)->material;
        material.type_discriminator = std::string(fill_material_type_name(material.type));
      }
    } else if constexpr (std::is_same_v<T, bool>) member = std::get<bool>(value);
    else if constexpr (std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
    else if constexpr (std::is_same_v<T, Color>) member = std::get<Color>(value);
    else {
      const auto number = std::get<double>(value);
      member = static_cast<T>(Floor > 0.0 && number <= 0.0 ? Floor : number);
    }
    return true;
  };
  property.finalize = SampleFinalize::appearance;
  return property;
}

// Coordinate mapping and SDF fields stay addressable while dormant: a sampled
// type can activate either without replacing authored companions.
template <auto Member>
constexpr auto fill_material_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  using Pointer = decltype(&Member(entry->material));
  return entry && entry->kind == AppearanceEntryKind::fill && entry->material.type != FillMaterialType::unknown
      ? &Member(entry->material) : Pointer{};
};
// Unknown path materials keep only `enabled` addressable; a mode track can
// activate latent coefficients in the same frame regardless of track order.
template <auto Member, bool Enabled>
constexpr auto path_material_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  auto* material = entry && entry->kind == AppearanceEntryKind::stroke && entry->path_length_material
      ? &*entry->path_length_material : nullptr;
  using Pointer = decltype(&Member(*material));
  return material && (Enabled || material->kind != PathLengthMaterialKind::unknown) ? &Member(*material) : Pointer{};
};

// A path-length stroke material's noise, else a Fill material's canonical noise
// unless it is unknown or a legacy Perlin/Worley material.
template <class Entry>
auto* entry_noise(Entry& entry) noexcept {
  using Pointer = decltype(&entry.material.noise);
  if (entry.kind == AppearanceEntryKind::stroke && entry.path_length_material &&
      entry.path_length_material->kind == PathLengthMaterialKind::path_length)
    return &entry.path_length_material->noise;
  if (entry.kind == AppearanceEntryKind::fill && entry.material.type != FillMaterialType::unknown &&
      entry.material.type != FillMaterialType::perlin_fbm && entry.material.type != FillMaterialType::worley)
    return &entry.material.noise;
  return Pointer{};
}
template <auto Member>
constexpr auto entry_noise_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  auto* noise = entry ? entry_noise(*entry) : nullptr;
  using Pointer = decltype(&Member(*noise));
  return noise ? &Member(*noise) : Pointer{};
};
// Remap points by point id (the binding's second id).
template <auto Member>
constexpr auto entry_noise_remap_point = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  auto* noise = entry ? entry_noise(*entry) : nullptr;
  using Pointer = decltype(&Member(noise->remap.front()));
  if (!noise) return Pointer{};
  const auto found = std::ranges::find(noise->remap, binding.ids[1], &SplineProfilePoint::id);
  return found == noise->remap.end() ? Pointer{} : &Member(*found);
};

// Gradient stops of any entry, or path gradient stops of an entry with a
// path-length material, by stop id.
template <bool Path, auto Member>
constexpr auto entry_stop = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  using Pointer = decltype(&Member(entry->material.stops.front()));
  auto* stops = !entry ? nullptr
      : !Path ? &entry->material.stops
      : entry->path_length_material ? &entry->path_length_material->stops : nullptr;
  if (!stops) return Pointer{};
  const auto found = std::ranges::find(*stops, binding.ids[1], &GradientStop::id);
  return found == stops->end() ? Pointer{} : &Member(*found);
};
// Freeform gradient points of any entry, by point id.
template <auto Member>
constexpr auto entry_freeform_point = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  using Pointer = decltype(&Member(entry->material.freeform_points.front()));
  if (!entry) return Pointer{};
  auto& points = entry->material.freeform_points;
  const auto found = std::ranges::find(points, binding.ids[1], &FreeformGradientPoint::id);
  return found == points.end() ? Pointer{} : &Member(*found);
};

#define MATERIAL_MEMBER(MEMBER) [](auto& target) noexcept -> auto& { return target.MEMBER; }
// Index fields reject out-of-range values; other numbers repair only a crossing
// into zero or below where the minimum is positive.
#define MATERIAL_FIELD_PROPERTY(PREFIX, ACCESS, ID, LOW, HIGH)                                       \
  std::string_view(ID).starts_with("index_")                                                        \
      ? material_property<ACCESS>(PREFIX ID, LOW, HIGH, false)                                     \
      : material_property<ACCESS, (double(LOW) > 0.0 ? double(LOW) : 0.0)>(PREFIX ID, std::numeric_limits<double>::lowest(), \
                                                                     std::numeric_limits<double>::max(), false),
constexpr AuthoredProperty kMaterialFieldProperties[]{
#define FIELD(ID, MEMBER, PRESENT, VALUE, LOW, HIGH, SDF) \
  MATERIAL_FIELD_PROPERTY("appearance.entry.*.material.", fill_material_member<MATERIAL_MEMBER(MEMBER)>, ID, LOW, HIGH)
#include "vecto/core/material_animation_fields.inc"
#undef FIELD
#define FIELD(ID, MEMBER, PRESENT, VALUE, LOW, HIGH, SDF)                                                \
  MATERIAL_FIELD_PROPERTY("appearance.entry.*.path_material.",                                           \
                          (path_material_member<MATERIAL_MEMBER(MEMBER), std::string_view(ID) == "enabled">), \
                          ID, LOW, HIGH)
#include "vecto/core/path_material_animation_fields.inc"
#undef FIELD
};
#undef MATERIAL_FIELD_PROPERTY

constexpr AuthoredProperty kMaterialNoiseProperties[]{
#define NOISE_FIELD(MEMBER, LOW, HIGH)                                                                  \
  material_property<entry_noise_member<MATERIAL_MEMBER(MEMBER)>>("appearance.entry.*.noise." #MEMBER, LOW, HIGH, \
                                                                 true),
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
};

constexpr auto kMaterialPointProperties = [] {
  // Noise remaps span -1..1 (visit_noise_profile_field).
  constexpr double minimum = -1.0, maximum = 1.0, handle_extent = maximum - minimum;
  return std::array{
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH)                                                          \
  material_property<entry_noise_remap_point<MATERIAL_MEMBER(MEMBER)>>("appearance.entry.*.noise.remap.point.*." ID, \
                                                                      LOW, HIGH, true),
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
      material_property<entry_stop<false, MATERIAL_MEMBER(offset)>>("appearance.entry.*.stop.*.offset", 0.0, 1.0, true),
      material_property<entry_stop<false, MATERIAL_MEMBER(color)>>("appearance.entry.*.stop.*.color", 0.0, 1.0, true),
      material_property<entry_stop<false, MATERIAL_MEMBER(interpolation)>>("appearance.entry.*.stop.*.interpolation",
                                                                           0.0, 0.0, false),
      material_property<entry_stop<false, MATERIAL_MEMBER(midpoint)>>("appearance.entry.*.stop.*.midpoint",
          kGradientMidpointMinimum, kGradientMidpointMaximum, true),
      material_property<entry_stop<true, MATERIAL_MEMBER(offset)>>("appearance.entry.*.path_stop.*.offset", 0.0, 1.0, true),
      material_property<entry_stop<true, MATERIAL_MEMBER(color)>>("appearance.entry.*.path_stop.*.color", 0.0, 1.0, true),
      material_property<entry_stop<true, MATERIAL_MEMBER(interpolation)>>("appearance.entry.*.path_stop.*.interpolation",
                                                                          0.0, 0.0, false),
      material_property<entry_stop<true, MATERIAL_MEMBER(midpoint)>>("appearance.entry.*.path_stop.*.midpoint",
          kGradientMidpointMinimum, kGradientMidpointMaximum, true),
      material_property<entry_freeform_point<MATERIAL_MEMBER(uv.x)>>("appearance.entry.*.freeform.*.u", 0.0, 1.0, true),
      material_property<entry_freeform_point<MATERIAL_MEMBER(uv.y)>>("appearance.entry.*.freeform.*.v", 0.0, 1.0, true),
      material_property<entry_freeform_point<MATERIAL_MEMBER(opacity)>>("appearance.entry.*.freeform.*.opacity", 0.0, 1.0, true),
      material_property<entry_freeform_point<MATERIAL_MEMBER(color)>>("appearance.entry.*.freeform.*.color", 0.0, 1.0, true),
  };
}();
#undef MATERIAL_MEMBER
