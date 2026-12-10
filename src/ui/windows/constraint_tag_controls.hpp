#pragma once
// Attributes page of the selected constraint tags (docs/features/constraints.md).
// Tag values multi-edit across every selected tag; targets edit the first tag.
#include "component_animation_controls.hpp"
#include "constraint_kind_controls.hpp"
#include "edit_gesture.hpp"
#include "mixed_value_widgets.hpp"
#include "object_reference_picker.hpp"
#include "rig_pose_controls.hpp"
#include "tag_basic_controls.hpp"
#include "vecto/core/object_constraint.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <array>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace vecto::ui { class NumericField; }
namespace vecto::core { struct TrackRef; }

namespace vecto::ui::windows {

class ConstraintTagControls final : public QWidget {
 public:
  // `pick` resolves the canvas object under a global point for the target sampler.
  ConstraintTagControls(core::EditorServices& editor, std::function<void()> changed,
                        std::function<void(QString)> failed,
                        std::function<std::optional<core::Uuid>(QPoint)> pick, QWidget* parent = nullptr);
  void refresh();
  // The Basic tab page (name and Enabled); the Attributes panel hosts it.
  [[nodiscard]] QWidget* mapping_page() const noexcept { return tag_basic_->mapping_page(); }
  [[nodiscard]] QWidget* basic_page() const noexcept { return tag_basic_->basic(); }
  [[nodiscard]] RigPoseControls* pose_controls() const noexcept { return poses_; }

 private:
  struct TargetRow final {
    core::Uuid entry;
    QWidget* box{};
    ObjectReferencePicker* object{};
    TypedReferencePicker<core::TrackRef>* track{};  // Track: one track of a Motion Tracker
    QComboBox* selection{};  // Attach: the target curve's Point Selection, or the nearest point
    QLabel* note{};
    std::array<ui::NumericField*, 6> numbers{};  // weight, offset x/y, rotation, scale x/y
    std::array<AnimationKeyButton*, 6> keys{};
  };

  [[nodiscard]] std::vector<const core::ConstraintTag*> shown_tags() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> tag_addresses(std::string_view member) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> target_addresses(const core::Uuid& entry,
                                                                             std::string_view member) const;
  void edit_tags(std::string_view member, core::PropertyValue value, bool streaming = false);
  void edit_target(const core::Uuid& entry, std::string_view member, double value);
  void setup_ik(QVBoxLayout* layout);
  void refresh_ik(const std::vector<const core::ConstraintTag*>& tags);
  void rebuild_targets(const core::ConstraintTag& tag);
  void refresh_targets(const core::ConstraintTag& tag);
  void refresh_selection(TargetRow& row, const core::ConstraintTarget& target);
  void add_number(QBoxLayout* layout, ui::NumericField*& row, AnimationKeyButton*& key, QString label,
                  QString name, double default_value, double minimum, double maximum, int decimals,
                  std::function<std::vector<core::AnimationPropertyAddress>()> addresses,
                  std::function<void(double)> edit, QWidget* parent);
  bool begin();
  void report(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::function<std::optional<core::Uuid>(QPoint)> pick_;
  std::unique_ptr<TagBasicControls> tag_basic_;
  QWidget* constraint_content_{};
  ui::NumericField* strength_{};
  QComboBox* space_{};
  QWidget* space_row_{};
  std::unique_ptr<ConstraintKindControls> settings_;  // kind-specific settings
  RigPoseControls* poses_{};                          // Poses tags
  std::array<MixedStateCheckBox*, 5> channels_{};
  std::array<QWidget*, 5> channel_rows_{};
  std::array<AnimationKeyButton*, 5> channel_keys_{};
  AnimationKeyButton *strength_key_{}, *space_key_{};
  QLabel* problem_{};
  QWidget* targets_box_{};
  QVBoxLayout* targets_layout_{};
  QPushButton *add_target_{}, *set_offset_{}, *reset_offset_{};
  QWidget* switch_box_{};  // Switch to Direct / Constraint (Transform and Parent)
  QComboBox* follow_space_{};  // Parent: the space followed, switched without a jump
  QWidget* follow_space_row_{};
  std::vector<TargetRow> targets_;
  // IK Chain tags.
  QWidget* ik_box_{};
  ObjectReferencePicker *ik_end_target_{}, *ik_bend_target_{};
  ObjectReferencePicker* chain_end_{};  // Spring Chain
  std::array<ui::NumericField*, core::kIkChainNumbers.size()> ik_numbers_{};
  std::array<AnimationKeyButton*, core::kIkChainNumbers.size()> ik_number_keys_{};
  std::array<MixedStateCheckBox*, core::kIkChainBooleans.size()> ik_flags_{};
  std::array<AnimationKeyButton*, core::kIkChainBooleans.size()> ik_flag_keys_{};
  QLabel* ik_status_{};
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
                       [this](const core::ActionResult& result) { report(result); refresh(); }};
};

}  // namespace vecto::ui::windows
