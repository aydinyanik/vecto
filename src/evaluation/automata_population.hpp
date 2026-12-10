#pragma once
#include "automata_field_response.hpp"
#include "automata_simulation.hpp"
#include "cloner_placement_evaluator.hpp"
#include <functional>
#include <map>
#include <string_view>

namespace vecto::core {
// Fixed-clock cellular population shared by the hierarchy Automata generator and
// the graph Automata node. Both drive the same reset, seeding, stepping and
// response-transition code so equal inputs produce bit-identical cell state.
inline constexpr double kAutomataClock = 120.0;
inline constexpr std::size_t kAutomataPopulationLimit = 8;
inline constexpr std::size_t kAutomataPopulationBytes = 64 * 1024 * 1024;
struct AutomataPopulation final {
  Uuid document;
  std::uint64_t revision{}, clock{}, generation{};
  double phase{};
  bool initialized{};
  AutomataSettings settings;
  ClonerPlacementResult placements;
  AutomataGraph graph;
  std::vector<std::uint8_t> cells;
  std::vector<AutomataFieldResponse> responses;
  [[nodiscard]] std::size_t bytes() const;
};
// Per-member Field mask for a simulation setting; empty when no mask applies.
using AutomataMask = std::function<std::vector<double>(double base, std::string_view property, double minimum)>;
[[nodiscard]] std::uint64_t automata_clock_target(double seconds);
// Automata Data sources reachable through the generator's Effectors, in
// assignment, layer and source traversal order.
[[nodiscard]] std::vector<Uuid> automata_response_sources(const Document& sampled, const Document& authored,
    const GenerateModifierIntent& intent);
// Advances one fixed-clock sample. `initial` seeds without stepping.
[[nodiscard]] bool advance_automata_population(AutomataPopulation&, const Document& sampled,
    const Document& authored, const GenerateModifierIntent& intent, const ClonerPlacementResult& placements,
    const AutomataMask& mask, double time, bool initial, std::optional<std::string>& warning);
[[nodiscard]] std::shared_ptr<AutomataSnapshot> automata_population_snapshot(const AutomataPopulation&,
    const Document& document, const Uuid& owner, const ClonerPlacementResult& current, double seconds);
// Keeps at most eight populations / 64 MiB, preferring to retain `keep`.
void trim_automata_populations(std::map<std::string, AutomataPopulation>&, const std::string& keep);
}  // namespace vecto::core
