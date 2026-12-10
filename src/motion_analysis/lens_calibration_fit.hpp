#pragma once
// The target calibration's adjustment (TRACK-004 T4b; private to src/motion_analysis): a planar target
// seen in many frames, each with its own pose (angle-axis rotation and translation, one 6-parameter
// block, so the dense Schur complement eliminates the poses), observed through the shared lens
// equation (lens_model.hpp, evaluated as Ceres jets) with the focal length, the principal point and
// the Brown–Conrady terms as separately lockable parameters. Robust (Huber, raw px) residuals; bounds on
// every term; weak zero priors on the higher terms and the principal-point offset (they only matter
// where the data says nothing). The covariance is the Gauss–Newton inverse with the poses eliminated.
#include "vecto/core/lens_calibration.hpp"
#include <array>
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
// Parameter order of the intrinsics everywhere (covariance rows/columns): focal (focal / f0), centre x
// and y offsets (/ f0), k1, k2, k3, p1, p2.
enum Intrinsic : std::size_t { focal_rel, cx_rel, cy_rel, k1, k2, k3, p1, p2, intrinsic_count };
struct CalibrationFit final {
  core::LensModelKind model{core::LensModelKind::brown_conrady};
  double f0{1}, c0x{}, c0y{};                    // focal unit and the frame centre (px)
  std::array<double, intrinsic_count> in{};
  std::array<bool, intrinsic_count> released{};  // focal is always released
  struct Frame final {
    const core::CalibrationDetection* detection{};
    std::array<double, 6> pose{};                // angle-axis, translation (target units)
    bool active{};
    std::vector<std::uint8_t> excluded;          // per layout point: an outlier left out (empty: every point used)
    [[nodiscard]] bool used(std::size_t point) const noexcept { return point >= excluded.size() || !excluded[point]; }
  };
  std::vector<Frame> frames;
  [[nodiscard]] core::TrackingLens lens() const noexcept;
};
struct CalibrationFitReport final {
  bool usable{};
  double rms{};                                  // px over the active frames' observations
  double cost{};
  std::size_t observations{};
  int iterations{};
};
// Adjusts the active frames' poses and the released intrinsics (poses only with `poses_only`).
[[nodiscard]] CalibrationFitReport adjust_calibration(CalibrationFit&, const std::vector<core::Point>& layout, std::stop_token,
                                                      int iterations = 100, bool poses_only = false);
// Poses of every frame from its points under the current intrinsics (the lens inverse, then a planar
// PnP); a frame whose points cannot be posed stays inactive.
void pose_calibration_frames(CalibrationFit&, const std::vector<core::Point>& layout);
// Marginal covariance of the intrinsics (zero rows/columns for locked ones), the measurement noise
// taken as max(residual sigma, kCalibrationNoiseFloorPx).
[[nodiscard]] std::optional<std::array<std::array<double, intrinsic_count>, intrinsic_count>>
calibration_covariance(const CalibrationFit&, const std::vector<core::Point>& layout);
// Per-observation residuals (detected - reprojected) of one frame, excluded points included; empty when it
// cannot be projected.
[[nodiscard]] std::vector<core::Point> calibration_errors(const CalibrationFit&, const CalibrationFit::Frame&,
                                                          const std::vector<core::Point>& layout);
// Huber threshold on the raw residual, px.
inline constexpr double kCalibrationLoss = 1.5;
} // namespace vecto::motion_analysis
