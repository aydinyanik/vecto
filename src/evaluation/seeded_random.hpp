#pragma once

#include <cstdint>

// Deterministic seeded hashing shared by cloner placement and effector fields.
// Outputs are part of document determinism; do not change the constants.
namespace vecto::core::seeded_random {
inline std::uint32_t hash32(std::uint32_t value) noexcept {
  value = (value ^ (value >> 16)) * 0x21f0aaadu;
  value = (value ^ (value >> 15)) * 0x735a2d97u;
  return value ^ (value >> 15);
}

inline double random_unit(std::int32_t seed, std::uint32_t index,
                          std::uint32_t channel = 0, std::uint32_t attempt = 0) noexcept {
  const auto mixed = static_cast<std::uint32_t>(seed) ^
      ((index + 1) * 0x9e3779b1u) ^ ((channel + 1) * 0x85ebca6bu) ^
      ((attempt + 1) * 0xc2b2ae35u);
  return static_cast<double>(hash32(mixed)) / 4294967296.0;
}
}  // namespace vecto::core::seeded_random
