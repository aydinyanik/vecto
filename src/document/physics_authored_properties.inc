// Included by authored_properties.cpp: the physics numeric bases. Motor numbers of
// hinge, slider and suspension constraints (physics.motor.<field>), soft-body
// stiffness and damping (physics.soft.stretch|area|damping), the body's gravity
// scale, world gravity (physics.world.gravity_x|y), the world's artboard walls
// (physics.world.wall_left|top|right|bottom) and baked clone transforms by
// clone path (physics.clone.%.transform.position.x|y|rotation). Motor numbers clamp
// to their constraint kind's range, the descriptor range spanning every kind's;
// soft-body numbers outside their range are rejected; baked clone poses are not
// bounded.

// Locate(document, owner, binding) returns the number for const and mutable
// documents, or null when the owner lacks it; Bound(document, owner, binding, value)
// gives the value to store.
template <auto Locate, auto Bound>
constexpr AuthoredProperty physics_property(std::string_view id, double minimum, double maximum, bool clamp) {
  AuthoredProperty property{id, AnimationValueType::number, minimum, maximum, clamp};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* number = Locate(document, owner, binding);
    if (!number) return std::nullopt;
    return *number;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!Locate(std::as_const(document), owner, binding)) return false;
    *Locate(document, owner, binding) = Bound(std::as_const(document), owner, std::get<double>(value));
    return true;
  };
  return property;
}
constexpr auto kStoreAsIs = [](const Document&, const Uuid&, double value) noexcept { return value; };

template <std::size_t Channel>
constexpr auto kOnMotor = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  constexpr double MotorSettings::*kMembers[]{&MotorSettings::speed, &MotorSettings::target, &MotorSettings::cap,
                                              &MotorSettings::gain, &MotorSettings::damping, &MotorSettings::speed_cap};
  auto* constraint = find_in<PhysicsConstraintIntent>(document, owner);
  return constraint && supports_motor(constraint->settings.kind) ? &(constraint->motor.*kMembers[Channel]) : nullptr;
};
template <std::size_t Channel>
constexpr auto kMotorBound = [](const Document& document, const Uuid& owner, double value) noexcept {
  const auto [low, high] = motor_range(document.physics.find_physics_constraint(owner)->settings.kind, Channel);
  return std::clamp(value, low, high);
};
// The span of the hinge (angular) and slider (linear) ranges.
template <std::size_t Channel>
constexpr AuthoredProperty motor_property() {
  constexpr auto angular = motor_range(ConstraintKind::hinge, Channel), linear = motor_range(ConstraintKind::slider, Channel);
  return physics_property<kOnMotor<Channel>, kMotorBound<Channel>>(
      kMotorProperties[Channel], std::min(angular.first, linear.first), std::max(angular.second, linear.second), true);
}

template <double RigidBodyIntent::*Member>
constexpr auto kOnBody = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  auto* body = find_in<RigidBodyIntent>(document, owner);
  return body ? &(body->*Member) : nullptr;
};
template <std::size_t Index>
constexpr AuthoredProperty soft_body_property() {
  constexpr auto& number = kPhysicsNumbers[Index];
  return physics_property<kOnBody<number.member>, kStoreAsIs>(number.id, number.minimum, number.maximum, false);
}
// A particle system's own body does not offer its gravity scale, though a sample still writes it.
constexpr auto kOnGravityScale = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  if constexpr (std::is_const_v<std::remove_reference_t<decltype(document)>>)
    if (particle_physics_owner(document, owner)) return static_cast<const double*>(nullptr);
  return kOnBody<&RigidBodyIntent::gravity_scale>(document, owner, binding);
};
template <double PhysicsWorldIntent::*Member>
constexpr auto kOnWorld = [](auto& document, const Uuid& owner, const PropertyBinding&) {
  auto* world = find_in<PhysicsWorldIntent>(document, owner);
  return world ? &(world->*Member) : nullptr;
};
template <std::size_t Side>
constexpr AuthoredProperty wall_property() {
  AuthoredProperty property{kPhysicsWalls[Side], AnimationValueType::boolean, 0.0, 0.0, false};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* world = find_in<PhysicsWorldIntent>(document, owner);
    if (!world) return std::nullopt;
    return world->walls[Side];
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* world = find_in<PhysicsWorldIntent>(document, owner);
    if (!world) return false;
    world->walls[Side] = std::get<bool>(value);
    return true;
  };
  return property;
}
// The baked clone named by the address's path.
template <auto Member>
constexpr auto kOnCloneBake = [](auto& document, const Uuid& owner, const PropertyBinding& binding) {
  auto* bake = find_in<PhysicsBakeIntent>(document, owner);
  decltype(&Member(bake->clones.front().base)) number{};
  if (!bake) return number;
  const auto path = binding.ids[0].text();
  const auto found = std::ranges::lower_bound(bake->clones, path, {}, &PhysicsCloneBake::path);
  if (found != bake->clones.end() && found->path == path) number = &Member(found->base);
  return number;
};
#define PHYSICS_CLONE(CHANNEL, MEMBER)                                                                   \
  physics_property<kOnCloneBake<[](auto& transform) -> auto& { return transform.MEMBER; }>, kStoreAsIs>( \
      "physics.clone.%." CHANNEL, std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max(), false)

constexpr AuthoredProperty kPhysicsProperties[]{
    motor_property<0>(), motor_property<1>(), motor_property<2>(),
    motor_property<3>(), motor_property<4>(), motor_property<5>(),
    soft_body_property<10>(), soft_body_property<11>(), soft_body_property<12>(),
    physics_property<kOnGravityScale, kStoreAsIs>("physics.gravity_scale", -10.0, 10.0, true),
    physics_property<kOnWorld<&PhysicsWorldIntent::gravity_x>, kStoreAsIs>("physics.world.gravity_x", -100.0, 100.0, true),
    physics_property<kOnWorld<&PhysicsWorldIntent::gravity_y>, kStoreAsIs>("physics.world.gravity_y", -100.0, 100.0, true),
    wall_property<0>(), wall_property<1>(), wall_property<2>(), wall_property<3>(),
    PHYSICS_CLONE("transform.position.x", position.x),
    PHYSICS_CLONE("transform.position.y", position.y),
    PHYSICS_CLONE("transform.rotation", rotation),
};
#undef PHYSICS_CLONE
