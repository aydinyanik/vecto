#pragma once

#include <array>
#include <string_view>

namespace vecto::core {

// Shared by validation, authored properties and inspectors. Discrete parameters
// are sampled with Step semantics, including seeds and neighbour counts.
#define VECTO_AUTOMATA_NUMBERS(X) \
  X(rule, "Rule", 0, 5, 0, true) \
  X(seed, "Seed", 0, 4294967295., 1, true) \
  X(density, "Initial Density", 0, 1, .3, false) \
  X(speed, "Steps per Second", 0, 120, 8, false) \
  X(start, "Start (s)", 0, 86400, 0, false) \
  X(states, "States", 3, 32, 4, true) \
  X(threshold, "Activation Threshold", 1, 64, 1, true) \
  X(probability, "Update Probability", 0, 1, 1, false) \
  X(bias, "State Bias", -1, 1, 0, false) \
  X(neighborhood, "Neighbourhood", 0, 5, 0, true) \
  X(boundary, "Boundary", 0, 1, 0, true) \
  X(radius, "Neighbour Radius", .001, 1e9, 64, false) \
  X(neighbors, "Nearest Neighbours", 1, 64, 6, true)

#define VECTO_AUTOMATA_RESPONSE_NUMBERS(X) \
  X(duration, "Transition (s)", 0, 3600, .25, false) \
  X(delay, "Delay (s)", 0, 3600, 0, false) \
  X(variation, "Timing Variation", 0, 1, 0, false) \
  X(seed, "Timing Seed", 0, 4294967295., 1, true)

struct AutomataSettings final {
#define VECTO_MEMBER(M, L, LOW, HIGH, D, I) double M{D};
  VECTO_AUTOMATA_NUMBERS(VECTO_MEMBER)
#undef VECTO_MEMBER
  friend bool operator==(const AutomataSettings&, const AutomataSettings&) = default;
};

struct AutomataResponseSettings final {
#define VECTO_MEMBER(M, L, LOW, HIGH, D, I) double M{D};
  VECTO_AUTOMATA_RESPONSE_NUMBERS(VECTO_MEMBER)
#undef VECTO_MEMBER
  friend bool operator==(const AutomataResponseSettings&, const AutomataResponseSettings&) = default;
};

template <class Settings> struct AutomataNumber final {
  std::string_view id, label;
  double minimum, maximum, initial;
  bool discrete;
  double Settings::*member;
};
inline constexpr AutomataNumber<AutomataSettings> kAutomataNumbers[]{
#define VECTO_SPEC(M, L, LOW, HIGH, D, I) {"automata." #M, L, LOW, HIGH, D, I, &AutomataSettings::M},
  VECTO_AUTOMATA_NUMBERS(VECTO_SPEC)
#undef VECTO_SPEC
};
inline constexpr AutomataNumber<AutomataResponseSettings> kAutomataResponseNumbers[]{
#define VECTO_SPEC(M, L, LOW, HIGH, D, I) {"field.automata." #M, L, LOW, HIGH, D, I, &AutomataResponseSettings::M},
  VECTO_AUTOMATA_RESPONSE_NUMBERS(VECTO_SPEC)
#undef VECTO_SPEC
};
inline constexpr std::array<std::string_view, 6> kAutomataRules{
    "Classic Life", "Brian's Brain", "Generations", "Cyclic Colour", "Excitable Waves", "Clustering"};
inline constexpr std::array<std::string_view, 6> kAutomataNeighborhoods{
    "Layout", "Grid: Eight", "Grid: Four", "Staggered: Six", "Radius", "Nearest"};
inline constexpr std::array<std::string_view, 2> kAutomataBoundaries{"Finite", "Wrap"};

[[nodiscard]] bool valid_automata(const AutomataSettings&) noexcept;
[[nodiscard]] bool valid_automata_response(const AutomataResponseSettings&) noexcept;

}  // namespace vecto::core
