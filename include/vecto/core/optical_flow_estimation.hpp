#pragma once
// Dense two-frame optical flow for the Optical Flow Field's background analysis.
// Optional adapters (OpenCV) install an estimator and keep third-party types private.
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
namespace vecto::core {
struct ImagePixels;
enum class OpticalFlowQuality : std::uint8_t { fast, balanced, best };
// 8-bit perceptual luma of one analysis frame, row-major.
struct OpticalFlowLuma final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> bytes;
};
struct OpticalFlowEstimateSettings final {
  OpticalFlowQuality quality{OpticalFlowQuality::balanced};
  double smoothness{.5}; // [0, 1]
};
class OpticalFlowEstimator {
 public:
  virtual ~OpticalFlowEstimator() = default;
  // Flow from `from` to `to` (equal sizes): two floats (dx, dy) per pixel of
  // `from`, in pixels. A non-empty `flow` of matching size seeds the estimate.
  virtual void estimate(const OpticalFlowLuma& from, const OpticalFlowLuma& to,
      const OpticalFlowEstimateSettings&, std::vector<float>& flow) = 0;
};
using OpticalFlowEstimatorFactory = std::function<std::unique_ptr<OpticalFlowEstimator>()>;
void install_optical_flow_estimator(OpticalFlowEstimatorFactory);
[[nodiscard]] bool optical_flow_available();
// Null when no estimator is installed.
[[nodiscard]] std::unique_ptr<OpticalFlowEstimator> make_optical_flow_estimator();
// The decoder's own full-resolution luma carried by an exact analysis frame (same
// definition as OpticalFlowLuma), so analysis needs no working-space image. Installed
// with the estimator; empty `bytes` when the frame carries none.
struct OpticalFlowCarriedLuma final {
  std::uint32_t width{}, height{};
  const std::uint8_t* bytes{};
  std::shared_ptr<const void> owner; // keeps `bytes` alive
};
using OpticalFlowLumaSource = std::function<OpticalFlowCarriedLuma(const ImagePixels&)>;
void install_optical_flow_luma_source(OpticalFlowLumaSource);
[[nodiscard]] OpticalFlowCarriedLuma optical_flow_carried_luma(const ImagePixels&);
} // namespace vecto::core
