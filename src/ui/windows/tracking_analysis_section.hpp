#pragma once
// The Motion Tracker's analysis inputs in its Tracker tab (TRACK-002 T2b-1; spec 9, 11.2):
// - Analysis Masks: the ordered mask stack. "+" adds an entry whose shape is then sampled with the
//   shared object picker (eyedropper or an Object Manager drop on the entry); dropping shapes on
//   the section adds one entry each. Each entry: Exclude/Include, its shape and an actions menu
//   (Move Up/Down, Holdout from Mask, Remove).
// - Lens: None or a known calibration (lens model, focal length, principal point, K1-K3, P1, P2) of the
//   footage; its header opens Lens Calibration (a target clip) and the lens presets (TRACK-004 T4b).
// Both are structural analysis inputs (not animated): an edit leaves tracked results as they are
// and marks them older than a mask (lens) edit until Retrack.
#include "edit_gesture.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/tracking_lens.hpp"
#include <QtWidgets/QWidget>
#include <array>
#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QToolButton;
class QVBoxLayout;
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
template <class Reference> class TypedReferencePicker;
class TrackingAnalysisSection final : public QWidget {
 public:
  TrackingAnalysisSection(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh(core::Uuid tracker);
 protected:
  void dragEnterEvent(QDragEnterEvent*) override;
  void dragMoveEvent(QDragMoveEvent*) override;
  void dropEvent(QDropEvent*) override;
 private:
  struct Row final {
    QWidget* widget{};
    QComboBox* mode{};
    TypedReferencePicker<core::Uuid>* shape{};
    QToolButton* remove{};
  };
  void rebuild_rows(std::size_t count);
  void report(const core::ActionResult&);
  void row_menu(std::size_t index, QPoint global);
  void edit_lens(const std::function<void(core::TrackingLens&)>& change);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture gesture_;
  core::Uuid tracker_;
  bool refreshing_{};
  QWidget* masks_{};
  QVBoxLayout* rows_layout_{};
  QToolButton* add_{};
  QLabel* empty_{};
  std::vector<Row> rows_;
  QToolButton* calibrate_{};                   // Lens Calibration (lens_calibration_dialog.hpp)
  QToolButton* presets_{};                     // lens presets (lens_presets.hpp)
  QComboBox* lens_mode_{};
  QComboBox* lens_model_{};                    // the lens equation (lens_model.hpp)
  std::array<NumericField*, 8> lens_fields_{}; // focal, centre x, centre y, k1, k2, k3, p1, p2
};
} // namespace vecto::ui::windows
