#include "area_light_authored_properties.hpp"

#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

template <class D>
match_const_t<D, AreaLightIntent>* light_in(D& document, const Uuid& owner) noexcept {
  return find_in<AreaLightIntent>(document, owner);
}

template <std::size_t Index>
constexpr AuthoredProperty light_number_property() {
  constexpr auto& number = kAreaLightNumbers[Index];
  AuthoredProperty property{number.id, AnimationValueType::number, number.minimum, number.maximum, true};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* light = light_in(document, owner);
    if (!light) return std::nullopt;
    return *area_light_number_member(*light, Index);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!light_in(std::as_const(document), owner)) return false;
    *area_light_number_member(*light_in(document, owner), Index) =
        std::clamp(std::get<double>(value), kAreaLightNumbers[Index].minimum, kAreaLightNumbers[Index].maximum);
    return true;
  };
  return property;
}

constexpr AuthoredProperty light_scrim_property() {
  AuthoredProperty property{kAreaLightScrim, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* light = light_in(document, owner);
    if (!light) return std::nullopt;
    return light->scrim;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!light_in(std::as_const(document), owner)) return false;
    light_in(document, owner)->scrim = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty light_color_property() {
  AuthoredProperty property{kAreaLightColor, AnimationValueType::color};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* light = light_in(document, owner);
    if (!light) return std::nullopt;
    return light->color;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!light_in(std::as_const(document), owner)) return false;
    light_in(document, owner)->color = std::get<Color>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty kAreaLightProperties[]{
    light_color_property(),
    light_number_property<0>(),
    light_number_property<1>(),
    light_number_property<2>(),
    light_number_property<3>(),
    light_scrim_property(),
    light_number_property<4>(),
    light_number_property<5>(),
    light_number_property<6>(),
};
static_assert(std::size(kAreaLightProperties) == kAreaLightNumbers.size() + 2);

}  // namespace

std::span<const AuthoredProperty> area_light_authored_properties() noexcept { return kAreaLightProperties; }

}  // namespace vecto::core
