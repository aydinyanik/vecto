#include "plane_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/plane_intent.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

template <class D>
match_const_t<D, PlaneIntent>* plane_in(D& document, const Uuid& owner) noexcept {
  return find_in<PlaneIntent>(document, owner);
}

template <std::size_t Index>
constexpr AuthoredProperty plane_number_property() {
  constexpr auto& number = kPlaneNumbers[Index];
  AuthoredProperty property{number.id, AnimationValueType::number, number.minimum, number.maximum, true};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* plane = plane_in(document, owner);
    if (!plane) return std::nullopt;
    return *plane_number_member(*plane, Index);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!plane_in(std::as_const(document), owner)) return false;
    *plane_number_member(*plane_in(document, owner), Index) =
        std::clamp(std::get<double>(value), kPlaneNumbers[Index].minimum, kPlaneNumbers[Index].maximum);
    return true;
  };
  return property;
}

constexpr AuthoredProperty plane_shadows_on_transparent_property() {
  AuthoredProperty property{kPlaneShadowsOnTransparent, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* plane = plane_in(document, owner);
    if (!plane) return std::nullopt;
    return plane->shadows_on_transparent;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!plane_in(std::as_const(document), owner)) return false;
    plane_in(document, owner)->shadows_on_transparent = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty plane_base_color_property() {
  AuthoredProperty property{kPlaneBaseColor, AnimationValueType::color};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* plane = plane_in(document, owner);
    if (!plane) return std::nullopt;
    return plane->material.base_color;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!plane_in(std::as_const(document), owner)) return false;
    plane_in(document, owner)->material.base_color = std::get<Color>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty kPlaneProperties[]{
    plane_number_property<0>(),
    plane_number_property<1>(),
    plane_number_property<2>(),
    plane_shadows_on_transparent_property(),
    plane_base_color_property(),
    plane_number_property<3>(),
    plane_number_property<4>(),
    plane_number_property<5>(),
    plane_number_property<6>(),
    plane_number_property<7>(),
    plane_number_property<8>(),
    plane_number_property<9>(),
    plane_number_property<10>(),
    plane_number_property<11>(),
};
static_assert(std::size(kPlaneProperties) == kPlaneNumbers.size() + 2);

}  // namespace

std::span<const AuthoredProperty> plane_authored_properties() noexcept { return kPlaneProperties; }

}  // namespace vecto::core
