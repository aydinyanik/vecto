#pragma once
#include "vecto/core/document_value_types.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <vector>
class QPushButton;
class QLabel;
class QComboBox;
class QToolButton;
namespace vecto::core { struct EditorServices; }
namespace vecto::ui::windows {
class TrackingListModel;
class TrackingListView;
class TrackingAttachRow;
class TrackingTrackRow;
class TrackingSurfaceRow;
class TrackingAnalysisSection;
class CameraSolveSection;
class MotionTrackerControls final : public QWidget {
 public:
  MotionTrackerControls(core::EditorServices&, std::function<void()> changed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();
  // Track selection is transient UI state: only the canvas overlay needs to follow it.
  std::function<void()> selection_changed;
  [[nodiscard]] TrackingListModel* tracks_model() const noexcept { return model_; }
  [[nodiscard]] TrackingListView* tracks_view() const noexcept { return list_; }
  // Visible selected rows in list order.
  [[nodiscard]] std::vector<core::Uuid> list_selection() const;
  void rename_selected();
  void set_selected_enabled(bool);
  void toggle_selected_enabled();
  void set_selected_locked(bool);
  // Lock column click: the clicked row, or the selection when the row is selected.
  void toggle_locked(core::Uuid track);
  // Alt-click on an Enabled cell: keys Enabled at the playhead (that row, or the selection).
  void key_enabled(core::Uuid track);
  void erase_selected();
  void clear_selection();
  // Repair: the playhead jumps to the track's first lost frame (else its first sample older
  // than a key); Retrack re-runs the selected tracks' bounded problem intervals; Reset Attach
  // Offset returns them to 0.
  void go_to_problem(core::Uuid track);
  void retrack();
  void reset_attach_selected();
  void ensure_analysis();
  void ensure_solve();
  [[nodiscard]] CameraSolveSection* solve_section() const noexcept { return solve_; }
  // Create Null: one Null with a Track tag per selected track, under this tracker.
  void create_nulls();
  void stabilize();
  [[nodiscard]] TrackingAttachRow* attach_row() const noexcept { return attach_; }
  [[nodiscard]] TrackingTrackRow* track_row() const noexcept { return track_row_; }
  [[nodiscard]] TrackingSurfaceRow* surface_row() const noexcept { return surface_row_; }
  [[nodiscard]] TrackingAnalysisSection* analysis_section() const noexcept { return analysis_; }
  // Point Track / Surface Track (transport row and the list's Add menu).
  void arm_point();
  void arm_surface();
 private:
  void apply_selection();
  void list_selection_changed();
  void report(const QString&);
  void show_status();
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  core::Uuid footage_, tracker_, current_; // current_: the list's current row's track
  QPushButton *point_{}, *surface_{}, *range_{}, *reverse_range_{}, *back_{}, *forward_{}, *stop_{};
  QPushButton* follow_{};
  QPushButton* retrack_{};
  CameraSolveSection* solve_{}; // built on first use (ensure_solve), shown with the analysis section
  TrackingAttachRow* attach_{};
  TrackingTrackRow* track_row_{};
  TrackingSurfaceRow* surface_row_{};
  TrackingAnalysisSection* analysis_{}; // built on first use (ensure_analysis)
  QToolButton* analysis_toggle_{};
  [[nodiscard]] std::vector<core::Uuid> clicked_set(core::Uuid track) const;
  void showEvent(QShowEvent*) override;
  QLabel* status_{};
  QComboBox* filter_{};
  QLabel* count_{};
  QToolButton* create_null_{};
  QToolButton* stabilize_{};
  TrackingListModel* model_{};
  TrackingListView* list_{};
  std::uint64_t applied_selection_{};
  bool syncing_{}, selection_stale_{true};
};
} // namespace vecto::ui::windows
