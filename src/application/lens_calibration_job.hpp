#pragma once
// Lens Calibration jobs (TRACK-004 T4b; motion-tracking.md 4.9, 11.4, 13). The scan samples the
// calibration clip (at most kCalibrationMaxExamined frames evenly spread), decodes them ahead on up to
// kCalibrationDecodeLanes readers (each a contiguous part, seeking to its start) and detects the target
// on the shared pool's lanes, a few frames in flight at a time, keeping only the detections; Stop keeps
// the frames examined so far. The fit runs the adapter's calibration on the tracking lane. Both publish
// progress snapshots and stop on request; nothing touches the document (Apply is a separate command).
#include "vecto/core/lens_calibrator.hpp"
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <stop_token>
#include <string>

namespace vecto::core {
class VideoFrameSource;
// The clip: its source and the source time range [begin, end) at `fps`.
struct LensCalibrationClip final {
  std::shared_ptr<VideoFrameSource> source;
  double fps{}, begin{}, end{};
  std::string name;
};
inline constexpr std::size_t kCalibrationMaxExamined = 240;
// Frames detected at once (fewer when the shared pool has fewer lanes): the scan's resident frames, and
// so its memory, stay bounded whatever the clip's length.
inline constexpr std::size_t kCalibrationFramesInFlight = 6;
// Decoders run in parallel on contiguous parts of the sampled frames (at least kCalibrationPartFrames each).
inline constexpr std::size_t kCalibrationDecodeLanes = 3, kCalibrationPartFrames = 16;
// The scan's decoded frames at most (of the process's shared 512 MiB decoded-frame budget): large frames
// get fewer parts and lanes.
inline constexpr std::size_t kCalibrationDecodedBytes = std::size_t(256) << 20;
// Frames decoded ahead of the detection (rings of at most this many frames each and these bytes together).
inline constexpr std::size_t kCalibrationAheadFrames = 6;
inline constexpr std::uint64_t kCalibrationAheadBytes = 64ULL << 20;
struct LensCalibrationScanRequest final {
  LensCalibrationClip clip;
  // Opens a clip that has no source yet (a file), on the worker; may throw with a reason.
  std::function<LensCalibrationClip(std::stop_token)> open;
  CalibrationTarget target;
  std::size_t max_examined{kCalibrationMaxExamined};
};
struct LensCalibrationScanSnapshot final {
  bool finished{}, stopped{};
  std::string error;
  std::size_t examined{}, total{}, found{};
  double fraction{};
  std::shared_ptr<const CalibrationScan> scan;  // when finished without error; a stopped scan's frames examined so far
  // Peak resident memory (bytes): the frames being detected and the detector's working memory for each,
  // the frames decoded ahead, the detections.
  std::size_t peak_bytes{};
  std::size_t frames_in_flight{};               // the most frames detected at once
  double seconds{};
};
class LensCalibrationScanJob final {
 public:
  explicit LensCalibrationScanJob(LensCalibrationScanRequest); // throws when no calibrator is installed
  ~LensCalibrationScanJob();
  LensCalibrationScanJob(const LensCalibrationScanJob&) = delete;
  LensCalibrationScanJob& operator=(const LensCalibrationScanJob&) = delete;
  void stop() noexcept;
  [[nodiscard]] LensCalibrationScanSnapshot snapshot() const;
 private:
  struct State;
  std::shared_ptr<State> state_;
};
struct LensCalibrationFitSnapshot final {
  bool finished{}, stopped{};
  std::string error;
  std::shared_ptr<const CalibrationResult> result;
};
class LensCalibrationFitJob final {
 public:
  explicit LensCalibrationFitJob(CalibrationProblem); // throws when no calibrator is installed
  ~LensCalibrationFitJob();
  LensCalibrationFitJob(const LensCalibrationFitJob&) = delete;
  LensCalibrationFitJob& operator=(const LensCalibrationFitJob&) = delete;
  void stop() noexcept;
  [[nodiscard]] LensCalibrationFitSnapshot snapshot() const;
 private:
  struct State;
  std::shared_ptr<State> state_;
};
// The fit problem of a scan under its frame roles (calibration and held-out detections).
[[nodiscard]] CalibrationProblem lens_calibration_problem(const CalibrationScan&, std::span<const CalibrationFrameRole>, LensModelKind,
                                                          const CalibrationLocks&);
} // namespace vecto::core
