// Included by authored_properties.cpp: scalar noise members of Fields, Effector
// shaders, Noise deformers and Flow Trails (scalar_noise.<member>) and of Physics
// Forces (physics.force.noise.<member>). Members come from noise_animation_fields.inc.
// Numbers clamp to their bounds; integers outside them and unknown choice names are
// rejected. Sampled owners normalize their noise once every sample applied.
template <class T>
constexpr AnimationValueType noise_member_type() noexcept {
  if constexpr (std::is_enum_v<T>) return AnimationValueType::text;
  else if constexpr (std::is_same_v<T, bool>) return AnimationValueType::boolean;
  else if constexpr (std::is_integral_v<T>) return AnimationValueType::integer;
  else return AnimationValueType::number;
}
// Target(document, owner) gives the owner's noise settings or null.
template <auto Target, auto Member>
constexpr AuthoredProperty noise_property(std::string_view id, double low, double high) {
  using T = std::remove_cvref_t<decltype(Member(std::declval<ScalarNoiseSettings&>()))>;
  AuthoredProperty property{id, noise_member_type<T>()};
  if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
    property.minimum = low;
    property.maximum = high;
    property.clamp = std::is_floating_point_v<T>;
  }
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* noise = Target(document, owner);
    if (!noise) return std::nullopt;
    return noise_animation_value(Member(*noise));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* noise = Target(document, owner);
    if (!noise) return false;
    auto& member = Member(*noise);
    if constexpr (std::is_enum_v<T>) {
      const auto parsed = noise_animation_enum_value<T>(std::get<std::string>(value));
      if (!parsed) return false;
      member = *parsed;
    } else if constexpr (std::is_same_v<T, bool>) member = std::get<bool>(value);
    else if constexpr (std::is_integral_v<T>) member = static_cast<T>(std::get<std::int64_t>(value));
    else member = std::get<double>(value);
    return true;
  };
  property.finalize = SampleFinalize::noise;
  return property;
}

constexpr auto node_noise = [](auto& document, const Uuid& owner) noexcept {
  return node_noise_animation_target_in(document, owner);
};
constexpr auto force_noise = [](auto& document, const Uuid& owner) noexcept {
  auto* force = find_in<PhysicsForceIntent>(document, owner);
  return force ? &force->noise : nullptr;
};

#define NOISE_MEMBER(MEMBER) [](auto& noise) noexcept -> auto& { return noise.MEMBER; }
constexpr AuthoredProperty kNodeNoiseMembers[]{
#define NOISE_FIELD(MEMBER, LOW, HIGH) \
  noise_property<node_noise, NOISE_MEMBER(MEMBER)>("scalar_noise." #MEMBER, LOW, HIGH),
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
};
// Inspector paths of the primary signal's cellular and Gabor members.
constexpr std::pair<std::string_view, std::string_view> kNodeNoiseAliases[]{
    {"scalar_noise.cellular.output", "scalar_noise.cellular_output"},
    {"scalar_noise.cellular.metric", "scalar_noise.cellular_metric"},
    {"scalar_noise.cellular.minkowski", "scalar_noise.minkowski_exponent"},
    {"scalar_noise.cellular.smoothness", "scalar_noise.cellular_smoothness"},
    {"scalar_noise.gabor.bandwidth", "scalar_noise.gabor_bandwidth"},
    {"scalar_noise.gabor.frequency", "scalar_noise.gabor_frequency"},
    {"scalar_noise.gabor.anisotropy", "scalar_noise.gabor_anisotropy"},
    {"scalar_noise.gabor.angle", "scalar_noise.gabor_angle"},
};
constexpr auto kNodeNoiseAliasProperties = [] {
  std::array<AuthoredProperty, std::size(kNodeNoiseAliases)> result{};
  for (std::size_t i = 0; i < result.size(); ++i) {
    result[i] = *std::ranges::find(kNodeNoiseMembers, kNodeNoiseAliases[i].second, &AuthoredProperty::id);
    result[i].id = kNodeNoiseAliases[i].first;
  }
  return result;
}();
constexpr AuthoredProperty kForceNoiseMembers[]{
#define NOISE_FIELD(MEMBER, LOW, HIGH) \
  noise_property<force_noise, NOISE_MEMBER(MEMBER)>("physics.force.noise." #MEMBER, LOW, HIGH),
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
};
#undef NOISE_MEMBER
// A force's W and speed are force channels (physics.force.w and evolution_rate);
// turbulence always uses W. Forces never repeat with a Pattern tile.
constexpr bool force_noise_channel(const AuthoredProperty& property) noexcept {
  const auto field = property.id.substr(kForceNoisePrefix.size());
  return field != "w" && field != "speed" && field != "use_w" && field != "seamless";
}
constexpr auto kForceNoiseProperties = [] {
  std::array<AuthoredProperty, std::ranges::count_if(kForceNoiseMembers, force_noise_channel)> result{};
  std::ranges::copy_if(kForceNoiseMembers, result.begin(), force_noise_channel);
  return result;
}();
