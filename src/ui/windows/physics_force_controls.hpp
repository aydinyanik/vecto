#pragma once
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "property_reset.hpp"
#include "edit_gesture.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "noise_animation_controls.hpp"
#include "node_profile_tabs.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class PhysicsForceControls final : public QWidget {
 public:
  PhysicsForceControls(core::EditorServices& editor,std::function<void()> changed,std::function<void(QString)> failed,
      QWidget* parent,std::function<std::optional<core::Uuid>(QPoint)> pick={});
  void refresh();
 private:
  static double value(const core::PhysicsForceIntent& f,std::size_t i);
  std::vector<const core::PhysicsForceIntent*> selected()const;
  std::optional<core::Uuid> target_id()const;
  static std::string_view site_field(int i);
  std::vector<core::AnimationPropertyAddress> target_addresses(std::string_view field)const;
  void edit_target_value(std::string_view field,core::AnimationValue value);
  void refresh_target();
  void edit_target(const std::function<void(core::ForceTarget&)>& edit);
  void change(const std::function<void(core::PhysicsForceIntent&)>& edit);
  bool begin();
  void finish();
  void cancel();
  void report(const core::ActionResult& r);
  core::EditorServices& editor_;std::function<void()> changed_;std::function<void(QString)> failed_;
  QComboBox *kind_{},*scope_{},*application_{},*tag_{},*turbulence_mode_{};MixedStateCheckBox* local_{};
  QListWidget *targets_{},*exclusions_{};ObjectReferencePicker* picker_{};NoiseSettingsControl* noise_{};
  NodeProfileTabs* noise_remap_{};
  QWidget* noise_host_{};
  QLabel* body_title_{};
  void ensure_noise();
  AnimationKeyButton *kind_key_{},*scope_key_{},*local_key_{},*application_key_{},*turbulence_mode_key_{};
  std::array<AnimationKeyButton*,3> site_keys_{};
  std::array<AnimationKeyButton*,core::kForceProperties.size()> keys_{};
  std::array<ui::NumericField*,core::kForceProperties.size()> rows_{};
  std::array<ui::ScrubbableDoubleSpinBox*,core::kForceProperties.size()> numbers_{};
  std::array<ui::ScrubbableDoubleSpinBox*,3> site_{};bool refreshing_{};
  EditGesture gesture_{editor_,[this](QString message){failed_(std::move(message));},
      [this](const core::ActionResult& result){report(result);refresh();}};
};
} // namespace vecto::ui::windows
