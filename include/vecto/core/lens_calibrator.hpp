#pragma once
// Application boundary of target-based lens calibration (TRACK-004 T4b; motion-tracking.md 11.4). The
// optional analysis adapter (src/motion_analysis: OpenCV calib3d detection and corner refinement, the
// fit on the shared lens equation with Ceres; all private) installs the implementation; without it
// Lens Calibration is unavailable with a reason.
#include "vecto/core/lens_calibration.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>

namespace vecto::core {
struct ImagePixels;
class LensCalibrator {
 public:
  virtual ~LensCalibrator() = default;
  // The whole target in one oriented frame (layout order, raw source px, pixel centres at +0.5), or
  // why the frame is rejected (not found, too blurred, or an order that is not a plausible front view).
  [[nodiscard]] virtual CalibrationFrameDetection detect(const ImagePixels&, const CalibrationTarget&) = 0;
  // The working memory one detect() call needs at most for a frame of this size (bytes; `luma`: the frame
  // carries the analysis luminance, so no conversion copy is made). An estimate for memory accounting.
  [[nodiscard]] virtual std::size_t detection_bytes(std::uint32_t width, std::uint32_t height, bool luma) const = 0;
  // Throws on cancellation (stop requested); every other outcome is a result.
  [[nodiscard]] virtual CalibrationResult calibrate(const CalibrationProblem&, std::stop_token) = 0;
  [[nodiscard]] virtual std::string provenance() const = 0;
};
using LensCalibratorFactory = std::function<std::unique_ptr<LensCalibrator>()>;
void install_lens_calibrator(LensCalibratorFactory);
// Null when no calibrator is installed (the adapter is optional).
[[nodiscard]] std::unique_ptr<LensCalibrator> make_lens_calibrator();
[[nodiscard]] bool lens_calibrator_available();
} // namespace vecto::core
