#pragma once
// Attributes rows of Stabilize constraint tags (docs/features/motion-tracking.md 4.7, 7): the
// Reference Frame (shown as a source frame number) with Set Reference Here, Lock or Smooth for
// Position and for Rotation and Scale, and the Smoothing radius. Auto Scale and Hold are the
// shared kind flags (ConstraintKindControls). Rows show while every selected tag is a Stabilize
// tag and multi-edit them all.
#include "constraint_kind_controls.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <vector>

namespace vecto::ui { class NumericField; }

namespace vecto::ui::windows {

class StabilizeControls final {
 public:
  StabilizeControls(core::EditorServices& editor, const ConstraintKindControls::Hooks& hooks, QWidget* parent,
                    QVBoxLayout* layout);
  void refresh(const std::vector<const core::ConstraintTag*>& tags);

 private:
  void edit_reference(double number, bool streaming);
  core::EditorServices& editor_;
  const ConstraintKindControls::Hooks& hooks_;
  QWidget* reference_row_{};
  ui::NumericField* reference_{};
  AnimationKeyButton* reference_key_{};
  QToolButton* set_here_{};
  std::array<QComboBox*, 2> modes_{};
  std::array<QWidget*, 2> mode_rows_{};
  std::array<AnimationKeyButton*, 2> mode_keys_{};
  ui::NumericField* smoothing_{};
  AnimationKeyButton* smoothing_key_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
