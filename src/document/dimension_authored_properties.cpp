#include "dimension_authored_properties.hpp"
#include "vecto/core/dimension.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
namespace {
template <std::size_t Index> constexpr AuthoredProperty number() {
  constexpr auto& spec = kDimensionNumbers[Index];
  AuthoredProperty property{spec.id, AnimationValueType::number, spec.minimum, spec.maximum};
  property.step = spec.integral;
  property.read = [](const PropertyBinding&, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* value = dimension_of(doc, owner);
    return value ? std::optional<AnimationValue>{value->*kDimensionNumbers[Index].member} : std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& doc, const Uuid& owner, const AnimationValue& sample) {
    auto* value = mutable_dimension_of(doc, owner);
    const double n = std::get<double>(sample);
    if (!value || (kDimensionNumbers[Index].integral && n != std::round(n))) return false;
    value->*kDimensionNumbers[Index].member = n;
    return true;
  };
  return property;
}
template <auto Member, const auto& Names> constexpr AuthoredProperty choice(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* value = dimension_of(doc, owner);
    return value ? std::optional<AnimationValue>{std::string(Names[std::size_t(value->*Member)])} : std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& doc, const Uuid& owner, const AnimationValue& sample) {
    const auto at = std::ranges::find(Names, std::get<std::string>(sample));
    auto* value = mutable_dimension_of(doc, owner);
    if (!value || at == Names.end()) return false;
    value->*Member = static_cast<std::remove_cvref_t<decltype(value->*Member)>>(at - Names.begin());
    return true;
  };
  return property;
}
constexpr AuthoredProperty font_family() {
  AuthoredProperty property{"dimension.font_family", AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& doc, const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* value = dimension_of(doc, owner);
    return value ? std::optional<AnimationValue>{value->font_family} : std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& doc, const Uuid& owner, const AnimationValue& sample) {
    auto* value = mutable_dimension_of(doc, owner);
    const auto& family = std::get<std::string>(sample);
    if (!value || family.empty() || !valid_utf8(family)) return false;
    value->font_family = family;
    return true;
  };
  return property;
}
constexpr std::array properties{number<0>(), number<1>(), number<2>(), number<3>(), number<4>(), number<5>(), font_family(),
    choice<&DimensionIntent::font_style, kDimensionFontStyles>("dimension.font_style"),
    choice<&DimensionIntent::mode, kDimensionModes>("dimension.mode"),
    choice<&DimensionIntent::text_orientation, kDimensionTextOrientations>("dimension.text_orientation"),
    choice<&DimensionIntent::unit, kDimensionUnits>("dimension.unit")};
}
std::span<const AuthoredProperty> dimension_authored_properties() noexcept { return properties; }
}
