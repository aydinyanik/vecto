#pragma once
// An area light: a one-sided rectangular emitter for the path tracer. The light is
// owner-keyed intent (Document::area_lights) on a Null; its placement is exclusively
// the owner's ordinary Transform. The rectangle is centred on the owner's origin in
// its local XY plane (Width along local X, Height along local Y) and emits along local
// +Z, the way a camera looks: away from the default camera, into the page. Lengths
// are document units (100 per metre in the renderer). Power is radiant watts at unit
// RGB; the color (and its alpha) modulate it.
#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/solid_intent.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace vecto::core {
inline constexpr std::string_view kAreaLightPrefix = "area_light.";
inline constexpr std::string_view kAreaLightColor = "area_light.color";
inline constexpr std::string_view kAreaLightPower = "area_light.power";
inline constexpr std::string_view kAreaLightWidth = "area_light.width";
inline constexpr std::string_view kAreaLightHeight = "area_light.height";
inline constexpr std::string_view kAreaLightSpread = "area_light.spread";
inline constexpr std::string_view kAreaLightScrim = "area_light.scrim";
inline constexpr std::string_view kAreaLightFeather = "area_light.feather";
inline constexpr std::string_view kAreaLightTiltHorizontal = "area_light.tilt_horizontal";
inline constexpr std::string_view kAreaLightTiltVertical = "area_light.tilt_vertical";

struct AreaLightIntent final {
  Uuid owner;
  Color color{1, 1, 1, 1, ColorSpace::linear_srgb};
  // About 13.3 W/(sr m²) over the default 6 x 4 m panel. In the 100 px = 1 m frame the
  // default light on a Full HD board sits 11 m from its centre; there 1 kW gives a
  // default-material face about 0.6 linear radiance on its own (the lab's 452 W, made
  // for metre-sized scenes, gave 0.27). See docs/features/solids-3d.md §6a.
  double power{1000};
  double width{600}, height{400};
  double spread{180};  // Full emission cone in degrees; zero is collimated.
  bool scrim{};        // A diffusion scrim: Feather and the Tilts shape its brightness.
  double feather{65};  // Percentage of each half-extent softened inward.
  double tilt_horizontal{}, tilt_vertical{};  // Signed scrim gradients, degrees.
  friend bool operator==(const AreaLightIntent&, const AreaLightIntent&) = default;
};

// The numeric properties, their inclusive ranges and their members.
inline constexpr std::array kAreaLightNumbers{
    SolidNumber{kAreaLightPower, 0.0, 1000000.0},
    SolidNumber{kAreaLightWidth, 0.01, 1000000.0},
    SolidNumber{kAreaLightHeight, 0.01, 1000000.0},
    SolidNumber{kAreaLightSpread, 0.0, 180.0},
    SolidNumber{kAreaLightFeather, 0.0, 100.0},
    SolidNumber{kAreaLightTiltHorizontal, -90.0, 90.0},
    SolidNumber{kAreaLightTiltVertical, -90.0, 90.0},
};
// The member of kAreaLightNumbers[index].
template <class Light>
[[nodiscard]] constexpr auto* area_light_number_member(Light& light, std::size_t index) noexcept {
  switch (index) {
    case 0: return &light.power;
    case 1: return &light.width;
    case 2: return &light.height;
    case 3: return &light.spread;
    case 4: return &light.feather;
    case 5: return &light.tilt_horizontal;
    default: return &light.tilt_vertical;
  }
}

[[nodiscard]] constexpr bool area_light_property(std::string_view id) noexcept {
  return id.starts_with(kAreaLightPrefix);
}

// Where Create Area Light puts a new light for an artboard of `width` x `height`
// (artboard spatial coordinates: X right, Y down, Z away from the default camera):
// on the artboard's top edge, half the artboard's longer side in front of the page
// (inside a default camera's view), tilted about X so its +Z emission axis meets the
// artboard centre.
struct AreaLightPlacement final {
  double x{}, y{}, z{};
  double rotation_x{};  // Degrees; Rotation X maps local +Z to (0, -sin, cos).
};
[[nodiscard]] inline AreaLightPlacement area_light_default_placement(double width, double height) noexcept {
  const double above = height * 0.5, front = std::max(width, height) * 0.5;
  constexpr double kDegrees = 57.29577951308232;
  return {width * 0.5, height * 0.5 - above, -front, -std::atan2(above, front) * kDegrees};
}

[[nodiscard]] inline bool valid_area_light(const AreaLightIntent& light) noexcept {
  if (!valid_color(light.color)) return false;
  for (std::size_t index = 0; index < kAreaLightNumbers.size(); ++index) {
    const double value = *area_light_number_member(light, index);
    if (!std::isfinite(value) || value < kAreaLightNumbers[index].minimum || value > kAreaLightNumbers[index].maximum)
      return false;
  }
  return true;
}
}  // namespace vecto::core
