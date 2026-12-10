#include "custom_property_authored_properties.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/document.hpp"

#include <utility>

namespace vecto::core {
namespace {

template <CustomPropertyType Type>
const CustomProperty* bound(const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept {
  const auto* property = document.custom_properties.find(owner, binding.ids[0]);
  return property && property->type == Type ? property : nullptr;
}

template <CustomPropertyType Type>
constexpr AuthoredProperty custom(std::string_view id, AnimationValueType type, bool step) {
  AuthoredProperty property{id, type};
  property.step = step;
  property.read = [](const PropertyBinding& binding, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* found = bound<Type>(binding, document, owner);
    if (!found) return std::nullopt;
    return found->value;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto* found = bound<Type>(binding, std::as_const(document), owner);
    const auto coerced = found ? custom_property_value(*found, value) : std::nullopt;
    if (!coerced) return false;
    document.custom_properties.mutable_find(owner, binding.ids[0])->value = *coerced;
    return true;
  };
  return property;
}

constexpr AuthoredProperty kCustomProperties[]{
    custom<CustomPropertyType::number>("custom.number.*", AnimationValueType::number, false),
    custom<CustomPropertyType::boolean>("custom.boolean.*", AnimationValueType::boolean, true),
    custom<CustomPropertyType::choice>("custom.choice.*", AnimationValueType::text, true),
    custom<CustomPropertyType::color>("custom.color.*", AnimationValueType::color, false),
};

}  // namespace

std::span<const AuthoredProperty> custom_property_authored_properties() noexcept { return kCustomProperties; }

}  // namespace vecto::core
