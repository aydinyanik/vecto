#pragma once
#include "vecto/core/optical_flow_estimation.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
namespace vecto::core {
enum class OpticalFlowMode : std::uint8_t { per_frame, accumulated };
enum class OpticalFlowOutput : std::uint8_t { magnitude, direction, x, y, confidence };
// Accumulated indexing: Forward at reference positions (moves members/points),
// Inverse at current positions (inverse-sampled rasters). Auto picks per consumer.
enum class OpticalFlowMap : std::uint8_t { automatic, forward, inverse };
enum class OpticalFlowLostContent : std::uint8_t { hold, zero };
enum class OpticalFlowCameraMotion : std::uint8_t { keep, translation, similarity };
enum class OpticalFlowTimeBase : std::uint8_t { timeline_frame, source_frame };
enum class OpticalFlowResolution : std::uint8_t { low, medium, high };
// Accumulated: re-measures against the reference every N frames.
enum class OpticalFlowDriftCorrection : std::uint8_t { off, every_8, every_16, every_32 };

template <class T> inline constexpr auto optical_flow_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto optical_flow_names<OpticalFlowMode> =
    std::array<std::string_view, 2>{"per_frame", "accumulated"};
template <> inline constexpr auto optical_flow_names<OpticalFlowMap> =
    std::array<std::string_view, 3>{"auto", "forward", "inverse"};
template <> inline constexpr auto optical_flow_names<OpticalFlowLostContent> =
    std::array<std::string_view, 2>{"hold", "zero"};
template <> inline constexpr auto optical_flow_names<OpticalFlowOutput> =
    std::array<std::string_view, 5>{"magnitude", "direction", "x", "y", "confidence"};
template <> inline constexpr auto optical_flow_names<OpticalFlowCameraMotion> =
    std::array<std::string_view, 3>{"keep", "translation", "similarity"};
template <> inline constexpr auto optical_flow_names<OpticalFlowTimeBase> =
    std::array<std::string_view, 2>{"timeline_frame", "source_frame"};
template <> inline constexpr auto optical_flow_names<OpticalFlowResolution> =
    std::array<std::string_view, 3>{"low", "medium", "high"};
template <> inline constexpr auto optical_flow_names<OpticalFlowDriftCorrection> =
    std::array<std::string_view, 4>{"off", "8", "16", "32"};
template <> inline constexpr auto optical_flow_names<OpticalFlowQuality> =
    std::array<std::string_view, 3>{"fast", "balanced", "best"};
template <class T> constexpr std::string_view optical_flow_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < optical_flow_names<T>.size() ? optical_flow_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_optical_flow(std::string_view text) noexcept {
  for (std::size_t i = 0; i < optical_flow_names<T>.size(); ++i)
    if (text == optical_flow_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}

struct OpticalFlowFieldSettings final {
  OpticalFlowMode mode{OpticalFlowMode::per_frame};
  OpticalFlowOutput output{OpticalFlowOutput::magnitude};
  double gain{1.0};            // scales the vector (and Magnitude); negative reverses
  double full_magnitude{50.0}; // document units that map to scalar 1
  double deadzone{};           // source pixels; slower movement fades to zero
  OpticalFlowCameraMotion camera_motion{OpticalFlowCameraMotion::keep};
  OpticalFlowTimeBase time_base{OpticalFlowTimeBase::timeline_frame};
  OpticalFlowMap map{OpticalFlowMap::automatic};
  OpticalFlowLostContent lost_content{OpticalFlowLostContent::hold};
  friend bool operator==(const OpticalFlowFieldSettings&, const OpticalFlowFieldSettings&) = default;
};
// Inputs of the background analysis; editable but not animatable.
struct OpticalFlowAnalysisSettings final {
  OpticalFlowQuality quality{OpticalFlowQuality::balanced};
  double smoothness{0.5};
  OpticalFlowResolution resolution{OpticalFlowResolution::medium};
  // Accumulated: the analyzed source frame (0 = the clip's Source In) movement is measured from.
  std::uint32_t reference_frame{};
  OpticalFlowDriftCorrection drift_correction{OpticalFlowDriftCorrection::every_16};
  friend bool operator==(const OpticalFlowAnalysisSettings&, const OpticalFlowAnalysisSettings&) = default;
};
inline constexpr std::string_view kFieldOpticalFlowQuality = "field.optical_flow.quality";
inline constexpr std::string_view kFieldOpticalFlowSmoothness = "field.optical_flow.smoothness";
inline constexpr std::string_view kFieldOpticalFlowResolution = "field.optical_flow.resolution";
inline constexpr std::string_view kFieldOpticalFlowReferenceFrame = "field.optical_flow.reference_frame";
inline constexpr std::string_view kFieldOpticalFlowDriftCorrection = "field.optical_flow.drift_correction";
inline constexpr std::uint32_t kMaxOpticalFlowReferenceFrame = 10'000'000;
[[nodiscard]] inline bool optical_flow_analysis_property(std::string_view id) noexcept {
  return id == kFieldOpticalFlowQuality || id == kFieldOpticalFlowSmoothness || id == kFieldOpticalFlowResolution ||
      id == kFieldOpticalFlowReferenceFrame || id == kFieldOpticalFlowDriftCorrection;
}
// Analysis grid's longer side: the video preview decoder caps frames at 720 px.
[[nodiscard]] constexpr std::uint32_t optical_flow_drift_interval(OpticalFlowDriftCorrection value) noexcept {
  return value == OpticalFlowDriftCorrection::every_8 ? 8 : value == OpticalFlowDriftCorrection::every_16 ? 16
      : value == OpticalFlowDriftCorrection::every_32 ? 32 : 0;
}
[[nodiscard]] constexpr std::uint32_t optical_flow_max_side(OpticalFlowResolution resolution) noexcept {
  return resolution == OpticalFlowResolution::low ? 256 : resolution == OpticalFlowResolution::high ? 720 : 512;
}

[[nodiscard]] inline bool valid_optical_flow_field(const OpticalFlowFieldSettings& value) noexcept {
#define VECTO_OPTICAL_FLOW_NUMBER(P, M, LABEL, LOW, HIGH, STEP) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#define VECTO_OPTICAL_FLOW_CHOICE(P, M, LABEL, TYPE) if (optical_flow_name(value.M).empty()) return false;
#include "vecto/core/optical_flow_field_properties.inc"
#undef VECTO_OPTICAL_FLOW_NUMBER
#undef VECTO_OPTICAL_FLOW_CHOICE
  return true;
}
[[nodiscard]] inline bool valid_optical_flow_analysis(const OpticalFlowAnalysisSettings& value) noexcept {
  return !optical_flow_name(value.quality).empty() && !optical_flow_name(value.resolution).empty() &&
      std::isfinite(value.smoothness) && value.smoothness >= 0 && value.smoothness <= 1 &&
      value.reference_frame <= kMaxOpticalFlowReferenceFrame && !optical_flow_name(value.drift_correction).empty();
}
} // namespace vecto::core
