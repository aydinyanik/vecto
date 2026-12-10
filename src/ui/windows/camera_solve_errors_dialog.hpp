#pragma once
// Solve Errors (TRACK-004 T4c; motion-tracking.md 11.5): the error inspector of a Motion Tracker's camera solve,
// the shared product dialog opened from the Camera Solve section's header (not modal: the canvas, the timeline and
// the inspector stay usable). The accepted snapshot's frame curve and the selected tracks' curves
// (camera_solve_error_plot.hpp; derived and read-only), a summary, and the repair loop:
//   - click a frame (a spike): the playhead goes there and that frame's worst tracks are selected (its inliers
//     above the high threshold, else above the warning threshold, else the worst inlier; never an outlier the
//     solve already ignores); click a track's point: the playhead and that track;
//   - Disable Observation (D) / Disable Bad Run (B) / Disable to Track End (Shift+D): the selected tracks on the
//     displayed solved frame (also in the curves' context menu): Step keys on Enabled, one undo step each;
//   - Refine: a solve from the accepted solution (whatever the Mode, which it leaves alone): one undo step.
// Until the next solve the curves keep showing the accepted snapshot, observations disabled or edited since
// marked. The dialog follows the document (polling a few times a second); nothing here is document state.
#include "product_dialog.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QLabel;
class QPushButton;
class QTimer;
namespace vecto::core { struct CameraSolve; struct EditorServices; }
namespace vecto::ui::windows {
class CameraSolveErrorPlot;
class CameraSolveErrorsDialog final : public ProductDialog {
 public:
  // `changed`: after an action changed the document, the playhead or the selection (the window refreshes).
  CameraSolveErrorsDialog(QWidget* parent, core::EditorServices&, core::Uuid tracker, std::function<void()> changed);
  [[nodiscard]] CameraSolveErrorPlot* plot() const noexcept { return plot_; }
  [[nodiscard]] core::Uuid tracker() const noexcept { return tracker_; }
  // Re-reads the tracker's solve, selection and displayed frame (also on the dialog's timer).
  void refresh();
  // What a click on the curves does (a frame, or a track's point on it).
  void jump(std::size_t camera, std::optional<core::Uuid> track);
  // The selected tracks' observations on the displayed solved frame (the extent: that frame, the bad run or to
  // each track's end).
  bool disable(core::TrackingCommands::DisableExtent);
  // A solve from the accepted solution (the Mode is left as it is); the status reports the outcome when it ends.
  bool refine();
  [[nodiscard]] QString status_text() const;
 protected:
  void keyPressEvent(QKeyEvent*) override;
 private:
  void context(std::size_t camera, std::optional<core::Uuid> track);
  void report(const QString& message);
  [[nodiscard]] std::optional<std::size_t> displayed_camera() const;
  core::EditorServices& editor_;
  core::Uuid tracker_;
  std::function<void()> changed_;
  CameraSolveErrorPlot* plot_{};
  QLabel *summary_{}, *status_{}, *readout_{};
  QPushButton *disable_{}, *disable_run_{}, *disable_end_{}, *refine_{};
  // A Refine started here: the snapshot it started from (its RMS and peak frame are the status's "before").
  std::shared_ptr<const core::CameraSolve> refining_;
  QTimer* watch_{};
  std::uint64_t session_generation_{};
  // What the shown curves reflect (refresh only when one changes).
  struct State final {
    const void* solve{}; const void* disabled{}; const void* edited{}; std::vector<core::Uuid> selected; std::optional<std::size_t> current;
    std::uint64_t history{}; bool running{}, outdated{};
    friend bool operator==(const State&, const State&) = default;
  };
  State shown_;
};
// Opens (or raises) the tracker's Solve Errors dialog.
CameraSolveErrorsDialog* open_solve_errors(QWidget* parent, core::EditorServices&, core::Uuid tracker, std::function<void()> changed);
} // namespace vecto::ui::windows
