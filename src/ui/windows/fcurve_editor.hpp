#pragma once

#include "vecto/core/motion_audition.hpp"
#include "fcurve_canvas.hpp"
#include "mixed_value_widgets.hpp"
#include "ui_icons.hpp"
#include "motion_preset_picker.hpp"
#include <QtGui/QScreen>
#include <QtGui/QStandardItemModel>
#include <QtCore/QSignalBlocker>

#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

class CurveKeyToolRail;
class FCurveEditor final : public QWidget {
 public:
  FCurveEditor(core::EditorServices& editor, FCurveCanvas::Command command, QWidget* parent = nullptr);

  ~FCurveEditor() override;
  std::function<void()> auditionFrameChanged;
  std::function<void(core::MotionKeySide)> openMotionPanel, motionSideChanged;
  void setMotionKeySide(core::MotionKeySide side);
  void refresh(bool model_changed);
  [[nodiscard]] FCurveCanvas* canvas() const noexcept;

 protected:
  void hideEvent(QHideEvent* event) override;
  void showEvent(QShowEvent* event) override;

 private:
  std::weak_ptr<core::MotionAuditionState> audition_lifetime_;
  bool audition_display_active_{};
  std::uint64_t audition_display_revision_{};
  void tangent_command(core::AnimationTangentMode mode, std::optional<double> in = {},
                        std::optional<double> out = {}, bool symmetrize = false);
  void edit_field(int field, double value);

#include "fcurve_motion_side_controls.inc"

  core::EditorServices& editor_;
  FCurveCanvas::Command command_;
  FCurveCanvas* canvas_{};
  CurveKeyToolRail* tool_rail_{};
  QPushButton *presets_{}, *remove_motion_{}, *bake_motion_{};
  QPushButton *zero_length_{}, *zero_angle_{}, *frame_selected_{};
  QPushButton* tangent_actions_[3]{};
  MotionPresetPicker* picker_{};
  void ensure_picker();
  QComboBox* motion_side_{};
  QComboBox *interpolation_{}, *mode_{};
  ui::ScrubbableDoubleSpinBox* fields_[4]{};
  std::vector<core::TrackKeyRef> last_key_selection_;
  bool refreshing_{}, last_transaction_{};
  int editing_field_{-1};
  double baseline_frame_{};
  core::AnimationTangentMode baseline_mode_{};
  // While hidden behind the dope sheet (or by editor docking), refreshes only mark
  // the curves stale; showing the editor applies them.
  bool refresh_pending_{}, pending_model_change_{};
};

}  // namespace vecto::ui::windows
