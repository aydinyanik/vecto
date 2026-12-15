#pragma once
#include "vecto/core/text_effector.hpp"
#include "vecto/core/field_commands.hpp"

#include "vecto/core/editor_types.hpp"
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "ui_icons.hpp"
#include "object_reference_picker.hpp"
#include "effector_field_creation_catalog.hpp"
#include "field_target_options.hpp"
#include "property_reset.hpp"
#include "mixed_value_widgets.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/sampler_animation.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/color_commands.hpp"
#include <QtGui/QStandardItemModel>
#include "field_layer_tree.hpp"
#include "spline_profile_editor.hpp"
#include "compact_appearance_color_control.hpp"
#include "menu_button.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <QtWidgets/QScrollArea>
#include <QtCore/QString>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class AssignmentControls final : public QScrollArea {
  struct ReferenceState {
    core::Uuid id;
    std::string name;
    int kind{};
    friend bool operator==(const ReferenceState&, const ReferenceState&) = default;
  };
  struct PageState {
    std::optional<core::NodeKind> owner_kind;
    bool cloner{};
    std::vector<core::EffectorAssignment> effectors;
    std::vector<core::FieldAssignment> fields;
    std::vector<ReferenceState> references, components;
    std::vector<std::pair<std::string, QString>> targets;
    friend bool operator==(const PageState&, const PageState&) = default;
  };
 public:
  enum class Mode { effectors, fields };
  AssignmentControls(vecto::core::EditorServices& editor, Mode mode, std::function<void()> committed,
                     std::function<void(QString)> failed, QWidget* parent = nullptr,
                     std::function<void()> preview = {}, std::function<core::SelectionState()> selection = {});
  void refresh();
  // Fields mode: selects `layer` of `owner` in the list. False when it is not shown here.
  bool reveal_layer(const core::Uuid& owner, const core::Uuid& layer);
 private:
  core::SelectionState assignment_selection() const;
  PageState page_state(const core::Uuid& owner) const;
  void replace(QWidget* page);
  void finish(const vecto::core::ActionResult& result);
#include "assignment_edit_helpers.inc"

  const std::vector<vecto::core::EffectorAssignment>* effector_assignments(
      const vecto::core::Uuid& owner) const;
  void build_effectors(QVBoxLayout& layout, const vecto::core::Uuid& owner);
  std::vector<ModifierTargetOption> modifier_targets(
      const vecto::core::Uuid& owner) const;
  const std::vector<vecto::core::FieldAssignment>* assignments(const vecto::core::Uuid& owner) const;
  void build_text_number_settings(QVBoxLayout& layout);
#include "field_layer_edit_controls.inc"
#include "field_layer_properties.inc"
#include "field_layer_typed_controls.inc"
#include "field_echo_controls.inc"
#include "field_layer_list_controls.inc"
#include "field_layer_object_drop_controls.inc"
  vecto::core::EditorServices& editor_; Mode mode_; std::function<void()> committed_;
  std::function<void(QString)> failed_;
  std::function<void()> preview_;
  std::function<core::SelectionState()> selection_;
  EditGesture numeric_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish_numeric_edit(result); }};
  bool displayed_supported_{};
  std::optional<vecto::core::Uuid> displayed_primary_;
  std::vector<core::Uuid> displayed_selection_;
  std::uint64_t displayed_session_{}, displayed_revision_{};
  std::optional<PageState> displayed_page_state_;
  std::vector<std::function<void()>> value_refreshers_;
  int pending_vertical_scroll_{};
  int pending_horizontal_scroll_{};
  std::optional<core::Uuid> selected_layer_;
  std::vector<core::Uuid> collapsed_layers_;
  std::vector<std::string> creation_targets_{"*"};
};


}  // namespace vecto::ui::windows
