#pragma once
// Attributes rows of the kind-specific constraint settings (object_constraint_settings.hpp):
// Aim and curve axes, Align, Limit ranges, Distance, Path Follow position, Spring and
// Delay, Track's Hold and Stabilize (stabilize_controls.hpp). Rows show while every selected tag shares the kind and multi-edit them all.
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/object_constraint.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>

#include <array>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace vecto::ui { class NumericField; }

namespace vecto::ui::windows {
class StabilizeControls;

class ConstraintKindControls final {
 public:
  struct Hooks final {
    // Every selected tag's address of a member, and an edit of all of them.
    std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)> addresses;
    std::function<void(std::string_view, core::PropertyValue, bool streaming)> edit;
    // The numeric drag gesture: begin (false when refused), commit and cancel.
    std::function<bool()> begin;
    std::function<void()> commit, cancel;
    std::function<void()> changed;
    std::function<void(QString)> failed;
  };
  ConstraintKindControls(core::EditorServices& editor, Hooks hooks, QWidget* parent, QVBoxLayout* layout);
  ~ConstraintKindControls();
  void refresh(const std::vector<const core::ConstraintTag*>& tags);

 private:
  core::EditorServices& editor_;
  Hooks hooks_;
  QComboBox* axis_{};
  QWidget* axis_row_{};
  AnimationKeyButton* axis_key_{};
  QComboBox* distance_mode_{};
  QWidget* distance_mode_row_{};
  AnimationKeyButton* distance_mode_key_{};
  std::array<MixedStateCheckBox*, core::kConstraintTagBooleans.size()> flags_{};
  std::array<QWidget*, core::kConstraintTagBooleans.size()> flag_rows_{};
  std::array<AnimationKeyButton*, core::kConstraintTagBooleans.size()> flag_keys_{};
  std::array<ui::NumericField*, core::kConstraintTagNumbers.size()> numbers_{};
  std::array<AnimationKeyButton*, core::kConstraintTagNumbers.size()> number_keys_{};
  std::unique_ptr<StabilizeControls> stabilize_;  // Stabilize's Reference Frame, modes and Smoothing
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
