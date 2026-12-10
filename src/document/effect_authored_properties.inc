// Included by authored_properties.cpp: an effect's own channels on the style
// definition that owns it, or on the object whose graph holds it as an FX node
// (effect.<effect id>.<field>, graph_effects.hpp): the effect field table
// (effect_animation_fields.inc), scalar noise members (effect.*.noise.<member>),
// ramp stops (effect.*.ramp.stop.*.offset|color|interpolation|midpoint), levels, neighborhood cells and
// the profile points of noise remaps, Organic Flow, Surface Map, Contour Lines,
// Curves, Echo and Bevel & Emboss. Numbers clamp; integers outside their bounds
// and unknown choice names are rejected. Sampled effect stacks bound their levels,
// noise and profiles once every sample applied.
template <class T>
constexpr AnimationValueType effect_member_type() noexcept {
  if constexpr (std::is_enum_v<T> || std::is_same_v<T, std::string>) return AnimationValueType::text;
  else if constexpr (std::is_same_v<T, bool>) return AnimationValueType::boolean;
  else if constexpr (std::is_integral_v<T>) return AnimationValueType::integer;
  else if constexpr (std::is_same_v<T, Color>) return AnimationValueType::color;
  else return AnimationValueType::number;
}

// The effect named by the binding's first id; effects of unknown type carry no channels.
template <class D>
auto* bound_effect_in(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  using Effect = match_const_t<D, EffectEntry>;
  // A serialized record binds its definition's position as the index, checked first.
  auto* definition = [&] {
    if constexpr (std::is_const_v<D>) {
      const auto& definitions = document.appearance.style_definitions();
      if (binding.index < definitions.size() && definitions[binding.index].id == owner)
        return &definitions[binding.index];
    }
    return find_in<StyleDefinitionIntent>(document, owner);
  }();
  // Otherwise an FX node member of one of object `owner`'s graphs (graph_effects.hpp).
  auto* effects = definition ? &definition->effects : effect_list_in(document, owner, binding.ids[0]);
  if (!effects) return static_cast<Effect*>(nullptr);
  const auto found = std::ranges::find(*effects, binding.ids[0], &EffectEntry::id);
  if (found == effects->end() || found->type == EffectType::unknown) return static_cast<Effect*>(nullptr);
  return &*found;
}

// Access(document, binding, owner) gives the channel's storage, or null when the
// owner, its effect or the effect's type does not carry the channel.
template <auto Access>
constexpr AuthoredProperty effect_property(std::string_view id, double minimum, double maximum,
                                           const void* context = nullptr) {
  using T = std::remove_cvref_t<decltype(*Access(std::declval<Document&>(), std::declval<const PropertyBinding&>(),
                                                 std::declval<const Uuid&>()))>;
  AuthoredProperty property{id, effect_member_type<T>()};
  if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
    property.minimum = minimum;
    property.maximum = maximum;
    property.clamp = std::is_floating_point_v<T>;
  }
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* member = Access(document, binding, owner);
    if (!member) return std::nullopt;
    if constexpr (std::is_enum_v<T>) return std::string(effect_animation_enum_name(*member));
    else if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) return static_cast<std::int64_t>(*member);
    else return *member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!Access(std::as_const(document), binding, owner)) return false;
    auto& member = *Access(document, binding, owner);
    if constexpr (std::is_enum_v<T>) {
      const auto parsed = effect_animation_enum_value<T>(std::get<std::string>(value));
      if (!parsed) return false;
      member = *parsed;
    } else if constexpr (std::is_same_v<T, bool>) member = std::get<bool>(value);
    else if constexpr (std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
    else if constexpr (std::is_same_v<T, Color>) member = std::get<Color>(value);
    else if constexpr (std::is_same_v<T, std::string>) member = std::get<std::string>(value);
    else member = static_cast<T>(std::get<double>(value));
    return true;
  };
  property.context = context;
  property.finalize = SampleFinalize::effects;
  return property;
}

// Effect field table entries; ELIGIBLE reads the effect as `e` and these flags.
#define EFFECT_FIELD_FLAGS                                                                              \
  [[maybe_unused]] const bool light =                                                                   \
      effect_category(e.type) == EffectCategory::light_and_shadow && !light_effect_without_shadow(e.type); \
  [[maybe_unused]] const bool adjustment = effect_category(e.type) == EffectCategory::color;            \
  [[maybe_unused]] const bool grain = e.type == EffectType::film_grain;                                 \
  [[maybe_unused]] const bool hsl = e.type == EffectType::hue_saturation_luminance;                     \
  [[maybe_unused]] const bool bcg = e.type == EffectType::brightness_contrast_gamma;
constexpr AuthoredProperty kEffectFieldProperties[]{
#define FIELD(ID, MEMBER, EDIT, ELIGIBLE, LOW, HIGH)                                                   \
  effect_property<[](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {     \
    auto* effect = bound_effect_in(document, binding, owner);                                          \
    using Pointer = decltype(&effect->MEMBER);                                                         \
    if (!effect) return Pointer{};                                                                     \
    const auto& e = *effect;                                                                           \
    EFFECT_FIELD_FLAGS                                                                                 \
    return (ELIGIBLE) ? &effect->MEMBER : Pointer{};                                                   \
  }>("effect.*." ID, LOW, HIGH),
#include "vecto/core/effect_animation_fields.inc"
#undef FIELD
};
#undef EFFECT_FIELD_FLAGS

template <auto Member>
constexpr auto effect_noise_member = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* effect = bound_effect_in(document, binding, owner);
  auto* noise = effect ? effect_noise(*effect) : nullptr;
  using Pointer = decltype(&Member(*noise));
  return noise ? &Member(*noise) : Pointer{};
};
constexpr AuthoredProperty kEffectNoiseProperties[]{
#define NOISE_FIELD(MEMBER, LOW, HIGH)                                                                  \
  effect_property<effect_noise_member<[](auto& noise) noexcept -> auto& { return noise.MEMBER; }>>( \
      "effect.*.noise." #MEMBER, LOW, HIGH),
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
};

// Ramp stops of Contour Lines and of the color-ramp effects, by stop id.
template <auto Member>
constexpr auto effect_ramp_stop = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* effect = bound_effect_in(document, binding, owner);
  using Stops = decltype(&effect->contour.stops);
  using Pointer = decltype(&Member(effect->contour.stops.front()));
  Stops stops = !effect ? nullptr
      : effect->type == EffectType::contour_lines ? &effect->contour.stops
      : uses_effect_color_ramp(effect->type) ? &effect->noise_texture.stops : nullptr;
  if (!stops) return Pointer{};
  const auto found = std::ranges::find(*stops, binding.ids[1], &GradientStop::id);
  return found == stops->end() ? Pointer{} : &Member(*found);
};

template <std::size_t Channel, auto Member>
constexpr auto effect_levels = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* effect = bound_effect_in(document, binding, owner);
  using Pointer = decltype(&Member(effect->levels.channels[Channel]));
  return effect && effect->type == EffectType::levels ? &Member(effect->levels.channels[Channel]) : Pointer{};
};

// Neighborhood cells by index (neighborhood.enabled.# and neighborhood.weights.#).
template <auto Cells>
constexpr auto effect_neighborhood_cell = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* effect = bound_effect_in(document, binding, owner);
  using Pointer = decltype(&Cells(effect->neighborhood)[0]);
  if (!effect || effect->type != EffectType::neighborhood_filter || binding.index >= kNeighborhoodCells) return Pointer{};
  return &Cells(effect->neighborhood)[binding.index];
};

#define EFFECT_MEMBER(MEMBER) [](auto& target) noexcept -> auto& { return target.MEMBER; }
#define EFFECT_LEVELS_CHANNEL(CHANNEL, NAME)                                                                    \
  effect_property<effect_levels<CHANNEL, EFFECT_MEMBER(input_black)>>("effect.*.levels." NAME ".input_black", 0.0, 1.0), \
  effect_property<effect_levels<CHANNEL, EFFECT_MEMBER(input_white)>>("effect.*.levels." NAME ".input_white", 0.0, 1.0), \
  effect_property<effect_levels<CHANNEL, EFFECT_MEMBER(gamma)>>("effect.*.levels." NAME ".gamma", 0.01, 10.0),             \
  effect_property<effect_levels<CHANNEL, EFFECT_MEMBER(output_black)>>("effect.*.levels." NAME ".output_black", 0.0, 1.0), \
  effect_property<effect_levels<CHANNEL, EFFECT_MEMBER(output_white)>>("effect.*.levels." NAME ".output_white", 0.0, 1.0)
constexpr AuthoredProperty kEffectChannelProperties[]{
    effect_property<effect_ramp_stop<EFFECT_MEMBER(offset)>>("effect.*.ramp.stop.*.offset", 0.0, 1.0),
    effect_property<effect_ramp_stop<EFFECT_MEMBER(color)>>("effect.*.ramp.stop.*.color", 0.0, 1.0),
    effect_property<effect_ramp_stop<EFFECT_MEMBER(interpolation)>>("effect.*.ramp.stop.*.interpolation", 0.0, 0.0),
    effect_property<effect_ramp_stop<EFFECT_MEMBER(midpoint)>>("effect.*.ramp.stop.*.midpoint",
        kGradientMidpointMinimum, kGradientMidpointMaximum),
    EFFECT_LEVELS_CHANNEL(0, "master"),
    EFFECT_LEVELS_CHANNEL(1, "red"),
    EFFECT_LEVELS_CHANNEL(2, "green"),
    EFFECT_LEVELS_CHANNEL(3, "blue"),
    EFFECT_LEVELS_CHANNEL(4, "alpha"),
    effect_property<effect_neighborhood_cell<EFFECT_MEMBER(enabled)>>("effect.*.neighborhood.enabled.#", 0.0, 1.0),
    effect_property<effect_neighborhood_cell<EFFECT_MEMBER(weights)>>("effect.*.neighborhood.weights.#", -10000.0, 10000.0),
};
#undef EFFECT_LEVELS_CHANNEL

// Profile points by point id (the binding's second id). Positions exist only on
// interior points, in handles after the first point and out handles before the
// last, where a profile checks them (profile_animation_field_used).
enum class EffectProfileKind : std::uint8_t { noise_remap, organic_source, surface_response, contour_remap, auto_gain_remap, swirl_remap, light_wrap_falloff, distance_falloff, morphology_profile, curves, hsv, echo, bevel };
struct EffectProfile final {
  std::string_view prefix;
  EffectProfileKind kind;
  std::uint8_t channel;
  double minimum, maximum;
  bool checked;
};
constexpr EffectProfile kEffectProfiles[]{
    {"effect.*.swirl.remap.point.*.", EffectProfileKind::swirl_remap, 0, 0., 1., true},
    {"effect.*.light_wrap.falloff.point.*.", EffectProfileKind::light_wrap_falloff, 0, 0., 1., true},
    {"effect.*.distance.falloff.point.*.", EffectProfileKind::distance_falloff, 0, 0., 1., true},
    {"effect.*.morphology.profile.point.*.", EffectProfileKind::morphology_profile, 0, 0., 1., true},
    {"effect.*.auto_gain.remap.point.*.", EffectProfileKind::auto_gain_remap, 0, 0., 1., true},
    {"effect.*.hsv.hue_hue.point.*.", EffectProfileKind::hsv, 0, -1.0, 1.0, true},
    {"effect.*.hsv.hue_saturation.point.*.", EffectProfileKind::hsv, 1, -1.0, 1.0, true},
    {"effect.*.hsv.hue_brightness.point.*.", EffectProfileKind::hsv, 2, -1.0, 1.0, true},
    {"effect.*.hsv.luminance_saturation.point.*.", EffectProfileKind::hsv, 3, -1.0, 1.0, true},
    {"effect.*.hsv.saturation_saturation.point.*.", EffectProfileKind::hsv, 4, -1.0, 1.0, true},
    {"effect.*.hsv.saturation_brightness.point.*.", EffectProfileKind::hsv, 5, -1.0, 1.0, true},
    {"effect.*.noise.remap.point.*.", EffectProfileKind::noise_remap, 0, -1.0, 1.0, false},
    {"effect.*.organic_flow.source_remap.point.*.", EffectProfileKind::organic_source, 0, 0.0, 1.0, true},
    {"effect.*.surface_map.response.point.*.", EffectProfileKind::surface_response, 0, 0.0, 1.0, true},
    {"effect.*.contour.remap.point.*.", EffectProfileKind::contour_remap, 0, 0.0, 1.0, true},
    {"effect.*.curves.master.point.*.", EffectProfileKind::curves, 0, 0.0, 1.0, false},
    {"effect.*.curves.red.point.*.", EffectProfileKind::curves, 1, 0.0, 1.0, false},
    {"effect.*.curves.green.point.*.", EffectProfileKind::curves, 2, 0.0, 1.0, false},
    {"effect.*.curves.blue.point.*.", EffectProfileKind::curves, 3, 0.0, 1.0, false},
    {"effect.*.curves.alpha.point.*.", EffectProfileKind::curves, 4, 0.0, 1.0, false},
    {"effect.*.echo.opacity.point.*.", EffectProfileKind::echo, 0, 0.0, 1.0, true},
    {"effect.*.echo.hue.point.*.", EffectProfileKind::echo, 1, -180.0, 180.0, true},
    {"effect.*.echo.scale.point.*.", EffectProfileKind::echo, 2, 0.0, 2.0, true},
    {"effect.*.bevel.profile.inner.point.*.", EffectProfileKind::bevel, 0, 0.0, 1.0, true},
    {"effect.*.bevel.profile.outer.point.*.", EffectProfileKind::bevel, 1, 0.0, 1.0, true},
    {"effect.*.bevel.profile.gloss.point.*.", EffectProfileKind::bevel, 2, 0.0, 1.0, true},
};

template <class Effect>
auto* effect_profile_points(Effect& effect, const EffectProfile& profile) noexcept {
  using Points = match_const_t<Effect, std::vector<SplineProfilePoint>>;
  const auto when = [](bool present, auto* points) { return present ? points : static_cast<Points*>(nullptr); };
  switch (profile.kind) {
    case EffectProfileKind::noise_remap: {
      auto* noise = effect_noise(effect);
      return noise ? &noise->remap : static_cast<Points*>(nullptr);
    }
    case EffectProfileKind::organic_source:
      return when(effect.type == EffectType::organic_flow, &effect.organic_flow.source_remap);
    case EffectProfileKind::surface_response:
      return when(effect.type == EffectType::surface_map, &effect.surface_map.response);
    case EffectProfileKind::contour_remap: return when(effect.type == EffectType::contour_lines, &effect.contour.remap);
    case EffectProfileKind::auto_gain_remap: return when(effect.type == EffectType::auto_gain, &effect.auto_gain.remap);
    case EffectProfileKind::swirl_remap: return when(effect.type == EffectType::swirl, &effect.swirl.remap);
    case EffectProfileKind::light_wrap_falloff: return when(effect.type == EffectType::light_wrap, &effect.light_wrap.falloff);
    case EffectProfileKind::distance_falloff: return when(effect.type == EffectType::distance, &effect.distance.falloff);
    case EffectProfileKind::morphology_profile:
      return when(effect.type == EffectType::erode_dilate, &effect.morphology.profile);
    case EffectProfileKind::curves: return when(effect.type == EffectType::curves, &effect.curves.channels[profile.channel]);
    case EffectProfileKind::hsv: return when(effect.type == EffectType::hsv_curves, &effect.hsv.curves[profile.channel]);
    case EffectProfileKind::echo: return when(effect.type == EffectType::echo, &effect.echo_profiles[profile.channel]);
    case EffectProfileKind::bevel:
      return when(effect.type == EffectType::bevel_emboss, &effect.bevel_profiles[profile.channel]);
  }
  return static_cast<Points*>(nullptr);
}

enum class ProfileSpan : std::uint8_t { every, interior, after_first, before_last };
constexpr ProfileSpan profile_span(std::string_view coordinate) noexcept {
  if (coordinate == "position") return ProfileSpan::interior;
  if (coordinate.starts_with("in.")) return ProfileSpan::after_first;
  if (coordinate.starts_with("out.")) return ProfileSpan::before_last;
  return ProfileSpan::every;
}
template <ProfileSpan Span, auto Member>
constexpr auto effect_profile_point = [](auto& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  const auto& profile = *static_cast<const EffectProfile*>(binding.property->context);
  auto* effect = bound_effect_in(document, binding, owner);
  auto* points = effect ? effect_profile_points(*effect, profile) : nullptr;
  using Pointer = decltype(&Member(points->front()));
  if (!points) return Pointer{};
  const auto found = std::ranges::find(*points, binding.ids[1], &SplineProfilePoint::id);
  if (found == points->end()) return Pointer{};
  const auto index = static_cast<std::size_t>(found - points->begin());
  if (profile.kind == EffectProfileKind::hsv &&
      !hsv_curve_field_used(profile.channel, binding.property->id.substr(profile.prefix.size()), index, points->size()))
    return Pointer{};
  const bool used = !profile.checked || Span == ProfileSpan::every ||
      (Span == ProfileSpan::interior && index > 0 && index + 1 < points->size()) ||
      (Span == ProfileSpan::after_first && index > 0) || (Span == ProfileSpan::before_last && index + 1 < points->size());
  return used ? &Member(*found) : Pointer{};
};

// Every coordinate of every effect profile; ids live as long as the index.
void append_effect_profile_properties(std::vector<AuthoredProperty>& result) {
  static std::deque<std::string> ids;
  for (const auto& profile : kEffectProfiles) {
    const double minimum = profile.minimum, maximum = profile.maximum, handle_extent = maximum - minimum;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH)                                                                     \
    result.push_back(effect_property<effect_profile_point<profile_span(ID), EFFECT_MEMBER(MEMBER)>>(              \
        ids.emplace_back(std::string(profile.prefix) + ID), LOW, HIGH, &profile));
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
  }
}
#undef EFFECT_MEMBER
