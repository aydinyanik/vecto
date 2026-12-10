#include "solid_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/solid_intent.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

template <class D>
match_const_t<D, SolidIntent>* solid_in(D& document, const Uuid& owner) noexcept {
  return find_in<SolidIntent>(document, owner);
}

template <std::size_t Index>
constexpr AuthoredProperty solid_number_property() {
  constexpr auto& number = kSolidNumbers[Index];
  AuthoredProperty property{number.id, AnimationValueType::number, number.minimum, number.maximum, true};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* solid = solid_in(document, owner);
    if (!solid) return std::nullopt;
    return *solid_number_member(*solid, Index);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!solid_in(std::as_const(document), owner)) return false;
    *solid_number_member(*solid_in(document, owner), Index) =
        std::clamp(std::get<double>(value), kSolidNumbers[Index].minimum, kSolidNumbers[Index].maximum);
    return true;
  };
  return property;
}

// Target(solid) gives the stored member; Name and Parse map it to its text value.
template <auto Target, auto Name, auto Parse>
constexpr AuthoredProperty solid_choice_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* solid = solid_in(document, owner);
    if (!solid) return std::nullopt;
    return std::string(Name(*Target(*solid)));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto parsed = Parse(std::get<std::string>(value));
    if (!parsed || !solid_in(std::as_const(document), owner)) return false;
    *Target(*solid_in(document, owner)) = *parsed;
    return true;
  };
  return property;
}

// A Boolean member (Step keys).
template <bool SolidIntent::*Member>
constexpr AuthoredProperty solid_flag_property(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* solid = solid_in(document, owner);
    if (!solid) return std::nullopt;
    return solid->*Member;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!solid_in(std::as_const(document), owner)) return false;
    solid_in(document, owner)->*Member = std::get<bool>(value);
    return true;
  };
  return property;
}

// A ray visibility switch (ray_visibility_intent.hpp), Step keys.
template <std::size_t Index>
constexpr AuthoredProperty solid_visibility_property() {
  AuthoredProperty property{kRayVisibilityFlags[Index].solid_id, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* solid = solid_in(document, owner);
    if (!solid) return std::nullopt;
    return solid->visibility.*kRayVisibilityFlags[Index].member;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!solid_in(std::as_const(document), owner)) return false;
    solid_in(document, owner)->visibility.*kRayVisibilityFlags[Index].member = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty solid_base_color_property() {
  AuthoredProperty property{kSolidBaseColor, AnimationValueType::color};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* solid = solid_in(document, owner);
    if (!solid) return std::nullopt;
    return solid->material.base_color;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!solid_in(std::as_const(document), owner)) return false;
    solid_in(document, owner)->material.base_color = std::get<Color>(value);
    return true;
  };
  return property;
}

constexpr auto kModeOf = [](auto& solid) { return &solid.mode; };
constexpr auto kDirectionOf = [](auto& solid) { return &solid.direction; };
constexpr auto kSmoothingOf = [](auto& solid) { return &solid.smoothing; };

constexpr AuthoredProperty kSolidProperties[]{
    // Modes first: decoding stores fields in table order within a pass.
    solid_choice_property<kModeOf, solid_mode_name, parse_solid_mode>(kSolidMode),
    solid_choice_property<kDirectionOf, solid_direction_name, parse_solid_direction>(kSolidDirection),
    solid_number_property<0>(),
    solid_number_property<1>(),
    solid_choice_property<kSmoothingOf, solid_smoothing_name, parse_solid_smoothing>(kSolidSmoothing),
    solid_flag_property<&SolidIntent::angle_limit>(kSolidAngleLimit),
    solid_number_property<2>(),
    solid_number_property<3>(),
    solid_base_color_property(),
    solid_number_property<4>(),
    solid_number_property<5>(),
    solid_number_property<6>(),
    solid_number_property<7>(),
    solid_number_property<8>(),
    solid_number_property<9>(),
    solid_number_property<10>(),
    solid_number_property<11>(),
    solid_number_property<12>(),
    solid_flag_property<&SolidIntent::receive_shadows>(kSolidReceiveShadows),
    solid_visibility_property<0>(),
    solid_visibility_property<1>(),
    solid_visibility_property<2>(),
    solid_visibility_property<3>(),
    solid_visibility_property<4>(),
    solid_visibility_property<5>(),
    solid_visibility_property<6>(),
};
static_assert(std::size(kSolidProperties) == kSolidNumbers.size() + 6 + kRayVisibilityFlagCount);

}  // namespace

std::span<const AuthoredProperty> solid_authored_properties() noexcept { return kSolidProperties; }

}  // namespace vecto::core
