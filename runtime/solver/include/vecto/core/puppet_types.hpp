#pragma once

#include <cstdint>

namespace vecto::core {

// Position pins drag the mesh; Starch pins stiffen the mesh around them; Bend pins set
// the rotation and scale of the mesh around them while other pins place it; Advanced
// pins do both; Overlap pins lift the mesh around them in front of (or behind) other folds.
enum class PuppetPinType : std::uint8_t { position, starch, bend, advanced, overlap };

[[nodiscard]] constexpr bool puppet_pin_places(PuppetPinType type) noexcept {
  return type == PuppetPinType::position || type == PuppetPinType::advanced;
}
[[nodiscard]] constexpr bool puppet_pin_turns(PuppetPinType type) noexcept {
  return type == PuppetPinType::bend || type == PuppetPinType::advanced;
}

// Rigid keeps each triangle's shape (as-rigid-as-possible); Flexible only keeps its
// angles, so the mesh may grow and shrink locally (as-similar-as-possible).
enum class PuppetEngine : std::uint8_t { rigid, flexible };

}  // namespace vecto::core
