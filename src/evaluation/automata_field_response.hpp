#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include <span>
#include <unordered_map>

namespace vecto::core {
// A disposable response accumulator belongs to a Field/population pair, never
// to the Field document object. It is reconstructed alongside cellular replay.
struct AutomataTransition final { double from{}, to{}, start{}, duration{}; };
struct AutomataFieldResponse final {
  Uuid field;
  std::vector<AutomataTransition> transitions;
};
struct AutomataSnapshot final {
  Uuid owner;
  std::vector<double> raw;
  std::unordered_map<std::string, std::vector<double>> fields;
  [[nodiscard]] double sample(const Uuid& field, const Uuid& population, std::uint32_t member) const noexcept;
};
[[nodiscard]] double automata_response_value(const AutomataTransition&, const FieldIntent&, double seconds) noexcept;
void automata_response_change(AutomataFieldResponse&, const FieldIntent&, std::span<const double> values,
    std::span<const std::uint32_t> identities, double seconds, std::uint64_t tick, bool reset);
}  // namespace vecto::core
