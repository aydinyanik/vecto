#pragma once
// Focus Blur: the depth-pass Depth of Field FX (docs/features/depth-of-field.md).
// Authored lens intent only; the lens-independent scene and the blur live in the
// renderer.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// Unit of the depth pass values; Focus Distance is authored in the same unit.
enum class FocusBlurDepthUnit { millimeters, centimeters, meters, inches, feet };
inline constexpr std::array<std::string_view, 5> focus_blur_depth_unit_names{
    "millimeters", "centimeters", "meters", "inches", "feet"};
inline constexpr std::array<std::string_view, 5> focus_blur_depth_unit_labels{
    "Millimeters", "Centimeters", "Meters", "Inches", "Feet"};

// What the FX draws. Result is the lens output; the other views inspect the
// signed blur radius and the lens-independent layered scene.
enum class FocusBlurView { result, focus, layers, layer_0, layer_1, layer_2 };
inline constexpr std::array<std::string_view, 6> focus_blur_view_names{
    "result", "focus", "layers", "layer_0", "layer_1", "layer_2"};
inline constexpr std::array<std::string_view, 6> focus_blur_view_labels{
    "Result", "Focus", "Layers", "Background Layer", "Layer 1", "Layer 2"};

// How lens breathing fills the frame edges when it zooms out (scale below 1).
enum class FocusBlurBreathingEdge { mirror, clamp, transparent };
inline constexpr std::array<std::string_view, 3> focus_blur_breathing_edge_names{"mirror", "clamp", "transparent"};
inline constexpr std::array<std::string_view, 3> focus_blur_breathing_edge_labels{"Mirror", "Clamp", "Transparent"};

[[nodiscard]] std::string_view focus_blur_depth_unit_name(FocusBlurDepthUnit) noexcept;
[[nodiscard]] std::optional<FocusBlurDepthUnit> parse_focus_blur_depth_unit(std::string_view) noexcept;
[[nodiscard]] std::string_view focus_blur_view_name(FocusBlurView) noexcept;
[[nodiscard]] std::optional<FocusBlurView> parse_focus_blur_view(std::string_view) noexcept;
[[nodiscard]] std::string_view focus_blur_breathing_edge_name(FocusBlurBreathingEdge) noexcept;
[[nodiscard]] std::optional<FocusBlurBreathingEdge> parse_focus_blur_breathing_edge(std::string_view) noexcept;

// Millimeters per depth unit.
[[nodiscard]] double focus_blur_unit_millimeters(FocusBlurDepthUnit) noexcept;

struct FocusBlurSettings final {
  FocusBlurDepthUnit depth_unit{FocusBlurDepthUnit::centimeters};
  FocusBlurView view{FocusBlurView::result};
  double focus_distance{100};  // Depth units.
  double f_stop{2.8};
  double focal_length{50};     // Millimeters.
  double sensor_width{36};     // Millimeters, fitted to the depth image width.
  double blur_scale{1};        // Multiplies the physical radius.
  double maximum_blur{256};    // Output pixels (radius); soft clamp.
  // The iris. Below 3 Blades is a circle, up to kFocusBlurMaximumBlades. Sides run from
  // straight (Curvature 0) to the circle (1); Aspect narrows the iris, never widens it.
  std::int32_t blades{0};
  double blade_curvature{0.3};
  double rotation{0};          // Degrees, clockwise; 0 has a corner pointing up.
  double aspect{1};            // Width over height, fixed to the image.
  // Lens breathing: the frame scales with Focus Distance, exactly 1 at Reference Distance
  // (depth units). 1 is the thin lens; 0 is off, negative zooms out when focusing closer.
  double breathing{0};
  double reference_distance{100};
  FocusBlurBreathingEdge breathing_edge{FocusBlurBreathingEdge::mirror};
  friend bool operator==(const FocusBlurSettings&, const FocusBlurSettings&) = default;
};

struct FocusBlurPatch final {
  std::optional<FocusBlurDepthUnit> depth_unit;
  std::optional<FocusBlurView> view;
  std::optional<double> focus_distance, f_stop, focal_length, sensor_width, blur_scale, maximum_blur;
  std::optional<std::int32_t> blades;
  std::optional<double> blade_curvature, rotation, aspect;
  std::optional<double> breathing, reference_distance;
  std::optional<FocusBlurBreathingEdge> breathing_edge;
  friend bool operator==(const FocusBlurPatch&, const FocusBlurPatch&) = default;
};

struct FocusBlurParameter final {
  std::string_view property, label;
  double FocusBlurSettings::* member;
  std::optional<double> FocusBlurPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool field;
};

inline constexpr std::string_view kFocusBlurBladesProperty = "focus_blur.blades";
inline constexpr std::int32_t kFocusBlurMaximumBlades = 16;
// Every numeric lens parameter is a spatial Field target: the lens collapses to
// one per-pixel signed radius function, so a Field only changes its inputs. The iris
// parameters shape each source's footprint. Blades is an integer, outside this table,
// and also a Field target (effect_fields.hpp); a Field's value is rounded per source.
// Breathing scales the whole frame, so a per-pixel value would warp it: its two entries
// animate but are not Field targets.
inline constexpr std::size_t kFocusBlurIrisParameter = 6;  // The first iris entry below.
inline constexpr std::size_t kFocusBlurBreathingParameter = 9;  // The first breathing entry.
inline constexpr std::array<FocusBlurParameter, 11> kFocusBlurParameters{{
    {"focus_blur.focus_distance", "Focus Distance", &FocusBlurSettings::focus_distance,
     &FocusBlurPatch::focus_distance, 0.001, 1e7, 100, 1, 1, true},
    {"focus_blur.f_stop", "F-Stop", &FocusBlurSettings::f_stop, &FocusBlurPatch::f_stop,
     0.5, 128, 2.8, 1, 0.1, true},
    {"focus_blur.focal_length", "Focal Length", &FocusBlurSettings::focal_length,
     &FocusBlurPatch::focal_length, 1, 5000, 50, 1, 1, true},
    {"focus_blur.sensor_width", "Sensor Width", &FocusBlurSettings::sensor_width,
     &FocusBlurPatch::sensor_width, 1, 500, 36, 1, 0.1, true},
    {"focus_blur.blur_scale", "Blur Scale", &FocusBlurSettings::blur_scale, &FocusBlurPatch::blur_scale,
     0, 10, 1, 100, 1, true},
    {"focus_blur.maximum_blur", "Maximum Blur", &FocusBlurSettings::maximum_blur,
     &FocusBlurPatch::maximum_blur, 1, 1024, 256, 1, 1, true},
    {"focus_blur.blade_curvature", "Curvature", &FocusBlurSettings::blade_curvature,
     &FocusBlurPatch::blade_curvature, 0, 1, 0.3, 100, 1, true},
    {"focus_blur.rotation", "Rotation", &FocusBlurSettings::rotation, &FocusBlurPatch::rotation,
     -360, 360, 0, 1, 1, true},
    {"focus_blur.aspect", "Aspect", &FocusBlurSettings::aspect, &FocusBlurPatch::aspect,
     0.25, 4, 1, 1, 0.01, true},
    {"focus_blur.breathing", "Breathing", &FocusBlurSettings::breathing, &FocusBlurPatch::breathing,
     -2, 2, 0, 100, 1, false},
    {"focus_blur.reference_distance", "Reference Distance", &FocusBlurSettings::reference_distance,
     &FocusBlurPatch::reference_distance, 0.001, 1e7, 100, 1, 1, false},
}};

void apply_focus_blur_patch(FocusBlurSettings&, const FocusBlurPatch&);
[[nodiscard]] bool valid_focus_blur(const FocusBlurSettings&) noexcept;

// The thin lens as one affine function of w = 1/z (z in depth units):
// signed radius c(w) = gain - slope * w in output pixels before the soft clamp.
// Positive behind the focus plane, negative in front (mirrored pupil).
struct FocusBlurLens final {
  double gain{};
  double slope{};
  double maximum{};  // Soft clamp asymptote, output pixels.
};

// `image_width_pixels` is the depth image's width in output pixels; the sensor
// width is fitted to it.
[[nodiscard]] FocusBlurLens focus_blur_lens(const FocusBlurSettings&, double image_width_pixels) noexcept;

// C1 soft clamp: identity up to 0.7 * maximum, tanh-blended to the asymptote.
[[nodiscard]] double focus_blur_soft_clamp(double radius, double maximum) noexcept;

// Signed, clamped radius in output pixels for depth z (depth units, > 0).
[[nodiscard]] double focus_blur_radius(const FocusBlurLens&, double depth) noexcept;

// The breathing scale of the frame about the depth image's centre: the thin lens's
// magnification at Focus Distance over that at Reference Distance, raised to Breathing.
// Exactly 1 when Breathing is 0 or the two distances are equal; kept within
// [kFocusBlurMinimumBreathingScale, kFocusBlurMaximumBreathingScale].
inline constexpr double kFocusBlurMinimumBreathingScale = 0.5;
inline constexpr double kFocusBlurMaximumBreathingScale = 2.0;
[[nodiscard]] double focus_blur_breathing_scale(const FocusBlurSettings&) noexcept;

// Depth-pass names that Auto accepts as a depth source (case-insensitive).
[[nodiscard]] bool focus_blur_depth_pass_name(std::string_view pass) noexcept;

}  // namespace vecto::core
