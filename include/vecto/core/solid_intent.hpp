#pragma once
// A 3D solid tag: an object's filled area made into a closed solid for the path
// tracer. The tag is owner-keyed intent (Document::solids); the source object stays
// ordinary editable 2D artwork, shown as its 2.5D card while the tracer is off.
#include "vecto/core/ambient_occlusion_intent.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/ray_visibility_intent.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
inline constexpr std::string_view kSolidPrefix = "solid.";
inline constexpr std::string_view kSolidMode = "solid.mode";
inline constexpr std::string_view kSolidDirection = "solid.direction";
inline constexpr std::string_view kSolidDepth = "solid.depth";
inline constexpr std::string_view kSolidBevelRadius = "solid.bevel_radius";
inline constexpr std::string_view kSolidSmoothing = "solid.smoothing";
inline constexpr std::string_view kSolidAngleLimit = "solid.angle_limit";
inline constexpr std::string_view kSolidSmoothingAngle = "solid.smoothing_angle";
inline constexpr std::string_view kSolidInflateAmount = "solid.inflate_amount";
inline constexpr std::string_view kSolidBaseColor = "solid.material.base_color";
inline constexpr std::string_view kSolidRoughness = "solid.material.roughness";
inline constexpr std::string_view kSolidMetalness = "solid.material.metalness";
inline constexpr std::string_view kSolidCoat = "solid.material.coat";
inline constexpr std::string_view kSolidTransmission = "solid.material.transmission";
inline constexpr std::string_view kSolidIor = "solid.material.ior";
inline constexpr std::string_view kSolidSubsurfaceWeight = "solid.material.subsurface_weight";
inline constexpr std::string_view kSolidSubsurfaceRadius = "solid.material.subsurface_radius";
inline constexpr std::string_view kSolidAoStrength = "solid.ao.strength";
inline constexpr std::string_view kSolidAoRadius = "solid.ao.radius";
// Whether the 3D Layer's shadows reach the solid in its raster preview (gaussian-splats.md 7, GS-007).
inline constexpr std::string_view kSolidReceiveShadows = "solid.receive_shadows";

// Extrude: a slab of Depth with an optional rounded Bevel. Inflate: a pillow whose
// height follows the distance to the outline.
enum class SolidMode : std::uint8_t { extrude, inflate };
// Forward rests the solid on the artboard plane and grows it toward the camera;
// Both centres it on the plane.
enum class SolidDirection : std::uint8_t { forward, both };
// Vertex normal weighting of smooth shading.
enum class SolidSmoothing : std::uint8_t { angle, area, angle_area, square_area };

[[nodiscard]] constexpr std::string_view solid_mode_name(SolidMode mode) noexcept {
  return mode == SolidMode::inflate ? "inflate" : "extrude";
}
[[nodiscard]] constexpr std::optional<SolidMode> parse_solid_mode(std::string_view name) noexcept {
  if (name == "extrude") return SolidMode::extrude;
  if (name == "inflate") return SolidMode::inflate;
  return std::nullopt;
}
[[nodiscard]] constexpr std::string_view solid_direction_name(SolidDirection direction) noexcept {
  return direction == SolidDirection::both ? "both" : "forward";
}
[[nodiscard]] constexpr std::optional<SolidDirection> parse_solid_direction(std::string_view name) noexcept {
  if (name == "forward") return SolidDirection::forward;
  if (name == "both") return SolidDirection::both;
  return std::nullopt;
}
[[nodiscard]] constexpr std::string_view solid_smoothing_name(SolidSmoothing mode) noexcept {
  switch (mode) {
    case SolidSmoothing::angle: return "angle";
    case SolidSmoothing::area: return "area";
    case SolidSmoothing::angle_area: return "angle_area";
    case SolidSmoothing::square_area: return "square_area";
  }
  return {};
}
[[nodiscard]] constexpr std::optional<SolidSmoothing> parse_solid_smoothing(std::string_view name) noexcept {
  for (const auto mode : {SolidSmoothing::angle, SolidSmoothing::area, SolidSmoothing::angle_area,
                          SolidSmoothing::square_area})
    if (name == solid_smoothing_name(mode)) return mode;
  return std::nullopt;
}

// Surface appearance, independent of the solid's geometry.
struct SolidMaterialIntent final {
  // Independently tagged source color; alpha is coverage, not transmission.
  Color base_color{0.8, 0.8, 0.8, 1.0, ColorSpace::linear_srgb};
  double roughness{0.35};
  double metalness{};
  double coat{};
  double transmission{};
  double ior{1.5};
  double subsurface_weight{};
  double subsurface_radius{10.0};  // Scattering distance in document units; base color tints it.
  friend bool operator==(const SolidMaterialIntent&, const SolidMaterialIntent&) = default;
};

// Lengths are document units; renderer adapters own the conversion to their world.
struct SolidIntent final {
  Uuid owner;
  SolidMode mode{SolidMode::extrude};
  SolidDirection direction{SolidDirection::forward};
  double depth{50.0};
  double bevel_radius{};
  SolidSmoothing smoothing{SolidSmoothing::angle};
  bool angle_limit{true};
  double smoothing_angle{45.0};  // Maximum angle between smoothly shaded faces, in degrees.
  double inflate_amount{50.0};   // Maximum height of the inflated surface.
  SolidMaterialIntent material;
  AmbientOcclusionIntent ao;
  // Off: Gaussian Splat shadows and the raster preview's mesh shadows leave this solid unshaded
  // (the path tracer still shadows it physically).
  bool receive_shadows{true};
  // Which rays see the solid (ray_visibility_intent.hpp).
  RayVisibilityIntent visibility;
  friend bool operator==(const SolidIntent&, const SolidIntent&) = default;
};

// The numeric properties, their inclusive ranges and their members.
struct SolidNumber final {
  std::string_view id;
  double minimum, maximum;
};
inline constexpr std::array kSolidNumbers{
    SolidNumber{kSolidDepth, 0.01, 1000000.0},
    SolidNumber{kSolidBevelRadius, 0.0, 1000000.0},
    SolidNumber{kSolidSmoothingAngle, 0.0, 180.0},
    SolidNumber{kSolidInflateAmount, 0.01, 1000000.0},
    SolidNumber{kSolidRoughness, 0.0, 1.0},
    SolidNumber{kSolidMetalness, 0.0, 1.0},
    SolidNumber{kSolidCoat, 0.0, 1.0},
    SolidNumber{kSolidTransmission, 0.0, 1.0},
    SolidNumber{kSolidIor, 1.0, 3.0},
    SolidNumber{kSolidSubsurfaceWeight, 0.0, 1.0},
    SolidNumber{kSolidSubsurfaceRadius, 0.01, 1000000.0},
    SolidNumber{kSolidAoStrength, 0.0, 1.0},
    SolidNumber{kSolidAoRadius, 0.0, 1000000.0},
};
// The member of kSolidNumbers[index].
template <class Solid>
[[nodiscard]] constexpr auto* solid_number_member(Solid& solid, std::size_t index) noexcept {
  switch (index) {
    case 0: return &solid.depth;
    case 1: return &solid.bevel_radius;
    case 2: return &solid.smoothing_angle;
    case 3: return &solid.inflate_amount;
    case 4: return &solid.material.roughness;
    case 5: return &solid.material.metalness;
    case 6: return &solid.material.coat;
    case 7: return &solid.material.transmission;
    case 8: return &solid.material.ior;
    case 9: return &solid.material.subsurface_weight;
    case 10: return &solid.material.subsurface_radius;
    case 11: return &solid.ao.strength;
    default: return &solid.ao.radius;
  }
}

[[nodiscard]] constexpr bool solid_property(std::string_view id) noexcept { return id.starts_with(kSolidPrefix); }

[[nodiscard]] inline bool valid_solid(const SolidIntent& solid) noexcept {
  if (static_cast<std::uint8_t>(solid.mode) > static_cast<std::uint8_t>(SolidMode::inflate) ||
      static_cast<std::uint8_t>(solid.direction) > static_cast<std::uint8_t>(SolidDirection::both) ||
      solid_smoothing_name(solid.smoothing).empty() || !valid_color(solid.material.base_color) ||
      !valid_ambient_occlusion(solid.ao))
    return false;
  for (std::size_t index = 0; index < kSolidNumbers.size(); ++index) {
    const double value = *solid_number_member(solid, index);
    if (!std::isfinite(value) || value < kSolidNumbers[index].minimum || value > kSolidNumbers[index].maximum)
      return false;
  }
  return true;
}
}  // namespace vecto::core
