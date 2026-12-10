// Included by authored_properties.cpp: Bone channels. Sampled limits may cross
// transiently; the solver orders them, so writes skip valid_bone(). IK chain
// settings are constraint tag members (object_constraint_authored_properties.cpp).
template <class Owner, class Value>
constexpr bool boolean_member(Value Owner::*) { return std::is_same_v<Value, bool>; }
template <class Spec>
constexpr double bone_spec_minimum(const Spec& spec) {
  if constexpr (requires { spec.minimum; }) return spec.minimum;
  else return 0.0;
}
template <class Spec>
constexpr double bone_spec_maximum(const Spec& spec) {
  if constexpr (requires { spec.maximum; }) return spec.maximum;
  else return 0.0;
}

template <const auto& Table, std::size_t I>
constexpr AuthoredProperty bone_property() {
  constexpr bool boolean = boolean_member(Table[I].member);
  using Value = std::conditional_t<boolean, bool, double>;
  return {Table[I].id, boolean ? AnimationValueType::boolean : AnimationValueType::number,
      bone_spec_minimum(Table[I]), bone_spec_maximum(Table[I]), false, false,
      [](const PropertyBinding&, const Document& document, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
        const auto* target = bone_of(document, owner);
        if (!target) return std::nullopt;
        return target->*Table[I].member;
      },
      [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
        auto* target = mutable_bone_of(document, owner);
        if (!target) return false;
        target->*Table[I].member = std::get<Value>(value);
        return true;
      }};
}
template <const auto& Table, std::size_t... I>
constexpr std::array<AuthoredProperty, sizeof...(I)> bone_properties(std::index_sequence<I...>) {
  return {{bone_property<Table, I>()...}};
}
constexpr auto kBoneNumberProperties =
    bone_properties<kBoneNumbers>(std::make_index_sequence<kBoneNumbers.size()>{});
constexpr auto kBoneBooleanProperties =
    bone_properties<kBoneBooleans>(std::make_index_sequence<kBoneBooleans.size()>{});
