#pragma once
// Opening a calibration clip from a file for Lens Calibration (TRACK-004 T4b). The desktop installs the
// opener (the linked video media, which the inspector library does not link); widget-only hosts have
// none, and the dialog then offers the document's footage only. The opener runs on the scan job's
// worker and throws with a reason when the file is not a usable video.
#include "../../application/lens_calibration_job.hpp"
#include <filesystem>
#include <functional>
#include <stop_token>

namespace vecto::ui::windows {
using CalibrationClipOpener = std::function<core::LensCalibrationClip(const std::filesystem::path&, std::stop_token)>;
inline CalibrationClipOpener& calibration_clip_opener() {
  static CalibrationClipOpener opener;
  return opener;
}
// Installs the linked-video opener (desktop entry; a no-op without video media support).
void install_calibration_clip_opener();
} // namespace vecto::ui::windows
