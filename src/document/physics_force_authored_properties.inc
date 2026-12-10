// Included by authored_properties.cpp: Physics Force channels. The numbers of
// kForceProperties clamp to their ranges, and the magnitude also to its kind's;
// a sampled kind applies before the other channels and clamps the magnitude to
// the new kind. Target settings are found by the target's owner id.
template <std::size_t I>
constexpr AuthoredProperty force_number_property() {
  constexpr auto range = force_range(ForceKind::directional, kForceProperties[I]);
  return {kForceProperties[I], AnimationValueType::number, range.first, range.second, true, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* force = document.physics.find_physics_force(owner);
        if (!force) return std::nullopt;
        return *force_number_at(*force, I);
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* force = document.mutable_find<PhysicsForceIntent>(owner);
        if (!force) return false;
        auto number = std::get<double>(value);
        if constexpr (I == 0) {
          const auto [low, high] = force_magnitude_range(force->kind);
          number = std::clamp(number, low, high);
        }
        *force_number_at(*force, I) = number;
        return true;
      }};
}

template <bool PhysicsForceIntent::*Member>
constexpr AuthoredProperty force_flag_property(std::string_view id) {
  return {id, AnimationValueType::boolean, 0.0, 1.0, false, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* force = document.physics.find_physics_force(owner);
        if (!force) return std::nullopt;
        return force->*Member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* force = document.mutable_find<PhysicsForceIntent>(owner);
        if (!force) return false;
        force->*Member = std::get<bool>(value);
        return true;
      }};
}

template <class D>
auto* force_target(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* force = find_in<PhysicsForceIntent>(document, owner);
  using Pointer = decltype(&force->targets.front());
  if (!force) return Pointer{};
  const auto found = std::ranges::find(force->targets, binding.ids[0], &ForceTarget::owner);
  return found == force->targets.end() ? Pointer{} : &*found;
}

template <auto Field>
constexpr AuthoredProperty force_target_number_property(std::string_view id, double minimum, double maximum) {
  return {id, AnimationValueType::number, minimum, maximum, true, false,
      [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* target = force_target(document, binding, owner);
        if (!target) return std::nullopt;
        return Field(*target);
      },
      [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* target = force_target(document, binding, owner);
        if (!target) return false;
        Field(*target) = std::get<double>(value);
        return true;
      }};
}

// The evolution rate and w are the force noise's speed and w; the force record holds
// them and the force noise record the other noise channels.
constexpr auto kForceNumberProperties = []<std::size_t... I>(std::index_sequence<I...>) {
  return std::array{force_number_property<I>()...};
}(std::make_index_sequence<kForceProperties.size()>{});

constexpr AuthoredProperty kForceSettingProperties[]{
    {kForceTurbulenceMode, AnimationValueType::integer, 0.0, double(TurbulenceMode::curl), false, false,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* force = document.physics.find_physics_force(owner);
          if (!force) return std::nullopt;
          return static_cast<std::int64_t>(force->turbulence_mode);
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* force = document.mutable_find<PhysicsForceIntent>(owner);
          if (!force) return false;
          force->turbulence_mode = static_cast<TurbulenceMode>(std::get<std::int64_t>(value));
          return true;
        }},
    {kForceKind, AnimationValueType::integer, 0.0, double(kForceKindCount - 1), false, false,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* force = document.physics.find_physics_force(owner);
          if (!force) return std::nullopt;
          return static_cast<std::int64_t>(force->kind);
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* force = document.mutable_find<PhysicsForceIntent>(owner);
          if (!force) return false;
          force->kind = static_cast<ForceKind>(std::get<std::int64_t>(value));
          const auto [low, high] = force_magnitude_range(force->kind);
          force->magnitude = std::clamp(force->magnitude, low, high);
          return true;
        },
        false, SamplePass::modes},
    force_flag_property<&PhysicsForceIntent::all_bodies>(kForceAllBodies),
    force_flag_property<&PhysicsForceIntent::local_direction>(kForceLocalDirection),
    {"physics.force.target.*.application", AnimationValueType::integer, 0.0,
        double(ForceApplication::selected_anchors), false, false,
        [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* target = force_target(document, binding, owner);
          if (!target) return std::nullopt;
          return static_cast<std::int64_t>(target->application);
        },
        [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* target = force_target(document, binding, owner);
          if (!target) return false;
          target->application = static_cast<ForceApplication>(std::get<std::int64_t>(value));
          return true;
        }},
    force_target_number_property<[](auto& target) noexcept -> auto& { return target.point.x; }>(
        "physics.force.target.*.point_x", -kForceTargetPointLimit, kForceTargetPointLimit),
    force_target_number_property<[](auto& target) noexcept -> auto& { return target.point.y; }>(
        "physics.force.target.*.point_y", -kForceTargetPointLimit, kForceTargetPointLimit),
    force_target_number_property<[](auto& target) noexcept -> auto& { return target.multiplier; }>(
        "physics.force.target.*.multiplier", 0.0, kForceTargetMultiplierLimit),
};
