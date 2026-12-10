#pragma once
// API-045 Lens Calibration (docs/slices/API-045-tracking-solve.md): the Lens Calibration dialog's Detect Target scan of
// a calibration clip placed in the document, its automatic frame selection and Calibrate fit, run as one automation job,
// and its Apply (the measured lens becomes the tracker's known lens, one `Apply Lens Calibration` step).
#include "vecto/core/automation_tracking.hpp"
#include "vecto/core/lens_calibration.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
struct TrackingCalibrationRequest final {
  std::string tracker, clip;  // clip: a video in the document showing the calibration target
  CalibrationTarget target;
  LensModelKind model{LensModelKind::brown_conrady};
  CalibrationLocks locks;
  bool apply{true};
};
struct TrackingCalibrationSnapshot final {
  bool finished{}, stopped{};
  std::string phase{"scan"}, error;  // scan, fit, finished
  std::size_t examined{}, total{}, found{}, frames{};  // frames: calibration frames the fit uses
  std::uint32_t width{}, height{};
  std::shared_ptr<const CalibrationResult> result;
};
// One scan-then-fit run (the dialog's jobs); polled on the editor thread, which starts the fit when the scan ends.
class TrackingCalibrationRun final {
 public:
  using Snapshot = TrackingCalibrationSnapshot;
  struct State;
  explicit TrackingCalibrationRun(std::unique_ptr<State>);
  ~TrackingCalibrationRun();
  TrackingCalibrationRun(const TrackingCalibrationRun&) = delete;
  TrackingCalibrationRun& operator=(const TrackingCalibrationRun&) = delete;
  [[nodiscard]] Snapshot poll();
  void stop() noexcept;
  Uuid tracker;
  bool apply{true};
 private:
  std::unique_ptr<State> state_;
};
struct TrackingCalibrationStart final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::shared_ptr<TrackingCalibrationRun> run;
  AutomationState state;
};
}  // namespace vecto::core
