#pragma once
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "attachment_controls.hpp"
#include "rope_controls.hpp"
#include "generate_controls.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "physics_bake_dialog.hpp"
#include "breakable_controls.hpp"
#include "idle_prebuilder.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/physics.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class PhysicsControls final : public QWidget {
 public:
  void set_preview(std::function<void()> callback);
  PhysicsControls(core::EditorServices& editor, std::function<void()> changed,
                  std::function<void(QString)> failed, QWidget* parent = nullptr,
                  std::function<std::optional<core::Uuid>(QPoint)> object_at_global = {},
                  bool staged = false);
  // A staged panel builds its components after the constructor: prebuild() queues
  // one idle unit per component, and refresh() builds any still pending.
  void prebuild() { build_.prebuild(this); }
  void refresh();
 private:
  void build_body(QVBoxLayout* outer, const std::function<void()>& child_changed);
  ui::ScrubbableDoubleSpinBox* number(QString id, QString label, QString units, double low,
      double high, double initial, double step, int decimals, QVBoxLayout* layout);
  bool start_number();
  // A failed edit inside the numeric gesture cancels it, then reports.
  void stream(const core::ActionResult& result);
  void preview(const core::ActionResult& result);
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_; std::function<void()> changed_, preview_; std::function<void(QString)> failed_;
  RopeControls* ropes_{};
  GenerateControls* fluid_{};
  QPushButton* add_fluid_{};
  QPushButton* add_granular_{};
  QWidget* body_controls_{};AttachmentControls* attachments_{};
  QPushButton *add_body_{}, *add_soft_{}, *make_static_{}, *unbake_{}, *bake_{};
  QLabel* bake_state_{};
  QCheckBox* mesh_visible_{};QLabel* mesh_counts_{};
  QComboBox *mode_{}, *shape_{}; QLabel *mass_{}; QFormLayout* body_form_{};
  CollapsibleAttributeSection* soft_group_{};
  std::vector<AnimationKeyButton*> keys_;
  std::vector<ui::ScrubbableDoubleSpinBox*> numbers_;
  std::vector<std::pair<MixedStateCheckBox*, bool core::RigidBodyIntent::*>> flags_;
  MixedStateCheckBox* particle_collisions_{};
  BreakableControls* breakable_{};
  bool refreshing_{};
  StagedBuild build_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }};
};
} // namespace vecto::ui::windows
