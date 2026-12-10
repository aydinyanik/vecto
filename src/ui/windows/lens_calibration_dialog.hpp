#pragma once
// Lens Calibration (TRACK-004 T4b; motion-tracking.md 4.9, 11.4): the shared product dialog, opened from
// the Lens section's header of a Motion Tracker (not modal: the inspector and canvas stay usable).
//   1. Clip (the document's footage, or a video file when the desktop can open one), target (kind,
//      columns, rows, spacing), lens model and locked terms.
//   2. Detect: a background scan with progress and Stop (a stopped scan keeps the frames it examined); the
//      frames that show the whole target are listed, the automatic selection marks calibration and held-out
//      frames, and the map shows where the target's points landed (coverage). Each frame can be forced in,
//      out or into the held-out set.
//   3. Calibrate: a background fit (its inputs locked while it runs); the result (outcome, RMS, held-out
//      RMS, the lens, what stayed locked and why), per-frame errors in the list and the residual map. A
//      result whose inputs changed since is stale: it is shown as such and cannot be applied.
//   4. Apply to Footage writes the tracker's Known lens in one undo step (only a current Calibrated
//      result); Save Preset keeps the lens for other shots.
// The scan and the last calibration stay for the session (lens_calibration_session.hpp): closing the
// dialog loses nothing. The dialog follows the document: a deleted tracker disables Apply, and closing
// the document closes the dialog. Target, frame choices and jobs are inputs of commands (not authored);
// nothing here is document state.
#include "lens_calibration_session.hpp"
#include "product_dialog.hpp"
#include "../../application/lens_calibration_job.hpp"
#include "vecto/core/document_value_types.hpp"
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QProgressBar;
class QScrollArea;
class QSizeGrip;
class QTimer;
class QTreeWidget;
namespace vecto::core { struct EditorServices; class VideoFrameSource; }
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class LensCalibrationMap;
class MenuButton;
class LensCalibrationDialog final : public ProductDialog {
 public:
  // `changed`: after Apply (the inspector refreshes its Lens fields).
  LensCalibrationDialog(QWidget* parent, core::EditorServices&, core::Uuid tracker, std::function<void()> changed);
  ~LensCalibrationDialog() override;
  // State for checks and the proof driver.
  [[nodiscard]] bool scanning() const noexcept { return scan_job_ != nullptr; }
  [[nodiscard]] bool fitting() const noexcept { return fit_job_ != nullptr; }
  [[nodiscard]] const std::shared_ptr<const core::CalibrationScan>& scan() const noexcept { return scan_; }
  [[nodiscard]] const std::shared_ptr<const core::CalibrationResult>& result() const noexcept { return result_; }
  [[nodiscard]] const std::vector<core::CalibrationFrameRole>& roles() const noexcept { return roles_; }
  // Whether the result was computed from the current scan, frame roles, lens model and locks.
  [[nodiscard]] bool result_current() const;
  // Uses a clip directly (checks; the clip list otherwise lists the document's footage).
  void set_clip(core::LensCalibrationClip);
  void start_scan();
  void start_fit();
  bool apply();
 protected:
  void showEvent(QShowEvent*) override;
  void resizeEvent(QResizeEvent*) override;
 private:
  // A clip-list entry: document footage (by image), a file, or a clip given directly.
  struct ClipEntry final {
    std::string key, name;
    core::Uuid image;
    std::filesystem::path file;
    std::optional<core::LensCalibrationClip> direct;
    bool chooser{};
  };
  void populate_clips();
  void clip_chosen(int index);
  // Columns, rows, kind or clip changed (`detection`), or only the spacing.
  void target_changed(bool detection);
  void poll();
  void watch();
  void reselect();
  void refresh_frames();
  void refresh_result();
  void refresh_inputs();
  void frame_menu(const QPoint& at);
  bool set_use(std::size_t frame, core::CalibrationFrameUse);
  void set_status(const QString&);
  void scan_finished(const core::LensCalibrationScanSnapshot&);
  void clear_work();
  void save_work();
  void restore_work();
  void save_settings() const;
  void restore_settings();
  // `grow_only`: after the result changes, grows (never shrinks) the dialog to show the whole body, so the result's
  // last caveat lines need no scrolling where the screen has room (WRAP-A #14).
  void fit_to_screen(bool grow_only = false);
  [[nodiscard]] std::string clip_key() const;
  [[nodiscard]] std::shared_ptr<core::VideoFrameSource> clip_source(const ClipEntry&) const;
  [[nodiscard]] core::CalibrationTarget target() const;
  [[nodiscard]] core::CalibrationLocks locks() const;
  [[nodiscard]] core::LensModelKind model() const;
  [[nodiscard]] CalibrationFitInputs current_inputs() const;
  core::EditorServices& editor_;
  core::Uuid tracker_;
  std::function<void()> changed_;
  std::vector<ClipEntry> clips_;
  std::shared_ptr<core::LensCalibrationScanJob> scan_job_;
  std::unique_ptr<core::LensCalibrationFitJob> fit_job_;
  CalibrationFitInputs fit_inputs_;      // of the running fit
  std::shared_ptr<const core::CalibrationScan> scan_;
  std::shared_ptr<const core::CalibrationResult> result_;
  CalibrationFitInputs result_inputs_;   // of result_
  std::vector<core::CalibrationFrameUse> uses_;
  std::vector<core::CalibrationFrameRole> roles_;
  std::string work_clip_;                // the session key of the scan's clip (and work_target_)
  core::CalibrationTarget work_target_;
  QString scan_status_;
  std::uint64_t session_generation_{}, history_revision_{};
  bool tracker_missing_{}, stopping_{}, fitted_to_screen_{};
  QComboBox *clip_{}, *kind_{}, *model_{}, *view_{};
  ui::NumericField *columns_{}, *rows_{}, *spacing_{};
  MenuButton* locks_{};
  QPushButton *detect_{}, *calibrate_{}, *automatic_{}, *apply_{}, *save_{};
  QProgressBar* progress_{};
  QLabel *status_{}, *result_text_{};
  QTreeWidget* frames_{};
  LensCalibrationMap* map_{};
  QScrollArea* scroll_{};
  QWidget* body_{};
  QSizeGrip* grip_{};
  QTimer *timer_{}, *watch_{};
  int last_clip_{}, last_kind_{};
};
// Opens (or raises) the tracker's Lens Calibration dialog.
LensCalibrationDialog* open_lens_calibration(QWidget* parent, core::EditorServices&, core::Uuid tracker, std::function<void()> changed);
} // namespace vecto::ui::windows
