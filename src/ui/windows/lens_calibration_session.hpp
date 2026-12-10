#pragma once
// Lens Calibration's work for the session (TRACK-004 T4b fix, review M2): a scan and its last calibration
// outlive the dialog, so closing and reopening it (or another tracker's dialog on the same clip) restores
// them. Kept in memory only (never document state), per calibration clip and the target settings that
// change detection (kind, columns, rows; the spacing only scales reported distances), at most kWork entries
// and kWorkBytes together (the least recently used go first; the most recent always stays), plus the
// dialog's last settings for up to kSettings trackers. UI thread only.
#include "../../application/lens_calibration_job.hpp"
#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core { class VideoFrameSource; }
namespace vecto::ui::windows {
// What a calibration was computed from: the scan (by identity), the frame roles, the lens model and the
// locked terms. A result is current only while these still match the dialog's (review M1).
struct CalibrationFitInputs final {
  std::shared_ptr<const core::CalibrationScan> scan;
  std::vector<core::CalibrationFrameRole> roles;
  core::LensModelKind model{core::LensModelKind::brown_conrady};
  core::CalibrationLocks locks;
  [[nodiscard]] bool matches(const CalibrationFitInputs& other) const noexcept {
    return scan && scan == other.scan && roles == other.roles && model == other.model && locks == other.locks;
  }
};
struct CalibrationWork final {
  std::shared_ptr<const core::CalibrationScan> scan;
  std::vector<core::CalibrationFrameUse> uses;
  std::shared_ptr<const core::CalibrationResult> result;
  CalibrationFitInputs result_inputs;
  std::string status;                                 // the scan's summary
  // A scan that was still running when its dialog closed: stopped; its partial detections are taken when it ends.
  std::shared_ptr<core::LensCalibrationScanJob> job;
  // The clip's source when it was scanned: a replaced clip is another clip (none for a file).
  std::weak_ptr<core::VideoFrameSource> source;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
// The dialog's settings per tracker, restored when it opens again.
struct CalibrationSettings final {
  std::string clip;
  core::CalibrationTarget target;
  core::LensModelKind model{core::LensModelKind::brown_conrady};
  core::CalibrationLocks locks;
};
class LensCalibrationSession final {
 public:
  static constexpr std::size_t kWork = 8, kWorkBytes = std::size_t(64) << 20, kSettings = 32;
  static LensCalibrationSession& instance();
  // The work for a clip and target, marked most recently used; null when there is none.
  [[nodiscard]] CalibrationWork* find(const std::string& clip, const core::CalibrationTarget&);
  void put(const std::string& clip, const core::CalibrationTarget&, CalibrationWork);
  void erase(const std::string& clip, const core::CalibrationTarget&);
  [[nodiscard]] const CalibrationSettings* settings(const core::Uuid& tracker) const;
  void put_settings(const core::Uuid& tracker, CalibrationSettings);
  [[nodiscard]] std::size_t size() const noexcept { return work_.size(); }
  [[nodiscard]] std::size_t bytes() const noexcept;
  void clear();
 private:
  struct Entry final { std::string key; CalibrationWork work; };
  std::list<Entry> work_;  // most recently used first
  std::list<std::pair<core::Uuid, CalibrationSettings>> settings_;
};
} // namespace vecto::ui::windows
