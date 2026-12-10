#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace vecto::core {
// The published members of an object (LF-4a population lights): a Cloner's
// occurrences, a particle emitter's particles, a generator's generated slots or a
// Group's children. They are read from what the evaluation pass already published;
// nothing is simulated or placed again.
enum class PopulationKind : std::uint8_t { none, cloner, particles, generator, group };
inline constexpr std::array<std::string_view, 5> population_kind_names{"none", "cloner", "particles", "generator",
                                                                       "group"};
[[nodiscard]] constexpr std::string_view population_kind_name(PopulationKind kind) noexcept {
  return std::size_t(kind) < population_kind_names.size() ? population_kind_names[std::size_t(kind)] : "none";
}

// One member: `identity` hashes the member's stable upstream identity (the clone
// occurrence, the particle identity, the generated slot or the child object), never its
// position in the list. Position is in world (artboard) units; colour and opacity are
// the member's evaluated paint colour and opacity; scale is its uniform scale.
struct PopulationMember final {
  std::uint64_t identity{};
  Point position{};
  Color color{255, 255, 255, 255};
  double opacity{1}, scale{1};
  friend bool operator==(const PopulationMember&, const PopulationMember&) = default;
};

struct PopulationMembers final {
  PopulationKind kind{PopulationKind::none};
  std::vector<PopulationMember> members; // upstream order
  friend bool operator==(const PopulationMembers&, const PopulationMembers&) = default;
};
} // namespace vecto::core
