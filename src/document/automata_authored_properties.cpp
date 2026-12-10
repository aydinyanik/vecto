#include "automata_authored_properties.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>

namespace vecto::core {
namespace {
template <class Settings, class D>
auto* settings(D& document, const Uuid& owner) noexcept {
  if constexpr (std::is_same_v<Settings, AutomataSettings>) {
    auto* node = find_in<GenerateModifierIntent>(document, owner);
    return node && node->kind == GenerateModifierKind::automata ? &node->automata : nullptr;
  } else {
    auto* node = find_in<FieldIntent>(document, owner);
    return node && node->kind == FieldKind::automata_data ? &node->automata : nullptr;
  }
}
template <class Settings>
AuthoredProperty property(const AutomataNumber<Settings>& spec) {
  AuthoredProperty result{spec.id, spec.discrete ? AnimationValueType::integer : AnimationValueType::number,
                          spec.minimum, spec.maximum, true, spec.discrete};
  result.context = &spec;
  result.read = [](const PropertyBinding& binding, const Document& document,
                   const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* value = settings<Settings>(document, owner);
    if (!value) return std::nullopt;
    const auto& number = *static_cast<const AutomataNumber<Settings>*>(binding.property->context);
    if (number.discrete) return static_cast<std::int64_t>(value->*number.member);
    return value->*number.member;
  };
  result.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                    const AnimationValue& input) {
    if (!settings<Settings>(std::as_const(document), owner)) return false;
    const auto& number = *static_cast<const AutomataNumber<Settings>*>(binding.property->context);
    const double value = std::clamp(number.discrete ? static_cast<double>(std::get<std::int64_t>(input))
                                                   : std::get<double>(input), number.minimum, number.maximum);
    settings<Settings>(document, owner)->*number.member = number.discrete ? std::round(value) : value;
    return true;
  };
  return result;
}
}  // namespace
std::span<const AuthoredProperty> automata_authored_properties() noexcept {
  static const auto properties = [] {
    std::vector<AuthoredProperty> result;
    for (const auto& number : kAutomataNumbers) result.push_back(property(number));
    for (const auto& number : kAutomataResponseNumbers) result.push_back(property(number));
    return result;
  }();
  return properties;
}
}  // namespace vecto::core
