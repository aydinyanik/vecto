#include "null_display_authored_properties.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/null_display.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

template <std::size_t Index>
constexpr AuthoredProperty null_number() {
  constexpr auto& spec = kNullDisplayNumbers[Index];
  AuthoredProperty property{spec.id, AnimationValueType::number, spec.minimum, spec.maximum, true};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* display = null_display_of(document, owner);
    if (!display) return std::nullopt;
    return display->*kNullDisplayNumbers[Index].member;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* display = null_display_of(std::as_const(document), owner) ? mutable_null_display_of(document, owner) : nullptr;
    if (!display) return false;
    display->*kNullDisplayNumbers[Index].member =
        std::clamp(std::get<double>(value), kNullDisplayNumbers[Index].minimum, kNullDisplayNumbers[Index].maximum);
    return true;
  };
  return property;
}

// Enumerations stored by name: Name(value) and Parse(name).
template <auto Member, auto Name, auto Parse>
constexpr AuthoredProperty null_choice(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* display = null_display_of(document, owner);
    if (!display) return std::nullopt;
    return std::string(Name(display->*Member));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto parsed = Parse(std::get<std::string>(value));
    auto* display = parsed && null_display_of(std::as_const(document), owner) ? mutable_null_display_of(document, owner)
                                                                             : nullptr;
    if (!display) return false;
    display->*Member = *parsed;
    return true;
  };
  return property;
}

constexpr AuthoredProperty null_fill() {
  AuthoredProperty property{kNullFill, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* display = null_display_of(document, owner);
    if (!display) return std::nullopt;
    return display->fill;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* display = null_display_of(std::as_const(document), owner) ? mutable_null_display_of(document, owner) : nullptr;
    if (!display) return false;
    display->fill = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty null_color() {
  AuthoredProperty property{kNullColor, AnimationValueType::color};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* display = null_display_of(document, owner);
    if (!display) return std::nullopt;
    return display->color;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* display = null_display_of(std::as_const(document), owner) ? mutable_null_display_of(document, owner) : nullptr;
    if (!display) return false;
    display->color = std::get<Color>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty kNullDisplayProperties[]{
    null_choice<&NullDisplayIntent::shape, null_shape_name, parse_null_shape>(kNullShape),
    null_number<0>(),
    null_number<1>(),
    null_number<2>(),
    null_color(),
    null_number<3>(),
    null_fill(),
    null_choice<&NullDisplayIntent::value, null_value_name, parse_null_value>(kNullValue),
    null_number<4>(),
    null_number<5>(),
    null_number<6>(),
    null_number<7>(),
    null_number<8>(),
    null_number<9>(),
    null_number<10>(),
    null_number<11>(),
    null_number<12>(),
    null_number<13>(),
};
static_assert(std::size(kNullDisplayProperties) == kNullDisplayNumbers.size() + 4);

}  // namespace

std::span<const AuthoredProperty> null_display_authored_properties() noexcept { return kNullDisplayProperties; }

}  // namespace vecto::core
