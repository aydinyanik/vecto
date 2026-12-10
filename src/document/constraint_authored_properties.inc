// Included by authored_properties.cpp: Target Spring, breakage and field-layer
// channels of physics constraints. Constraints saved by a newer format (version 5)
// are not animated; a sampled write marks the constraint as version 4, the first
// one that stores these channels. Decoding stores them without changing the
// version (an older constraint holds their defaults) and ignores them for a
// constraint of an unknown version, which opens disabled.
template <bool TargetSpring>
const PhysicsConstraintIntent* animated_constraint(const Document& document, const Uuid& owner) noexcept {
  const auto* value = document.physics.find_physics_constraint(owner);
  if (!value || value->version > 4) return nullptr;
  if constexpr (TargetSpring)
    if (value->settings.kind != ConstraintKind::target_spring) return nullptr;
  return value;
}
template <bool TargetSpring>
PhysicsConstraintIntent* mutable_animated_constraint(Document& document, const Uuid& owner) {
  auto* value = animated_constraint<TargetSpring>(document, owner)
      ? document.mutable_find<PhysicsConstraintIntent>(owner) : nullptr;
  if (value) value->version = 4;
  return value;
}
// Decoding: stores `assign` into a constraint of a known version without changing
// it; a constraint of an unknown version keeps its defaults.
template <bool TargetSpring>
bool store_constraint(Document& document, const Uuid& owner, const auto& assign) {
  const auto* value = document.physics.find_physics_constraint(owner);
  if (!value) return false;
  if (value->version > 4) return true;
  if (!animated_constraint<TargetSpring>(document, owner)) return false;
  assign(*document.mutable_find<PhysicsConstraintIntent>(owner));
  return true;
}

// Path is the member chain from the constraint to the channel.
template <std::size_t I, auto... Path>
constexpr AuthoredProperty constraint_number_property() {
  constexpr auto id = kConstraintNumbers[I];
  constexpr auto range = constraint_range(id);
  constexpr bool target_spring = id.starts_with("physics.target.");
  return with_store({id, AnimationValueType::number, range.first, range.second, true, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* constraint = animated_constraint<target_spring>(document, owner);
        if (!constraint) return std::nullopt;
        return (*constraint .* ... .* Path);
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* constraint = mutable_animated_constraint<target_spring>(document, owner);
        if (!constraint) return false;
        (*constraint .* ... .* Path) = std::get<double>(value);
        return true;
      }},
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        return store_constraint<target_spring>(document, owner, [&](PhysicsConstraintIntent& constraint) {
          (constraint .* ... .* Path) = std::get<double>(value);
        });
      });
}

template <std::size_t I, bool ConstraintBreakSettings::*Member>
constexpr AuthoredProperty constraint_flag_property() {
  return with_store({kConstraintFlags[I], AnimationValueType::boolean, 0.0, 0.0, false, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* constraint = animated_constraint<false>(document, owner);
        if (!constraint) return std::nullopt;
        return constraint->breakage.*Member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* constraint = mutable_animated_constraint<false>(document, owner);
        if (!constraint) return false;
        constraint->breakage.*Member = std::get<bool>(value);
        return true;
      }},
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        return store_constraint<false>(document, owner, [&](PhysicsConstraintIntent& constraint) {
          constraint.breakage.*Member = std::get<bool>(value);
        });
      });
}

// The embedded id names the layer's source field; the first layer of that field wins.
template <class Constraint>
auto constraint_field_layer(Constraint* constraint, const Uuid& field) noexcept -> decltype(constraint->fields.data()) {
  if (!constraint) return nullptr;
  const auto found = std::ranges::find(constraint->fields, field, &FieldAssignment::field_id);
  return found == constraint->fields.end() ? nullptr : &*found;
}

constexpr AuthoredProperty kConstraintProperties[]{
    constraint_number_property<0, &PhysicsConstraintIntent::target, &TargetSpringSettings::position, &Point::x>(),
    constraint_number_property<1, &PhysicsConstraintIntent::target, &TargetSpringSettings::position, &Point::y>(),
    constraint_number_property<2, &PhysicsConstraintIntent::target, &TargetSpringSettings::cap>(),
    constraint_number_property<3, &PhysicsConstraintIntent::target, &TargetSpringSettings::frequency>(),
    constraint_number_property<4, &PhysicsConstraintIntent::target, &TargetSpringSettings::damping>(),
    constraint_number_property<5, &PhysicsConstraintIntent::breakage, &ConstraintBreakSettings::force>(),
    constraint_number_property<6, &PhysicsConstraintIntent::breakage, &ConstraintBreakSettings::torque>(),
    constraint_number_property<7, &PhysicsConstraintIntent::breakage, &ConstraintBreakSettings::hold>(),
    constraint_flag_property<0, &ConstraintBreakSettings::force_enabled>(),
    constraint_flag_property<1, &ConstraintBreakSettings::torque_enabled>(),
    // A constraint's field layers are field layer records (field.layer.<layer id>.);
    // these address the same strength and blend by the layer's source field.
    as_alias({"physics.constraint.field.*.strength", AnimationValueType::number, 0.0, 1.0, false, false,
        [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* layer = constraint_field_layer(animated_constraint<false>(document, owner), binding.ids[0]);
          if (!layer) return std::nullopt;
          return layer->strength;
        },
        [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
          if (!constraint_field_layer(animated_constraint<false>(document, owner), binding.ids[0])) return false;
          constraint_field_layer(mutable_animated_constraint<false>(document, owner), binding.ids[0])->strength =
              std::get<double>(value);
          return true;
        }}),
    as_alias({"physics.constraint.field.*.blend", AnimationValueType::integer, 0.0,
        static_cast<double>(FieldBlendMode::power), false, false,
        [](const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
          const auto* layer = constraint_field_layer(animated_constraint<false>(document, owner), binding.ids[0]);
          if (!layer) return std::nullopt;
          return static_cast<std::int64_t>(layer->blend_mode);
        },
        [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
          if (!constraint_field_layer(animated_constraint<false>(document, owner), binding.ids[0])) return false;
          constraint_field_layer(mutable_animated_constraint<false>(document, owner), binding.ids[0])->blend_mode =
              static_cast<FieldBlendMode>(std::get<std::int64_t>(value));
          return true;
        }}),
};
