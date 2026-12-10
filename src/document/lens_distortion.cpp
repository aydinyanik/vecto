#include "vecto/core/lens_distortion.hpp"
#include <cmath>

namespace vecto::core {
namespace {
template<class T> constexpr auto labels = lens_enum_names<T>;
template<> constexpr auto labels<LensModel> = std::array<std::string_view, 2>{"Polynomial", "Fisheye"};
template<> constexpr auto labels<LensDirection> = std::array<std::string_view, 2>{"Distort", "Correct"};
template<> constexpr auto labels<LensProjection> = std::array<std::string_view, 2>{"Equidistant", "Equisolid"};
template<> constexpr auto labels<LensBounds> = std::array<std::string_view, 2>{"Expand", "Crop to Input"};
template<> constexpr auto labels<RasterTransformEdge> = std::array<std::string_view, 4>{"Transparent", "Clamp", "Repeat", "Mirror"};
#define VECTO_LENS_DESCRIPTOR(TYPE, MEMBER, DEFAULT, LOW, HIGH, SCALE, STEP, LABEL, SECTION, SPATIAL, NEUTRAL) \
  LensDistortionProperty{"lens_distortion." #MEMBER, LABEL, LOW, HIGH, static_cast<double>(DEFAULT), SCALE, STEP, NEUTRAL, \
      LensSection::SECTION, SPATIAL, labels<TYPE>, \
      [](const LensDistortionSettings& s) { return static_cast<double>(s.MEMBER); }, \
      [](LensDistortionSettings& s, double v) { s.MEMBER = static_cast<TYPE>(v); }, \
      [](LensDistortionPatch& p, double v) { p.MEMBER = static_cast<TYPE>(v); }},
constexpr std::array properties{VECTO_LENS_DISTORTION_PROPERTIES(VECTO_LENS_DESCRIPTOR)};
#undef VECTO_LENS_DESCRIPTOR
}
std::span<const LensDistortionProperty> lens_distortion_properties() noexcept { return properties; }
bool valid_lens_distortion(const LensDistortionSettings& s) noexcept {
  for (const auto& p : properties) {
    const double value = p.read(s);
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  return true;
}
void apply_lens_distortion_patch(LensDistortionSettings& s, const LensDistortionPatch& p) {
#define VECTO_LENS_APPLY(TYPE, MEMBER, ...) if (p.MEMBER) s.MEMBER = *p.MEMBER;
  VECTO_LENS_DISTORTION_PROPERTIES(VECTO_LENS_APPLY)
#undef VECTO_LENS_APPLY
}
} // namespace vecto::core
