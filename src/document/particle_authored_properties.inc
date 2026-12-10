// Included by authored_properties.cpp: body channels of a particle system's own
// Physics tag. The integral collision filters are stored as doubles.
const RigidBodyIntent* particle_body(const Document& document, const Uuid& owner) noexcept {
  return particle_physics_owner(document, owner) ? document.physics.rigid_body(owner) : nullptr;
}
RigidBodyIntent* mutable_particle_body(Document& document, const Uuid& owner) {
  return particle_body(document, owner) ? document.mutable_find<RigidBodyIntent>(owner) : nullptr;
}

template <std::size_t I>
constexpr AuthoredProperty particle_number_property() {
  constexpr auto member = kPhysicsNumbers[I].member;
  constexpr bool integral =
      member == &RigidBodyIntent::collision_category || member == &RigidBodyIntent::collision_mask;
  return {kPhysicsNumbers[I].id, integral ? AnimationValueType::integer : AnimationValueType::number,
      kPhysicsNumbers[I].minimum, kPhysicsNumbers[I].maximum, false, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* body = particle_body(document, owner);
        if (!body) return std::nullopt;
        if constexpr (integral) return static_cast<std::int64_t>(body->*member);
        else return body->*member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* body = mutable_particle_body(document, owner);
        if (!body) return false;
        if constexpr (integral) body->*member = static_cast<double>(std::get<std::int64_t>(value));
        else body->*member = std::get<double>(value);
        return true;
      }};
}

template <bool RigidBodyIntent::*Member>
constexpr AuthoredProperty particle_flag_property(std::string_view id) {
  return {id, AnimationValueType::boolean, 0.0, 0.0, false, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* body = particle_body(document, owner);
        if (!body) return std::nullopt;
        return body->*Member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* body = mutable_particle_body(document, owner);
        if (!body) return false;
        body->*Member = std::get<bool>(value);
        return true;
      }};
}

constexpr AuthoredProperty kParticleBodyProperties[]{
    particle_flag_property<&RigidBodyIntent::enabled>("physics.enabled"),
    particle_number_property<0>(),
    particle_number_property<1>(),
    particle_number_property<2>(),
    particle_flag_property<&RigidBodyIntent::fixed_rotation>("physics.fixed_rotation"),
    particle_flag_property<&RigidBodyIntent::allow_sleep>("physics.allow_sleep"),
    particle_flag_property<&RigidBodyIntent::bullet>("physics.bullet"),
    // Particles accept Filled Region and Convex Hull only.
    {"physics.collision_shape", AnimationValueType::integer, 0.0, 1.0, false, false,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* body = particle_body(document, owner);
          if (!body) return std::nullopt;
          return static_cast<std::int64_t>(body->collision_shape);
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* body = mutable_particle_body(document, owner);
          if (!body) return false;
          body->collision_shape = static_cast<CollisionShapeMode>(std::get<std::int64_t>(value));
          return true;
        }},
    particle_number_property<9>(),
    particle_number_property<14>(),
    particle_number_property<15>(),
};
static_assert(std::size(kParticleBodyProperties) == kParticlePhysicsProperties.size());

// Particle system components: the particle color, burst frame, count and switch
// by burst id, and prototype weights by prototype id. Burst and weight numbers
// clamp to their ranges. A collection child without a binding weighs 1; its first
// sampled weight adds the binding.
template <class D>
auto* particle_system_of(D& document, const Uuid& owner) noexcept {
  auto* generate = find_in<GenerateModifierIntent>(document, owner);
  return generate && generate->kind == GenerateModifierKind::particle_system ? &generate->particles : nullptr;
}
template <class D>
auto* particle_burst(D& document, const PropertyBinding& binding, const Uuid& owner) noexcept {
  auto* particles = particle_system_of(document, owner);
  using Pointer = decltype(&particles->bursts.front());
  if (!particles) return Pointer{};
  const auto found = std::ranges::find(particles->bursts, binding.ids[0], &ParticleBurst::id);
  return found == particles->bursts.end() ? Pointer{} : &*found;
}
template <auto Member, AnimationValueType Type, double Low = 0.0, double High = 0.0>
constexpr AuthoredProperty particle_burst_property(std::string_view id) {
  AuthoredProperty property{id, Type, Low, High, Type != AnimationValueType::boolean};
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* burst = particle_burst(document, binding, owner);
    if (!burst) return std::nullopt;
    if constexpr (Type == AnimationValueType::integer) return static_cast<std::int64_t>(burst->*Member);
    else return burst->*Member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    auto* burst = particle_burst(document, binding, owner);
    if (!burst) return false;
    if constexpr (Type == AnimationValueType::integer) burst->*Member = static_cast<double>(std::get<std::int64_t>(value));
    else burst->*Member = std::get<std::remove_reference_t<decltype(burst->*Member)>>(value);
    return true;
  };
  return property;
}
// The prototype's binding, or a binding holding weight 1 for a collection child
// without one; nullopt when the id is neither.
std::optional<const ParticlePrototypeBinding*> particle_prototype(const Document& document,
    const PropertyBinding& binding, const Uuid& owner) noexcept {
  const auto* particles = particle_system_of(document, owner);
  if (!particles) return std::nullopt;
  const auto& id = binding.ids[0];
  const auto found = std::ranges::find(particles->prototype_bindings, id, &ParticlePrototypeBinding::prototype);
  if (found != particles->prototype_bindings.end()) return &*found;
  if (particle_candidate(document, *particles, id)) return nullptr;
  return std::nullopt;
}

constexpr AuthoredProperty kParticleComponentProperties[]{
    {"particle.color", AnimationValueType::color, 0.0, 0.0, false, false,
        [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* particles = particle_system_of(document, owner);
          if (!particles) return std::nullopt;
          return particles->color;
        },
        [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
          auto* particles = particle_system_of(document, owner);
          if (!particles) return false;
          particles->color = std::get<Color>(value);
          return true;
        }},
    particle_burst_property<&ParticleBurst::frame, AnimationValueType::number, -1000000.0, 1000000.0>(
        "particle.burst.*.frame"),
    particle_burst_property<&ParticleBurst::count, AnimationValueType::integer, 0.0, 1000000.0>(
        "particle.burst.*.count"),
    particle_burst_property<&ParticleBurst::enabled, AnimationValueType::boolean>("particle.burst.*.enabled"),
    {"particle.prototype.*.weight", AnimationValueType::number, 0.0, 1000000.0, true, false,
        [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept
            -> std::optional<AnimationValue> {
          const auto prototype = particle_prototype(document, binding, owner);
          if (!prototype) return std::nullopt;
          return *prototype ? (*prototype)->weight : 1.0;
        },
        [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
          const auto prototype = particle_prototype(document, binding, owner);
          if (!prototype) return false;
          auto& bindings = particle_system_of(document, owner)->prototype_bindings;
          auto found = std::ranges::find(bindings, binding.ids[0], &ParticlePrototypeBinding::prototype);
          if (found == bindings.end()) found = bindings.insert(bindings.end(), {binding.ids[0], 1, {}});
          found->weight = std::get<double>(value);
          return true;
        }},
};
