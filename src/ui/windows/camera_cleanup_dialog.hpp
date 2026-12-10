#pragma once
// Clean Up (TRACK-003 T3a-2; motion-tracking.md 11.5 repair): the shared product dialog choosing which
// observations and tracks of the accepted camera solve become Enabled-off frames (bad frames above a
// reprojection error, the worst share of all observations, short-lived tracks, tracks with a high
// solve error), whether manual and corrected tracks are included and whether the affected automatic
// tracks are deleted instead. Shared scrub fields; the counts update as the thresholds change, from
// inputs decoded once when the dialog opens. The thresholds are inputs of one command (not
// authored); the command is one undo step. An outdated solve is named and Clean Up is refused.
#include "product_dialog.hpp"
#include "vecto/core/camera_cleanup.hpp"
#include <memory>

class QLabel;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class MixedStateCheckBox;
class CameraCleanupDialog final : public ProductDialog {
 public:
  CameraCleanupDialog(QWidget* parent, core::EditorServices&, core::Uuid tracker);
  [[nodiscard]] core::CameraCleanupSettings settings() const;
  void set_settings(const core::CameraCleanupSettings&);
  [[nodiscard]] QString preview_text() const;
  [[nodiscard]] QPushButton* confirm_button() const noexcept { return confirm_; }
 private:
  void update_preview();
  core::EditorServices& editor_;
  core::Uuid tracker_;
  std::shared_ptr<const core::CameraCleanupInputs> inputs_;
  bool outdated_{}, loading_{};
  MixedStateCheckBox *bad_{}, *worst_{}, *short_{}, *high_{}, *corrected_{}, *delete_{};
  ui::NumericField *bad_px_{}, *worst_percent_{}, *short_frames_{}, *high_px_{};
  QLabel* preview_{};
  QPushButton* confirm_{};
};
// Runs the dialog and Clean Up on confirmation (one undo step); false when cancelled or refused.
bool run_camera_cleanup(QWidget* parent, core::EditorServices&, core::Uuid tracker);
} // namespace vecto::ui::windows
