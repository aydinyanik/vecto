// Included by authored_properties.cpp: the stroke settings and compositing of
// appearance entries, by entry id (appearance.entry.<entry id>.…): stroke fields
// (stroke.<field>, stroke_animation_fields.inc with the brush fields), the stroke
// brush's components (stroke.brush.mapping.<channel>.<field>, texture layers by id
// stroke.brush.texture.*.<field> and the Dual Brush grain
// stroke.brush.dual.texture.<field>; wet media and pen input are not animated),
// dash lengths (dash.*.length), width profile points (width.point.*.<field>) and
// compositing (compositing.enabled|opacity|blend_mode, any entry kind). Stroke
// field, dash, width and opacity numbers clamp; brush component numbers, integers
// outside their bounds and unknown choice names are rejected. Samples sync the
// legacy base entry and sort ramps and width profiles.
template <class T>
std::string_view stroke_enum_name(T value) {
  if constexpr (std::is_same_v<T, BlendMode>) return blend_mode_name(value);
  else return stroke_animation_mode_name(value);
}
template <class T>
std::optional<T> stroke_enum_value(std::string_view name) {
  if constexpr (std::is_same_v<T, BlendMode>) {
    const auto mode = parse_blend_mode(name);
    return mode && is_public_blend_mode(*mode) ? mode : std::nullopt;
  } else {
    return stroke_animation_mode<T>(name);
  }
}

// Access(document, binding, owner) gives the channel's storage, or null when the
// owner or its entry does not carry the channel. Numbers outside the bounds clamp
// when `clamp`; integers and other numbers outside them are rejected.
template <auto Access>
constexpr AuthoredProperty stroke_property(std::string_view id, double minimum, double maximum, bool clamp,
                                           const void* context = nullptr) {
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
    if constexpr (std::is_enum_v<T>) return std::string(stroke_enum_name(*member));
    else if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) return static_cast<std::int64_t>(*member);
    else if constexpr (std::is_floating_point_v<T>) return static_cast<double>(*member);
    else return *member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!Access(std::as_const(document), binding, owner)) return false;
    auto& member = *Access(document, binding, owner);
    if constexpr (std::is_enum_v<T>) {
      const auto parsed = stroke_enum_value<T>(std::get<std::string>(value));
      if (!parsed) return false;
      member = *parsed;
    } else if constexpr (std::is_same_v<T, bool>) member = std::get<bool>(value);
    else if constexpr (std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
    else member = static_cast<T>(std::get<double>(value));
    return true;
  };
  property.context = context;
  property.finalize = SampleFinalize::appearance;
  return property;
}

#define STROKE_MEMBER(MEMBER) [](auto& target) noexcept -> auto& { return target.MEMBER; }

// The binding's entry when it is a stroke (entries are found by id as in
// bound_entry_in, material_authored_properties.inc).
template <class D>
auto* bound_stroke_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  return entry && entry->kind == AppearanceEntryKind::stroke ? entry : decltype(entry){};
}
template <auto Member>
constexpr auto stroke_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_stroke_in(document, binding, owner);
  using Pointer = decltype(&Member(*entry));
  return entry ? &Member(*entry) : Pointer{};
};
// Dash parts and width knots by id (the binding's second id).
constexpr auto stroke_dash_length = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_stroke_in(document, binding, owner);
  using Pointer = decltype(&entry->dash_pattern.front().length);
  if (!entry) return Pointer{};
  const auto found = std::ranges::find(entry->dash_pattern, binding.ids[1], &StrokeDashPart::id);
  return found == entry->dash_pattern.end() ? Pointer{} : &found->length;
};
template <auto Member>
constexpr auto stroke_width_point = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_stroke_in(document, binding, owner);
  using Pointer = decltype(&Member(entry->stroke_width_profile.front()));
  if (!entry) return Pointer{};
  const auto found = std::ranges::find(entry->stroke_width_profile, binding.ids[1], &StrokeWidthKnot::id);
  return found == entry->stroke_width_profile.end() ? Pointer{} : &Member(*found);
};
// Compositing applies to every entry kind.
template <auto Member>
constexpr auto entry_compositing = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_entry_in(document, binding, owner);
  using Pointer = decltype(&Member(*entry));
  return entry ? &Member(*entry) : Pointer{};
};

constexpr auto kStrokeProperties = [] {
  constexpr auto largest = std::numeric_limits<double>::max();
  return std::array{
#define STROKE_FIELD(MEMBER, LOW, HIGH)                                                                            \
  stroke_property<stroke_member<STROKE_MEMBER(MEMBER)>>("appearance.entry.*.stroke." #MEMBER, double(LOW), double(HIGH), \
                                                        true),
#include "vecto/core/stroke_animation_fields.inc"
#undef STROKE_FIELD
      stroke_property<stroke_dash_length>("appearance.entry.*.dash.*.length", kMinimumAnimatedDashLength, largest, true),
#define WIDTH_FIELD(MEMBER, LOW, HIGH)                                                                    \
  stroke_property<stroke_width_point<STROKE_MEMBER(MEMBER)>>("appearance.entry.*.width.point.*." #MEMBER, \
                                                             double(LOW), double(HIGH), true),
#include "vecto/core/stroke_width_animation_fields.inc"
#undef WIDTH_FIELD
#define APPEARANCE_FIELD(MEMBER, LOW, HIGH)                                                                \
  stroke_property<entry_compositing<STROKE_MEMBER(MEMBER)>>("appearance.entry.*.compositing." #MEMBER,     \
                                                            double(LOW), double(HIGH), true),
#include "vecto/core/appearance_compositing_animation_fields.inc"
#undef APPEARANCE_FIELD
  };
}();

// Brush components. Mappings belong to a brush channel (context: its name in
// brush_channels), or to a mapped parameter of a texture layer or the Dual Brush
// grain (context: its BrushLayerParameter).
enum class BrushMappingOwner : std::uint8_t { channel, texture, dual };
struct BrushLayerParameter final {
  std::string_view id;
  BrushParameter BrushTextureLayer::* member{};
  double minimum{}, maximum{};
};
constexpr BrushLayerParameter kBrushLayerParameters[]{
#define BRUSH_LAYER_FIELD(ID, MEMBER, LOW, HIGH)
#define BRUSH_LAYER_PARAMETER(ID, MEMBER, LOW, HIGH) {ID, &BrushTextureLayer::MEMBER, LOW, HIGH},
#include "vecto/core/brush_texture_layer_fields.inc"
#undef BRUSH_LAYER_PARAMETER
#undef BRUSH_LAYER_FIELD
};

// A texture layer by id (the binding's second id), or the Dual Brush grain.
template <bool Dual, class D>
auto* bound_brush_layer_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* entry = bound_stroke_in(document, binding, owner);
  using Pointer = decltype(&brush_behavior_of(*entry).dual_texture);
  if (!entry) return Pointer{};
  auto& behavior = brush_behavior_of(*entry);
  if constexpr (Dual) {
    return &behavior.dual_texture;
  } else {
    const auto found = std::ranges::find(behavior.textures, binding.ids[1], &BrushTextureLayer::id);
    return found == behavior.textures.end() ? Pointer{} : &*found;
  }
}
template <BrushMappingOwner Kind, class D>
auto* bound_brush_mapping_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  if constexpr (Kind == BrushMappingOwner::channel) {
    auto* entry = bound_stroke_in(document, binding, owner);
    using Pointer = decltype(&brush_behavior_of(*entry).mappings.front());
    const auto channel = static_cast<const std::string_view*>(binding.property->context) - brush_channels.data();
    return entry ? &brush_behavior_of(*entry).mappings[static_cast<std::size_t>(channel)] : Pointer{};
  } else {
    const auto& parameter = *static_cast<const BrushLayerParameter*>(binding.property->context);
    auto* layer = bound_brush_layer_in<Kind == BrushMappingOwner::dual>(document, binding, owner);
    using Pointer = decltype(&(layer->*parameter.member).mapping);
    return layer ? &(layer->*parameter.member).mapping : Pointer{};
  }
}
template <BrushMappingOwner Kind, auto Member>
constexpr auto brush_mapping_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* mapping = bound_brush_mapping_in<Kind>(document, binding, owner);
  using Pointer = decltype(&Member(*mapping));
  return mapping ? &Member(*mapping) : Pointer{};
};
// Curve points by point id, the binding's last id.
template <BrushMappingOwner Kind, auto Member>
constexpr auto brush_curve_point = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* mapping = bound_brush_mapping_in<Kind>(document, binding, owner);
  using Pointer = decltype(&Member(mapping->curve.front()));
  if (!mapping) return Pointer{};
  const auto& id = binding.ids[Kind == BrushMappingOwner::texture ? 2 : 1];
  const auto found = std::ranges::find(mapping->curve, id, &SplineProfilePoint::id);
  return found == mapping->curve.end() ? Pointer{} : &Member(*found);
};
template <bool Dual, auto Member>
constexpr auto brush_layer_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* layer = bound_brush_layer_in<Dual>(document, binding, owner);
  using Pointer = decltype(&Member(*layer));
  return layer ? &Member(*layer) : Pointer{};
};
template <bool Dual>
constexpr auto brush_layer_value = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  const auto& parameter = *static_cast<const BrushLayerParameter*>(binding.property->context);
  auto* layer = bound_brush_layer_in<Dual>(document, binding, owner);
  using Pointer = decltype(&(layer->*parameter.member).value);
  return layer ? &(layer->*parameter.member).value : Pointer{};
};

// One mapping's fields, noise signals and curve points under `prefix`.
template <BrushMappingOwner Kind>
void append_brush_mapping_properties(std::vector<AuthoredProperty>& result, std::deque<std::string>& ids,
                                     const std::string& prefix, const void* context) {
#define BRUSH_MAPPING_PROPERTY(ID, ACCESS, LOW, HIGH) \
  result.push_back(stroke_property<ACCESS>(ids.emplace_back(prefix + ID), LOW, HIGH, false, context));
#define BRUSH_MAPPING_FIELD(ID, MEMBER, LOW, HIGH) \
  BRUSH_MAPPING_PROPERTY(ID, (brush_mapping_member<Kind, STROKE_MEMBER(MEMBER)>), LOW, HIGH)
#include "vecto/core/brush_mapping_fields.inc"
#undef BRUSH_MAPPING_FIELD
#define NOISE_FIELD(MEMBER, LOW, HIGH)                                                                      \
  BRUSH_MAPPING_PROPERTY("noise." #MEMBER, (brush_mapping_member<Kind, STROKE_MEMBER(noise.MEMBER)>),       \
                         double(LOW), double(HIGH))                                                         \
  BRUSH_MAPPING_PROPERTY("variation_noise." #MEMBER,                                                        \
                         (brush_mapping_member<Kind, STROKE_MEMBER(variation_noise.MEMBER)>), double(LOW), \
                         double(HIGH))
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  // Curve points span 0..1 (visit_profile_animation_field's defaults).
  constexpr double minimum = 0.0, maximum = 1.0, handle_extent = maximum - minimum;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) \
  BRUSH_MAPPING_PROPERTY("curve.point.*." ID, (brush_curve_point<Kind, STROKE_MEMBER(MEMBER)>), LOW, HIGH)
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
#undef BRUSH_MAPPING_PROPERTY
}
// A texture layer's (or the Dual Brush grain's) fields and mapped parameters.
template <bool Dual>
void append_brush_layer_properties(std::vector<AuthoredProperty>& result, std::deque<std::string>& ids,
                                   const std::string& prefix) {
#define BRUSH_LAYER_FIELD(ID, MEMBER, LOW, HIGH)                                                                    \
  result.push_back(stroke_property<brush_layer_member<Dual, STROKE_MEMBER(MEMBER)>>(ids.emplace_back(prefix + ID), \
                                                                                   LOW, HIGH, false));
#define BRUSH_LAYER_PARAMETER(ID, MEMBER, LOW, HIGH)
#include "vecto/core/brush_texture_layer_fields.inc"
#undef BRUSH_LAYER_PARAMETER
#undef BRUSH_LAYER_FIELD
  constexpr auto kind = Dual ? BrushMappingOwner::dual : BrushMappingOwner::texture;
  for (const auto& parameter : kBrushLayerParameters) {
    const auto base = prefix + std::string(parameter.id) + '.';
    result.push_back(stroke_property<brush_layer_value<Dual>>(ids.emplace_back(base + "value"), parameter.minimum,
                                                              parameter.maximum, false, &parameter));
    append_brush_mapping_properties<kind>(result, ids, base, &parameter);
  }
}
void append_stroke_brush_properties(std::vector<AuthoredProperty>& result) {
  static std::deque<std::string> ids;
  for (const auto& channel : brush_channels)
    append_brush_mapping_properties<BrushMappingOwner::channel>(
        result, ids, "appearance.entry.*.stroke.brush.mapping." + std::string(channel) + '.', &channel);
  append_brush_layer_properties<false>(result, ids, "appearance.entry.*.stroke.brush.texture.*.");
  append_brush_layer_properties<true>(result, ids, "appearance.entry.*.stroke.brush.dual.texture.");
}
#undef STROKE_MEMBER
