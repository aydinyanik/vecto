#pragma once

#include "vecto/core/document_intents.hpp"
#include <span>
#include <vector>
#include <optional>
#include <string>

namespace vecto::core {
struct ClonerPlacementResult;
struct AutomataGraph final {
  std::vector<std::vector<std::uint32_t>> neighbors;
  std::optional<std::string> warning;
};
[[nodiscard]] AutomataGraph automata_graph(const PointGenerationIntent&, const AutomataSettings&,
    const ClonerPlacementResult&);
[[nodiscard]] double automata_random(std::uint64_t seed, std::uint64_t cell, std::uint64_t tick) noexcept;
[[nodiscard]] double automata_signal(std::uint8_t state, const AutomataSettings&) noexcept;
[[nodiscard]] std::vector<std::uint8_t> automata_seed(const AutomataSettings&,
    std::span<const std::uint32_t> identities, std::span<const double> mask = {});
void automata_step(const AutomataGraph&, const AutomataSettings&, std::span<const std::uint32_t> identities,
    std::uint64_t tick, std::vector<std::uint8_t>& cells, std::span<const double> activity = {},
    std::span<const double> biases = {});
}  // namespace vecto::core
