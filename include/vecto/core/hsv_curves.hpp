#pragma once
#include "vecto/core/noise.hpp"
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace vecto::core {
inline constexpr std::array<std::string_view, 6> kHsvCurveNames{
    "hue_hue", "hue_saturation", "hue_brightness", "luminance_saturation",
    "saturation_saturation", "saturation_brightness"};
inline constexpr std::array<std::string_view, 6> kHsvCurveLabels{
    "Hue → Hue", "Hue → Saturation", "Hue → Brightness", "Luminance → Saturation",
    "Saturation → Saturation", "Saturation → Brightness"};
inline constexpr std::array<std::string_view, 7> kHsvCurveFieldTargets{
    "hsv.hue_hue_amount", "hsv.hue_saturation_amount", "hsv.hue_brightness_amount",
    "hsv.luminance_saturation_amount", "hsv.saturation_saturation_amount",
    "hsv.saturation_brightness_amount", "hsv.hue_range_shift"};
struct HsvCurvesSettings final {
#define HSV_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "hsv_curves_fields.inc"
#undef HSV_FIELD
  // Signed offsets in [-1,1]: hue ×180 degrees, saturation ×100%, exposure ×4 stops
  // or HSV Value ×100 percentage points. No channel consumes another's output.
  std::array<std::vector<SplineProfilePoint>, 6> curves;
  friend bool operator==(const HsvCurvesSettings&, const HsvCurvesSettings&) = default;
};
struct HsvCurvesPatch final {
#define HSV_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "hsv_curves_fields.inc"
#undef HSV_FIELD
  friend bool operator==(const HsvCurvesPatch&, const HsvCurvesPatch&) = default;
};
struct HsvCurveEdit final {
  Uuid source_effect;
  std::size_t channel{};
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  // Explicit numeric edits also apply when equal to the primary displayed value.
  std::optional<std::pair<Uuid, std::string>> coordinate;
  friend bool operator==(const HsvCurveEdit&, const HsvCurveEdit&) = default;
};
void apply_hsv_curves_patch(HsvCurvesSettings&, const HsvCurvesPatch&);
[[nodiscard]] bool valid_hsv_curves(const HsvCurvesSettings&) noexcept;
[[nodiscard]] std::vector<SplineProfilePoint> default_hsv_curve(std::size_t channel = 0);
[[nodiscard]] std::string hsv_curve_point_field(std::size_t, const Uuid&, std::string_view);
[[nodiscard]] bool hsv_curve_field_used(std::size_t channel, std::string_view coordinate,
                                       std::size_t point, std::size_t count) noexcept;
void normalize_hsv_seam(std::vector<SplineProfilePoint>&) noexcept;
[[nodiscard]] std::array<double, 6> hsv_curve_amounts(const HsvCurvesSettings&) noexcept;
[[nodiscard]] std::array<bool, 6> hsv_curve_enabled(const HsvCurvesSettings&) noexcept;
// Hue channels use a periodic cubic interpolant. Endpoints represent the same knot;
// the shared seam tangent is horizontal, avoiding a red seam and overshoot.
[[nodiscard]] double sample_hsv_curve(const std::vector<SplineProfilePoint>&,
                                      double position, bool circular) noexcept;
[[nodiscard]] std::vector<SplineProfilePoint> hsv_curve_range(
    const std::vector<SplineProfilePoint>&, double center, double width, bool circular);
// Shared by Color Range Fields and analysis; RGB is straight, extended encoded sRGB.
[[nodiscard]] std::array<double, 3> rgb_hsv(std::array<double, 3>) noexcept;
} // namespace vecto::core
