#include "vecto/core/coordinate_space.hpp"

#include <cmath>
#include <type_traits>

namespace vecto::core {
namespace {
template<class T> constexpr auto labels = coordinate_enum_names<T>;
template<> constexpr auto labels<CoordinateSpace> = std::array<std::string_view, 12>{
    "Rectangular", "Polar", "Log-Polar", "Log-Spiral", "Bipolar", "Elliptic", "Parabolic",
    "Path / Curve", "Möbius", "Spherical", "Cylindrical", "Toroidal"};
template<> constexpr auto labels<CoordinateTransition> = std::array<std::string_view, 5>{
    "Direct", "Roll", "Arc", "Orbit", "Spiral"};
template<> constexpr auto labels<CoordinateArtwork> = std::array<std::string_view, 2>{"Stretch Artwork", "Move Pieces"};
template<> constexpr auto labels<CoordinatePattern> = std::array<std::string_view, 5>{
    "Squares", "Triangles", "Diamonds", "Hexagons", "Original Pixels"};
template<> constexpr auto labels<CoordinateContent> = std::array<std::string_view, 2>{"Original Artwork", "Sampled Color"};
template<> constexpr auto labels<CoordinateSampling> = std::array<std::string_view, 2>{"Smooth", "Crisp Pixels"};
template<> constexpr auto labels<CoordinateDirection> = std::array<std::string_view, 2>{"Clockwise", "Counterclockwise"};

#define VECTO_COORDINATE_DESCRIPTOR(TYPE, MEMBER, DEFAULT, LOW, HIGH, SCALE, STEP, LABEL, SECTION, SPATIAL, NEUTRAL) \
  CoordinateProperty{"coordinate_space." #MEMBER, LABEL, LOW, HIGH, static_cast<double>(DEFAULT), SCALE, STEP, NEUTRAL, \
      CoordinateSection::SECTION, std::is_integral_v<TYPE> || std::is_enum_v<TYPE>, std::is_same_v<TYPE, bool>, SPATIAL, labels<TYPE>, \
      [](const CoordinateSpaceSettings& s) { return static_cast<double>(s.MEMBER); }, \
      [](CoordinateSpaceSettings& s, double v) { s.MEMBER = static_cast<TYPE>(v); }, \
      [](CoordinateSpacePatch& p, double v) { p.MEMBER = static_cast<TYPE>(v); }},
constexpr std::array properties{VECTO_COORDINATE_PROPERTIES(VECTO_COORDINATE_DESCRIPTOR)};
#undef VECTO_COORDINATE_DESCRIPTOR
} // namespace

std::span<const CoordinateProperty> coordinate_properties() noexcept { return properties; }

bool valid_coordinate_space(const CoordinateSpaceSettings& s) noexcept {
  for (const auto& p : properties) {
    const double value = p.read(s);
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  return true;
}

void apply_coordinate_space_patch(CoordinateSpaceSettings& s, const CoordinateSpacePatch& p) {
#define VECTO_COORDINATE_APPLY(TYPE, MEMBER, ...) if (p.MEMBER) s.MEMBER = *p.MEMBER;
  VECTO_COORDINATE_PROPERTIES(VECTO_COORDINATE_APPLY)
#undef VECTO_COORDINATE_APPLY
}

bool coordinate_property_visible(const CoordinateProperty& p, const CoordinateSpaceSettings& s) noexcept {
  const auto id = p.id.substr(std::string_view("coordinate_space.").size());
  if (p.section == CoordinateSection::pieces) {
    if (s.artwork != CoordinateArtwork::pieces) return false;
    return id != "size" || s.pattern != CoordinatePattern::original_pixels;
  }
  if (id == "twist") return s.space == CoordinateSpace::log_spiral;
  if (id.starts_with("pole_") && id != "pole_limit")
    return s.space == CoordinateSpace::bipolar || s.space == CoordinateSpace::elliptic;
  if (id == "pole_limit") return s.space == CoordinateSpace::bipolar || s.space == CoordinateSpace::mobius;
  if (id.ends_with("_real") || id.ends_with("_imag")) return s.space == CoordinateSpace::mobius;
  if (id == "tilt" || id == "turn") return s.space >= CoordinateSpace::spherical;
  if (id == "tube") return s.space == CoordinateSpace::toroidal;
  if (id == "arc") return s.transition == CoordinateTransition::arc;
  if (id == "winding" || id == "radial_bias" || id == "twist_delay")
    return s.transition == CoordinateTransition::orbit || s.transition == CoordinateTransition::spiral;
  if (id == "direction") return s.transition == CoordinateTransition::arc ||
      s.transition == CoordinateTransition::orbit || s.transition == CoordinateTransition::spiral;
  if (id == "bend_lead") return s.transition == CoordinateTransition::roll;
  return true;
}
} // namespace vecto::core
