#include "vecto/core/focus_blur.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace vecto::core {
namespace {

template <typename Enum, std::size_t Count>
std::string_view enum_name(Enum value, const std::array<std::string_view, Count>& names) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : std::string_view{};
}

template <typename Enum, std::size_t Count>
std::optional<Enum> parse_enum(std::string_view value, const std::array<std::string_view, Count>& names) noexcept {
  for (std::size_t index = 0; index < names.size(); ++index) {
    if (value == names[index]) {
      return static_cast<Enum>(index);
    }
  }
  return {};
}

bool equal_ignoring_case(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.size(); ++index) {
    const auto left = std::tolower(static_cast<unsigned char>(a[index]));
    const auto right = std::tolower(static_cast<unsigned char>(b[index]));
    if (left != right) {
      return false;
    }
  }
  return true;
}

}  // namespace

std::string_view focus_blur_depth_unit_name(FocusBlurDepthUnit value) noexcept {
  return enum_name(value, focus_blur_depth_unit_names);
}

std::optional<FocusBlurDepthUnit> parse_focus_blur_depth_unit(std::string_view value) noexcept {
  return parse_enum<FocusBlurDepthUnit>(value, focus_blur_depth_unit_names);
}

std::string_view focus_blur_view_name(FocusBlurView value) noexcept {
  return enum_name(value, focus_blur_view_names);
}

std::optional<FocusBlurView> parse_focus_blur_view(std::string_view value) noexcept {
  return parse_enum<FocusBlurView>(value, focus_blur_view_names);
}

std::string_view focus_blur_breathing_edge_name(FocusBlurBreathingEdge value) noexcept {
  return enum_name(value, focus_blur_breathing_edge_names);
}

std::optional<FocusBlurBreathingEdge> parse_focus_blur_breathing_edge(std::string_view value) noexcept {
  return parse_enum<FocusBlurBreathingEdge>(value, focus_blur_breathing_edge_names);
}

double focus_blur_unit_millimeters(FocusBlurDepthUnit unit) noexcept {
  switch (unit) {
    case FocusBlurDepthUnit::millimeters:
      return 1;
    case FocusBlurDepthUnit::centimeters:
      return 10;
    case FocusBlurDepthUnit::meters:
      return 1000;
    case FocusBlurDepthUnit::inches:
      return 25.4;
    case FocusBlurDepthUnit::feet:
      return 304.8;
  }
  return 10;
}

void apply_focus_blur_patch(FocusBlurSettings& value, const FocusBlurPatch& patch) {
  for (const auto& parameter : kFocusBlurParameters) {
    if (const auto& edit = patch.*parameter.patch) {
      value.*parameter.member = *edit;
    }
  }
  if (patch.blades) {
    value.blades = *patch.blades;
  }
  if (patch.depth_unit) {
    value.depth_unit = *patch.depth_unit;
  }
  if (patch.view) {
    value.view = *patch.view;
  }
  if (patch.breathing_edge) {
    value.breathing_edge = *patch.breathing_edge;
  }
}

bool valid_focus_blur(const FocusBlurSettings& value) noexcept {
  if (focus_blur_depth_unit_name(value.depth_unit).empty() || focus_blur_view_name(value.view).empty() ||
      focus_blur_breathing_edge_name(value.breathing_edge).empty() ||
      value.blades < 0 || value.blades > kFocusBlurMaximumBlades) {
    return false;
  }
  for (const auto& parameter : kFocusBlurParameters) {
    const double number = value.*parameter.member;
    if (!std::isfinite(number) || number < parameter.minimum || number > parameter.maximum) {
      return false;
    }
  }
  return true;
}

FocusBlurLens focus_blur_lens(const FocusBlurSettings& settings, double image_width_pixels) noexcept {
  // Thin lens, sensor at the image distance of the focus plane. The blur circle
  // diameter on the sensor is A * f / (s - f) * (1 - s / z) with aperture A = f / N.
  // s / z is unit-free, so the affine term stays in depth units: s / z = focus * w.
  const double unit = focus_blur_unit_millimeters(settings.depth_unit);
  const double f = settings.focal_length;
  const double focus = settings.focus_distance * unit;
  // A focus plane inside the focal length cannot be imaged; keep the function
  // continuous by bounding the denominator instead of switching behaviour.
  const double image_gap = std::max(focus - f, f * 1e-3);
  const double aperture = f / settings.f_stop;
  const double pixels_per_millimeter = image_width_pixels / settings.sensor_width;
  const double radius = 0.5 * aperture * f / image_gap * pixels_per_millimeter * settings.blur_scale;
  return {radius, radius * settings.focus_distance, settings.maximum_blur};
}

double focus_blur_breathing_scale(const FocusBlurSettings& settings) noexcept {
  if (settings.breathing == 0 || settings.focus_distance == settings.reference_distance) {
    return 1.0;
  }
  // Focused at s, the image sits at s * f / (s - f) behind the lens: the picture is
  // magnified by s / (s - f) against infinity focus. The gap is bounded as in the lens.
  const double unit = focus_blur_unit_millimeters(settings.depth_unit);
  const double f = settings.focal_length;
  const auto magnification = [f](double distance) { return distance / std::max(distance - f, f * 1e-3); };
  const double ratio = magnification(settings.focus_distance * unit) / magnification(settings.reference_distance * unit);
  const double scale = std::pow(ratio, settings.breathing);
  if (!std::isfinite(scale)) {
    return 1.0;
  }
  return std::clamp(scale, kFocusBlurMinimumBreathingScale, kFocusBlurMaximumBreathingScale);
}

double focus_blur_soft_clamp(double radius, double maximum) noexcept {
  const double knee = 0.7 * maximum;
  const double magnitude = std::abs(radius);
  if (magnitude <= knee) {
    return radius;
  }
  const double span = maximum - knee;
  const double clamped = knee + span * std::tanh((magnitude - knee) / span);
  return std::copysign(clamped, radius);
}

double focus_blur_radius(const FocusBlurLens& lens, double depth) noexcept {
  const double w = depth > 0 ? 1.0 / depth : 0.0;
  return focus_blur_soft_clamp(lens.gain - lens.slope * w, lens.maximum);
}

bool focus_blur_depth_pass_name(std::string_view pass) noexcept {
  constexpr std::array<std::string_view, 7> names{"depth", "z", "zdepth", "z_depth", "depth.z", "camera_depth", "viewz"};
  return std::any_of(names.begin(), names.end(), [pass](std::string_view name) { return equal_ignoring_case(pass, name); });
}

}  // namespace vecto::core
