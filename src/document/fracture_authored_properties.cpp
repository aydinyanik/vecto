#include "fracture_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/physics.hpp"

#include <array>
#include <utility>

namespace vecto::core {
namespace {

const FractureSettings* fracture_of(const Document& document, const Uuid& owner) noexcept {
  if (particle_physics_owner(document, owner)) return nullptr;
  const auto* body = find_in<RigidBodyIntent>(document, owner);
  return body ? &body->fracture : nullptr;
}

template <std::size_t Slot>
constexpr std::string_view slot_id() {
  if constexpr (Slot == kFractureEnabledSlot) return kFractureEnabled;
  else if constexpr (Slot == kFracturePatternSlot) return kFracturePattern;
  else return kFractureNumbers[Slot].id;
}

template <std::size_t Slot>
constexpr AuthoredProperty fracture_property() {
  AuthoredProperty property{slot_id<Slot>()};
  if constexpr (Slot == kFractureEnabledSlot) property.type = AnimationValueType::boolean;
  else if constexpr (Slot == kFracturePatternSlot) property.type = AnimationValueType::text;
  else {
    constexpr auto& spec = kFractureNumbers[Slot];
    property.type = spec.integral ? AnimationValueType::integer : AnimationValueType::number;
    property.minimum = spec.minimum;
    property.maximum = spec.maximum;
    property.clamp = true;
  }
  property.step = Slot >= kFractureNumbers.size();
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* settings = fracture_of(document, owner);
    if (!settings) return std::nullopt;
    return fracture_value(*settings, slot_id<Slot>());
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!fracture_of(std::as_const(document), owner)) return false;
    return set_fracture_value(find_in<RigidBodyIntent>(document, owner)->fracture, slot_id<Slot>(), value);
  };
  return property;
}

template <std::size_t... Slot>
constexpr std::array<AuthoredProperty, sizeof...(Slot)> fracture_properties(std::index_sequence<Slot...>) {
  return {fracture_property<Slot>()...};
}
constexpr auto kFractureProperties = fracture_properties(std::make_index_sequence<kFracturePropertyCount>{});

}  // namespace

std::span<const AuthoredProperty> fracture_authored_properties() noexcept { return kFractureProperties; }

}  // namespace vecto::core
