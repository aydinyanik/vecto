#pragma once
#include "vecto/core/document_value_types.hpp"
// PuppetPinType and PuppetEngine are shared with the game runtime (runtime/solver).
#include "../../../runtime/solver/include/vecto/core/puppet_types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Input of the Puppet mesh solver (src/modifiers/puppet_*), which the Rig Binding Mesh
// method builds from its Bones (rig_mesh_binding.cpp); never authored or saved.
// Pin types: vecto/core/puppet_types.hpp.
inline constexpr std::array<std::string_view, 5> kPuppetPinTypeNames{"position", "starch", "bend", "advanced",
                                                                      "overlap"};
[[nodiscard]] inline std::string_view puppet_pin_type_name(PuppetPinType type) noexcept {
  return kPuppetPinTypeNames[static_cast<std::size_t>(type)];
}
[[nodiscard]] inline std::optional<PuppetPinType> parse_puppet_pin_type(std::string_view text) noexcept {
  for (std::size_t i = 0; i < kPuppetPinTypeNames.size(); ++i)
    if (kPuppetPinTypeNames[i] == text) return static_cast<PuppetPinType>(i);
  return std::nullopt;
}

// PuppetEngine (vecto/core/puppet_types.hpp) animates with Step.
// Combined meshes all the artwork under the Puppet as one sheet (separate islands
// still get separate meshes); Per Object gives every object its own mesh, so
// overlapping parts move independently. Step.
enum class PuppetMeshMode : std::uint8_t { combined, per_object };
inline constexpr std::array<std::string_view, 2> kPuppetEngineNames{"rigid", "flexible"};
inline constexpr std::array<std::string_view, 2> kPuppetMeshModeNames{"combined", "per_object"};
[[nodiscard]] inline std::string_view puppet_engine_name(PuppetEngine value) noexcept {
  return kPuppetEngineNames[static_cast<std::size_t>(value)];
}
[[nodiscard]] inline std::optional<PuppetEngine> parse_puppet_engine(std::string_view text) noexcept {
  for (std::size_t i = 0; i < kPuppetEngineNames.size(); ++i)
    if (kPuppetEngineNames[i] == text) return static_cast<PuppetEngine>(i);
  return std::nullopt;
}
[[nodiscard]] inline std::string_view puppet_mesh_mode_name(PuppetMeshMode value) noexcept {
  return kPuppetMeshModeNames[static_cast<std::size_t>(value)];
}
[[nodiscard]] inline std::optional<PuppetMeshMode> parse_puppet_mesh_mode(std::string_view text) noexcept {
  for (std::size_t i = 0; i < kPuppetMeshModeNames.size(); ++i)
    if (kPuppetMeshModeNames[i] == text) return static_cast<PuppetMeshMode>(i);
  return std::nullopt;
}

// One pin, in the mesh's (modifier-local) space. `rest` is where it sits on the
// undeformed artwork.
struct PuppetPin final {
  Uuid id;
  std::string name;
  PuppetPinType type{PuppetPinType::position};
  Point rest{};
  Point position{};       // Position and Advanced: where the rest point goes
  double rotation{};      // Bend and Advanced: degrees, relative to rest
  double scale{1};        // Bend and Advanced: 1 = rest size
  double amount{0.5};     // Starch: 0..1 stiffness
  double extent{24};      // Starch and Overlap: radius of influence, in units
  double in_front{};      // -100..100, larger draws on top: an Overlap pin lifts its Extent, other
                          // pins (not Starch) set the depth of the artwork they hold
  bool enabled{true};
  friend bool operator==(const PuppetPin&, const PuppetPin&) = default;
};

struct PuppetIntent final {
  std::vector<PuppetPin> pins;
  std::uint32_t triangles{600};  // target triangle count of each mesh
  double expansion{4};           // mesh margin past the artwork, in units
  std::uint32_t refinement{12};  // Rigid solver iterations
  PuppetEngine engine{PuppetEngine::rigid};
  PuppetMeshMode mesh_mode{PuppetMeshMode::combined};
  // Jiggle (secondary motion): each vertex lags its pose on a damped spring whose
  // swing scales by `jiggle` (0 is off), starting at rest at the playback start less
  // the Pre-roll. Pins hold their surroundings still.
  double jiggle{};
  double jiggle_frequency{2.5};  // Hz
  double jiggle_damping{0.25};   // 1 settles without overshoot
  std::uint32_t jiggle_pre_roll{};  // frames
  friend bool operator==(const PuppetIntent&, const PuppetIntent&) = default;
};

inline constexpr std::uint32_t kMinimumPuppetTriangles = 16;
inline constexpr std::uint32_t kMaximumPuppetTriangles = 20000;
inline constexpr std::uint32_t kMaximumPuppetRefinement = 64;
inline constexpr double kMaximumPuppetExpansion = 1000;
inline constexpr double kMaximumPuppetJiggle = 4;
inline constexpr double kMinimumPuppetJiggleFrequency = 0.05, kMaximumPuppetJiggleFrequency = 30;
inline constexpr std::uint32_t kMaximumPuppetPreRoll = 3000;

}  // namespace vecto::core
