#include "vecto/core/automata_intent.hpp"

#include <cmath>

namespace vecto::core {
namespace {
template <class Settings, std::size_t N>
bool valid(const Settings& value, const AutomataNumber<Settings> (&numbers)[N]) noexcept {
  for (const auto& number : numbers) {
    const double v = value.*number.member;
    if (!std::isfinite(v) || v < number.minimum || v > number.maximum ||
        (number.discrete && std::floor(v) != v)) return false;
  }
  return true;
}
}  // namespace
bool valid_automata(const AutomataSettings& value) noexcept { return valid(value, kAutomataNumbers); }
bool valid_automata_response(const AutomataResponseSettings& value) noexcept {
  return valid(value, kAutomataResponseNumbers);
}
}  // namespace vecto::core
