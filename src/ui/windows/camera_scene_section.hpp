#pragma once
// The solved scene in the Motion Tracker's Tracker tab (TRACK-003 T3b; spec 4.9 steps 5-11, 11.3):
// the Camera Solve group's Scene rows. Align: Set Ground (three landmark picks: origin, X direction,
// ground; a rotation-only camera picks Up and Forward instead), Set Origin (one landmark), Known
// Distance (two landmarks, then the distance field) and Reset; the Distance field (the shared
// numeric scrub field, the artboard's length units); Add Card: On Landmark / On Ground (a new Card
// placed in the scene and drawn through the Solved Camera); 3D Layer (the shared object picker: the
// layer the tracker's new 3-D content goes into); and the alignment's state or, while a
// pick runs, which pick comes next. Alignment is structural scene intent (never animated); every
// edit is one undo step. The canvas takes the picks (tracking_scene_canvas.hpp); Esc cancels.
#include "edit_gesture.hpp"
#include "vecto/core/document_value_types.hpp"
#include <QtWidgets/QWidget>
#include <functional>

class QLabel;
class QToolButton;
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
template<class Reference> class TypedReferencePicker;
class CameraSceneSection final : public QWidget {
 public:
  CameraSceneSection(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh(core::Uuid tracker);
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  void report(const core::ActionResult&);
  void pick(int kind);
  void fit_state();  // the state line's full wrapped height (never clipped; review m7)
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  EditGesture gesture_;
  core::Uuid tracker_;
  bool refreshing_{};
  int shown_pick_{};  // the pick the section last showed (a new one scrolls the section into view)
  QToolButton *ground_{}, *origin_{}, *distance_button_{}, *reset_{}, *on_landmark_{}, *on_ground_{};
  NumericField* distance_{};
  TypedReferencePicker<core::Uuid>* layer_{};  // the tracker's 3D Layer (where its new 3-D content goes)
  QLabel* state_{};
};
} // namespace vecto::ui::windows
