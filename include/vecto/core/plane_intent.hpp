#pragma once
// A shadow catcher: a camera-invisible plane that receives the shadows (and added
// light) of 3D solids for the path tracer. The plane is owner-keyed intent
// (Document::planes) on a Null; its placement is exclusively the owner's ordinary
// Transform. The plane is centred on the owner's origin in its local XY plane
// (Width along local X, Height along local Y); its front faces local -Z, toward the
// default camera. Lengths are document units.
#include "vecto/core/ambient_occlusion_intent.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/solid_intent.hpp"

#include <array>
#include <cmath>
#include <string_view>

namespace vecto::core {
inline constexpr std::string_view kPlanePrefix = "plane.";
inline constexpr std::string_view kPlaneWidth = "plane.width";
inline constexpr std::string_view kPlaneHeight = "plane.height";
inline constexpr std::string_view kPlaneOpacity = "plane.opacity";
inline constexpr std::string_view kPlaneShadowsOnTransparent = "plane.shadows_on_transparent";
inline constexpr std::string_view kPlaneBaseColor = "plane.material.base_color";
inline constexpr std::string_view kPlaneRoughness = "plane.material.roughness";
inline constexpr std::string_view kPlaneMetalness = "plane.material.metalness";
inline constexpr std::string_view kPlaneCoat = "plane.material.coat";
inline constexpr std::string_view kPlaneTransmission = "plane.material.transmission";
inline constexpr std::string_view kPlaneIor = "plane.material.ior";
inline constexpr std::string_view kPlaneSubsurfaceWeight = "plane.material.subsurface_weight";
inline constexpr std::string_view kPlaneSubsurfaceRadius = "plane.material.subsurface_radius";
inline constexpr std::string_view kPlaneAoStrength = "plane.ao.strength";
inline constexpr std::string_view kPlaneAoRadius = "plane.ao.radius";

// A matte receiver: a catcher shows shadows, not glossy reflections, by default.
[[nodiscard]] constexpr SolidMaterialIntent default_catcher_material() noexcept {
  SolidMaterialIntent material;
  material.roughness = 1.0;
  return material;
}

struct PlaneIntent final {
  Uuid owner;
  double width{1000.0};
  double height{1000.0};
  // Coverage of the receiver: scales its shadows and how much light it blocks.
  double opacity{1.0};
  // On: shadows also darken transparent areas of the canvas (they gain alpha). Off:
  // shadows only darken artwork traced behind the catcher.
  bool shadows_on_transparent{true};
  SolidMaterialIntent material{default_catcher_material()};
  AmbientOcclusionIntent ao;
  friend bool operator==(const PlaneIntent&, const PlaneIntent&) = default;
};

// The numeric properties, their inclusive ranges and their members.
inline constexpr std::array kPlaneNumbers{
    SolidNumber{kPlaneWidth, 0.01, 1000000.0},
    SolidNumber{kPlaneHeight, 0.01, 1000000.0},
    SolidNumber{kPlaneOpacity, 0.0, 1.0},
    SolidNumber{kPlaneRoughness, 0.0, 1.0},
    SolidNumber{kPlaneMetalness, 0.0, 1.0},
    SolidNumber{kPlaneCoat, 0.0, 1.0},
    SolidNumber{kPlaneTransmission, 0.0, 1.0},
    SolidNumber{kPlaneIor, 1.0, 3.0},
    SolidNumber{kPlaneSubsurfaceWeight, 0.0, 1.0},
    SolidNumber{kPlaneSubsurfaceRadius, 0.01, 1000000.0},
    SolidNumber{kPlaneAoStrength, 0.0, 1.0},
    SolidNumber{kPlaneAoRadius, 0.0, 1000000.0},
};
// The member of kPlaneNumbers[index].
template <class Plane>
[[nodiscard]] constexpr auto* plane_number_member(Plane& plane, std::size_t index) noexcept {
  switch (index) {
    case 0: return &plane.width;
    case 1: return &plane.height;
    case 2: return &plane.opacity;
    case 3: return &plane.material.roughness;
    case 4: return &plane.material.metalness;
    case 5: return &plane.material.coat;
    case 6: return &plane.material.transmission;
    case 7: return &plane.material.ior;
    case 8: return &plane.material.subsurface_weight;
    case 9: return &plane.material.subsurface_radius;
    case 10: return &plane.ao.strength;
    default: return &plane.ao.radius;
  }
}

[[nodiscard]] constexpr bool plane_property(std::string_view id) noexcept { return id.starts_with(kPlanePrefix); }

[[nodiscard]] inline bool valid_plane(const PlaneIntent& plane) noexcept {
  if (!valid_color(plane.material.base_color) || !valid_ambient_occlusion(plane.ao)) return false;
  for (std::size_t index = 0; index < kPlaneNumbers.size(); ++index) {
    const double value = *plane_number_member(plane, index);
    if (!std::isfinite(value) || value < kPlaneNumbers[index].minimum || value > kPlaneNumbers[index].maximum)
      return false;
  }
  return true;
}

// One-shot catcher placements: the five inner faces of the box around 3D objects.
// Behind is the back face (parallel to the page, away from the default camera);
// Under/Top are the bottom/top faces and Left/Right the side faces, perpendicular to
// the page. Each faces the inside of the box.
enum class CatcherPlacement : std::uint8_t { under, behind, left, right, top };
}  // namespace vecto::core
