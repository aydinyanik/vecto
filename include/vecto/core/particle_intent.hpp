#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace vecto::core {
enum class ParticleDimension : std::uint8_t { planar, spatial };
enum class ParticleRegion : std::uint8_t { boundary, interior };
enum class ParticleDirection : std::uint8_t { tangent, curve_normal, custom, plane_normal };
enum class ParticleSide : std::uint8_t { left, right, both, outward, inward };
enum class ParticleSelection : std::uint8_t { sequential, random, weighted };
enum class ParticleOrientation : std::uint8_t { world, camera, velocity };
enum class ParticleDirectionSpace : std::uint8_t { source, artboard };

#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) \
  inline constexpr auto kParticle_##M = std::to_array<std::string_view>({__VA_ARGS__}); \
  inline std::string_view particle_##M##_name(T value) { \
    return kParticle_##M.at(static_cast<std::size_t>(value)); \
  } \
  inline std::optional<T> parse_particle_##M(std::string_view name) { \
    const auto found = std::ranges::find(kParticle_##M, name); \
    return found == kParticle_##M.end() ? std::nullopt : \
        std::optional{static_cast<T>(found - kParticle_##M.begin())}; \
  }
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE

struct ParticleBurst final {
  Uuid id{make_uuid_v7()};
  double frame{}, count{100};
  bool enabled{true};
  friend bool operator==(const ParticleBurst&, const ParticleBurst&) = default;
};
struct ParticlePrototypeBinding final {
  Uuid prototype;
  double weight{1};
  std::optional<Uuid> collision_proxy;
  friend bool operator==(const ParticlePrototypeBinding&, const ParticlePrototypeBinding&) = default;
};

// Only authored intent is stored here. Particle identities, birth templates,
// simulation state and solver handles belong to disposable evaluation resources.
struct ParticleIntent final {
  std::vector<Uuid> emitters;
  std::optional<Uuid> prototypes;
  std::vector<ParticlePrototypeBinding> prototype_bindings;
  std::vector<ParticleBurst> bursts;
  bool emission_enabled{true}, particle_collisions{true};
  bool use_document_gravity{false};
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) double M{D};
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) T M{T::D};
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
  Color color{255, 255, 255, 255};
  friend bool operator==(const ParticleIntent&, const ParticleIntent&) = default;
};

inline bool valid_particle_intent(const ParticleIntent& value) {
  if (!valid_color(value.color)) return false;
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH || \
      (I && std::floor(value.M) != value.M)) return false;
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) \
  if (static_cast<std::size_t>(value.M) >= kParticle_##M.size()) return false;
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
  if (value.emitters.size() > 256 || value.bursts.size() > 4096 ||
      value.prototype_bindings.size() > 4096 ||
      (value.prototypes && !is_uuid_v7(value.prototypes->text()))) return false;
  std::unordered_set<std::string> ids;
  for (const auto& id : value.emitters)
    if (!is_uuid_v7(id.text()) || !ids.insert(id.text()).second) return false;
  ids.clear();
  for (const auto& burst : value.bursts)
    if (!is_uuid_v7(burst.id.text()) || !ids.insert(burst.id.text()).second ||
        !std::isfinite(burst.frame) || std::abs(burst.frame) > 1000000 ||
        !std::isfinite(burst.count) || burst.count < 0 || burst.count > 10000000 ||
        std::floor(burst.count) != burst.count) return false;
  ids.clear();
  for (const auto& binding : value.prototype_bindings)
    if (!is_uuid_v7(binding.prototype.text()) || !ids.insert(binding.prototype.text()).second ||
        !std::isfinite(binding.weight) || binding.weight < 0 || binding.weight > 1000000 ||
        (binding.collision_proxy && !is_uuid_v7(binding.collision_proxy->text()))) return false;
  return true;
}
}  // namespace vecto::core
