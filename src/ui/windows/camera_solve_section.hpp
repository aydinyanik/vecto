#pragma once
// The Motion Tracker's camera solve in its Tracker tab (TRACK-003 T3a-1; spec 4.9, 11.3-11.5): the
// Camera Track button (detect and track automatic features over the playback range, then solve; the
// transport row's Stop stops it), the structural job settings Camera Track and Solve use (Mode: Auto or Rotation Only; automatic
// Features per frame; Estimate Distortion: release k1 where observable), a Solve button that
// re-solves the current tracks without decoding, and the accepted solve's outcome with its key
// diagnostics (RMS, solved frames, focal ± uncertainty, k1, landmarks and triangulation angle,
// coverage; "Outdated" when the tracks or settings changed since; the rolling-shutter / stabilization
// warning). The settings are inputs of a background job, one per shot, so none is animated. Repair
// (T3a-2): the Refine mode (start from the accepted solution), Clean Up (camera_cleanup_dialog.hpp),
// Delete Automatic Tracks and the point cloud overlay's visibility (transient view state). Error inspector
// (TRACK-004 T4c): Solve Errors (camera_solve_errors_dialog.hpp) and the residual lines' and heat's visibility.
// Dense Point Cloud (TRACK-005; spec 4.12): the button that starts the reconstruction from a camera-and-depth
// solve, and its two job settings (Density, Min Angle), stored on the tracker and never animated. Auto Masks:
// the tracker's automatic subject/sky masks (an analysis input, never animated; installs its models on first use).
#include "edit_gesture.hpp"
#include "vecto/core/document_value_types.hpp"
#include <QtWidgets/QWidget>
#include <functional>

class QComboBox;
class QLabel;
class QToolButton;
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class MixedStateCheckBox;
class CameraSceneSection;
class CameraSolveSection final : public QWidget {
 public:
  CameraSolveSection(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh(core::Uuid tracker);
 private:
  void report(const core::ActionResult&);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture gesture_;
  core::Uuid tracker_;
  bool refreshing_{};
  QComboBox* mode_{};
  NumericField* features_{};
  MixedStateCheckBox* distortion_{};
  QToolButton *camera_{}, *solve_{}, *cleanup_{}, *delete_automatic_{}, *cloud_{}, *errors_{}, *residuals_{}, *heat_{};
  QToolButton* dense_{};
  QComboBox* auto_masks_{};
  QComboBox* density_{};
  NumericField* min_angle_{};
  QLabel* outcome_{};
  CameraSceneSection* scene_{};
};
} // namespace vecto::ui::windows
