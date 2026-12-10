#pragma once

#include "vecto/core/raster_transform.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
enum class LensModel : std::uint8_t { polynomial, fisheye };
enum class LensDirection : std::uint8_t { distort, correct };
enum class LensProjection : std::uint8_t { equidistant, equisolid };
enum class LensBounds : std::uint8_t { expand, crop };
enum class LensSection : std::uint8_t { basic, optics, anamorphic, fisheye, output };

template<class T> inline constexpr auto lens_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto lens_enum_names<LensModel> = std::array<std::string_view, 2>{"polynomial", "fisheye"};
template<> inline constexpr auto lens_enum_names<LensDirection> = std::array<std::string_view, 2>{"distort", "correct"};
template<> inline constexpr auto lens_enum_names<LensProjection> = std::array<std::string_view, 2>{"equidistant", "equisolid"};
template<> inline constexpr auto lens_enum_names<LensBounds> = std::array<std::string_view, 2>{"expand", "crop"};
template<class T> constexpr std::string_view lens_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < lens_enum_names<T>.size() ? lens_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_lens_enum(std::string_view value) {
  for (std::size_t i = 0; i < lens_enum_names<T>.size(); ++i)
    if (lens_enum_names<T>[i] == value) return static_cast<T>(i);
  return {};
}

// Friendly Distortion and Edge Curvature edit K1 and K2 directly.
// TYPE, MEMBER, DEFAULT, LOW, HIGH, DISPLAY SCALE, STEP, LABEL, SECTION, SPATIAL, NEUTRAL
#define VECTO_LENS_DISTORTION_PROPERTIES(V) \
  V(double, k1, 0., -1., 1., 100, 1, "Distortion", basic, true, 0) \
  V(double, k2, 0., -1., 1., 100, 1, "Edge Curvature", basic, true, 0) \
  V(double, center_x, 0., -1000000., 1000000., 1, 1, "Center X", basic, false, 0) \
  V(double, center_y, 0., -1000000., 1000000., 1, 1, "Center Y", basic, false, 0) \
  V(double, lens_scale, 1., .01, 100., 100, 1, "Lens Scale", basic, false, 1) \
  V(LensDirection, direction, LensDirection::distort, 0, 1, 1, 1, "Direction", basic, false, 0) \
  V(double, influence, 1., 0., 1., 100, 1, "Influence", basic, true, 0) \
  V(double, k3, 0., -1., 1., 1, .01, "K3", optics, true, 0) \
  V(double, p1, 0., -1., 1., 1, .01, "P1", optics, true, 0) \
  V(double, p2, 0., -1., 1., 1, .01, "P2", optics, true, 0) \
  V(double, squeeze, 1., .1, 10., 100, 1, "Anamorphic Squeeze", anamorphic, false, 1) \
  V(double, axis_angle, 0., -3600., 3600., 1, 1, "Axis Angle", anamorphic, false, 0) \
  V(LensModel, model, LensModel::polynomial, 0, 1, 1, 1, "Model", fisheye, false, 0) \
  V(LensProjection, projection, LensProjection::equidistant, 0, 1, 1, 1, "Projection", fisheye, false, 0) \
  V(double, fov, 120., 1., 179., 1, 1, "Field of View", fisheye, false, 1) \
  V(double, output_scale, 1., .01, 100., 100, 1, "Output Scale", output, false, 1) \
  V(double, max_expansion, 4., 1., 100., 100, 1, "Maximum Expansion", output, false, 1) \
  V(RasterTransformEdge, edge, RasterTransformEdge::transparent, 0, 3, 1, 1, "Edge Sampling", output, false, 0) \
  V(LensBounds, bounds, LensBounds::expand, 0, 1, 1, 1, "Output Bounds", output, false, 0)

struct LensDistortionSettings final {
#define VECTO_LENS_MEMBER(TYPE, MEMBER, DEFAULT, ...) TYPE MEMBER{DEFAULT};
  VECTO_LENS_DISTORTION_PROPERTIES(VECTO_LENS_MEMBER)
#undef VECTO_LENS_MEMBER
  friend bool operator==(const LensDistortionSettings&, const LensDistortionSettings&) = default;
};
struct LensDistortionPatch final {
#define VECTO_LENS_MEMBER(TYPE, MEMBER, ...) std::optional<TYPE> MEMBER;
  VECTO_LENS_DISTORTION_PROPERTIES(VECTO_LENS_MEMBER)
#undef VECTO_LENS_MEMBER
  friend bool operator==(const LensDistortionPatch&, const LensDistortionPatch&) = default;
};
struct LensDistortionProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale, step, neutral;
  LensSection section;
  bool spatial;
  std::span<const std::string_view> choices;
  double (*read)(const LensDistortionSettings&);
  void (*write)(LensDistortionSettings&, double);
  void (*patch)(LensDistortionPatch&, double);
};
[[nodiscard]] std::span<const LensDistortionProperty> lens_distortion_properties() noexcept;
[[nodiscard]] bool valid_lens_distortion(const LensDistortionSettings&) noexcept;
void apply_lens_distortion_patch(LensDistortionSettings&, const LensDistortionPatch&);
} // namespace vecto::core
