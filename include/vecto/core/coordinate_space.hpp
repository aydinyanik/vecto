#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {

enum class CoordinateSpace : std::uint8_t {
  rectangular, polar, log_polar, log_spiral, bipolar, elliptic, parabolic,
  path, mobius, spherical, cylindrical, toroidal
};
enum class CoordinateTransition : std::uint8_t { direct, roll, arc, orbit, spiral };
enum class CoordinateArtwork : std::uint8_t { stretch, pieces };
enum class CoordinatePattern : std::uint8_t { squares, triangles, diamonds, hexagons, original_pixels };
enum class CoordinateContent : std::uint8_t { artwork, sampled_color };
enum class CoordinateSampling : std::uint8_t { smooth, crisp };
enum class CoordinateDirection : std::uint8_t { clockwise, counterclockwise };
enum class CoordinateSection : std::uint8_t { mapping, transition, pieces };

template<class T> inline constexpr auto coordinate_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto coordinate_enum_names<CoordinateSpace> =
    std::array<std::string_view, 12>{"rectangular", "polar", "log_polar", "log_spiral", "bipolar",
        "elliptic", "parabolic", "path", "mobius", "spherical", "cylindrical", "toroidal"};
template<> inline constexpr auto coordinate_enum_names<CoordinateTransition> =
    std::array<std::string_view, 5>{"direct", "roll", "arc", "orbit", "spiral"};
template<> inline constexpr auto coordinate_enum_names<CoordinateArtwork> =
    std::array<std::string_view, 2>{"stretch", "pieces"};
template<> inline constexpr auto coordinate_enum_names<CoordinatePattern> =
    std::array<std::string_view, 5>{"squares", "triangles", "diamonds", "hexagons", "original_pixels"};
template<> inline constexpr auto coordinate_enum_names<CoordinateContent> =
    std::array<std::string_view, 2>{"artwork", "sampled_color"};
template<> inline constexpr auto coordinate_enum_names<CoordinateSampling> =
    std::array<std::string_view, 2>{"smooth", "crisp"};
template<> inline constexpr auto coordinate_enum_names<CoordinateDirection> =
    std::array<std::string_view, 2>{"clockwise", "counterclockwise"};

template<class T> constexpr std::string_view coordinate_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < coordinate_enum_names<T>.size() ? coordinate_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_coordinate_enum(std::string_view value) {
  for (std::size_t i = 0; i < coordinate_enum_names<T>.size(); ++i)
    if (coordinate_enum_names<T>[i] == value) return static_cast<T>(i);
  return {};
}

// One schema supplies intent, patches, animation, persistence, validation, Fields
// and production controls. Positions/size/spacing use FX-owner local units;
// pole positions use fractions of the input's shorter half-extent.
// TYPE, MEMBER, DEFAULT, LOW, HIGH, DISPLAY SCALE, STEP, LABEL, SECTION, SPATIAL, NEUTRAL
#define VECTO_COORDINATE_PROPERTIES(V) \
  V(CoordinateSpace, space, CoordinateSpace::polar, 0, 11, 1, 1, "Space", mapping, false, 0) \
  V(CoordinateArtwork, artwork, CoordinateArtwork::stretch, 0, 1, 1, 1, "Artwork", mapping, false, 0) \
  V(CoordinateSampling, sampling, CoordinateSampling::smooth, 0, 1, 1, 1, "Sampling", mapping, false, 0) \
  V(double, center_x, 0., -1000000., 1000000., 1, 1, "Center X", mapping, true, 0) \
  V(double, center_y, 0., -1000000., 1000000., 1, 1, "Center Y", mapping, true, 0) \
  V(double, scale, 1., .001, 100., 100, 1, "Scale", mapping, true, 1) \
  V(double, rotation, 0., -3600., 3600., 1, 1, "Rotation", mapping, true, 0) \
  V(double, twist, 360., -3600., 3600., 1, 1, "Twist", mapping, true, 0) \
  V(double, pole_a_x, -.5, -4., 4., 100, 1, "Pole A X", mapping, true, -.5) \
  V(double, pole_a_y, 0., -4., 4., 100, 1, "Pole A Y", mapping, true, 0) \
  V(double, pole_b_x, .5, -4., 4., 100, 1, "Pole B X", mapping, true, .5) \
  V(double, pole_b_y, 0., -4., 4., 100, 1, "Pole B Y", mapping, true, 0) \
  V(double, pole_limit, .05, .001, 1., 100, 1, "Pole Limit", mapping, true, .05) \
  V(double, a_real, 1., -1000., 1000., 1, .01, "A Real", mapping, true, 1) \
  V(double, a_imag, 0., -1000., 1000., 1, .01, "A Imaginary", mapping, true, 0) \
  V(double, b_real, 0., -1000., 1000., 1, .01, "B Real", mapping, true, 0) \
  V(double, b_imag, 0., -1000., 1000., 1, .01, "B Imaginary", mapping, true, 0) \
  V(double, c_real, .35, -1000., 1000., 1, .01, "C Real", mapping, true, 0) \
  V(double, c_imag, 0., -1000., 1000., 1, .01, "C Imaginary", mapping, true, 0) \
  V(double, d_real, 1., -1000., 1000., 1, .01, "D Real", mapping, true, 1) \
  V(double, d_imag, 0., -1000., 1000., 1, .01, "D Imaginary", mapping, true, 0) \
  V(double, tilt, 30., -3600., 3600., 1, 1, "Surface Tilt", mapping, true, 0) \
  V(double, turn, 30., -3600., 3600., 1, 1, "Surface Turn", mapping, true, 0) \
  V(double, tube, .35, .01, .95, 100, 1, "Tube Size", mapping, true, .35) \
  V(CoordinateTransition, transition, CoordinateTransition::roll, 0, 4, 1, 1, "Transition", transition, false, 0) \
  V(double, progress, 1., 0., 1., 100, 1, "Progress", transition, true, 0) \
  V(double, influence, 1., 0., 1., 100, 1, "Influence", transition, true, 0) \
  V(double, arc, 1., -4., 4., 100, 1, "Arc Amount", transition, true, 0) \
  V(std::int32_t, winding, 1, 0, 8, 1, 1, "Winding", transition, false, 0) \
  V(CoordinateDirection, direction, CoordinateDirection::clockwise, 0, 1, 1, 1, "Direction", transition, false, 0) \
  V(double, radial_bias, 0., -1., 1., 100, 1, "Radial Bias", transition, true, 0) \
  V(double, bend_lead, 0., -.9, .9, 100, 1, "Bend Lead", transition, true, 0) \
  V(double, twist_delay, 0., 0., .9, 100, 1, "Twist Delay", transition, true, 0) \
  V(double, overshoot, 0., 0., 1., 100, 1, "Overshoot", transition, true, 0) \
  V(CoordinatePattern, pattern, CoordinatePattern::squares, 0, 4, 1, 1, "Pattern", pieces, false, 0) \
  V(double, size, 20., .01, 1000000., 1, 1, "Size", pieces, false, 0) \
  V(double, spacing, 0., 0., 1000000., 1, 1, "Spacing", pieces, true, 0) \
  V(bool, keep_shape, true, 0, 1, 1, 1, "Keep Shape", pieces, false, 0) \
  V(bool, follow_rotation, true, 0, 1, 1, 1, "Follow Rotation", pieces, false, 0) \
  V(CoordinateContent, content, CoordinateContent::artwork, 0, 1, 1, 1, "Content", pieces, false, 0)

struct CoordinateSpaceSettings final {
#define VECTO_COORDINATE_DECLARE(TYPE, MEMBER, DEFAULT, ...) TYPE MEMBER{DEFAULT};
  VECTO_COORDINATE_PROPERTIES(VECTO_COORDINATE_DECLARE)
#undef VECTO_COORDINATE_DECLARE
  friend bool operator==(const CoordinateSpaceSettings&, const CoordinateSpaceSettings&) = default;
};
struct CoordinateSpacePatch final {
#define VECTO_COORDINATE_DECLARE(TYPE, MEMBER, ...) std::optional<TYPE> MEMBER;
  VECTO_COORDINATE_PROPERTIES(VECTO_COORDINATE_DECLARE)
#undef VECTO_COORDINATE_DECLARE
  friend bool operator==(const CoordinateSpacePatch&, const CoordinateSpacePatch&) = default;
};
struct CoordinateProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale, step, neutral;
  CoordinateSection section;
  bool integral, boolean, spatial;
  std::span<const std::string_view> choices;
  double (*read)(const CoordinateSpaceSettings&);
  void (*write)(CoordinateSpaceSettings&, double);
  void (*patch)(CoordinateSpacePatch&, double);
};

[[nodiscard]] std::span<const CoordinateProperty> coordinate_properties() noexcept;
[[nodiscard]] bool coordinate_property_visible(const CoordinateProperty&, const CoordinateSpaceSettings&) noexcept;
[[nodiscard]] bool valid_coordinate_space(const CoordinateSpaceSettings&) noexcept;
void apply_coordinate_space_patch(CoordinateSpaceSettings&, const CoordinateSpacePatch&);

} // namespace vecto::core
