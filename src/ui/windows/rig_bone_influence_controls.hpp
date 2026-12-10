#pragma once
// Bone Attributes: the selected Bones' influence on each Weighted or Mesh Rig Binding they
// drive (rig_binding.bone.<bone>.influence, a channel of the binding). One row per
// binding multi-edits every selected Bone of it; keys, Auto Key and reset use the
// shared component paths.
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"

#include <QtWidgets/QVBoxLayout>

#include <functional>
#include <utility>
#include <vector>

namespace vecto::ui { class NumericField; }

namespace vecto::ui::windows {

class RigBoneInfluenceControls final : public QWidget {
 public:
  RigBoneInfluenceControls(core::EditorServices& editor, std::function<void()> changed,
                           std::function<void()> preview, std::function<void(QString)> failed,
                           QWidget* parent = nullptr);
  // Rebuilds the rows when the driven bindings change; hidden without any.
  void refresh();

 private:
  struct Row final {
    core::Uuid binding;
    ui::NumericField* field{};
    AnimationKeyButton* key{};
  };
  [[nodiscard]] std::vector<core::Uuid> selected_bones() const;
  [[nodiscard]] std::vector<std::pair<core::Uuid, core::Uuid>> pairs(const core::Uuid& binding) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(const core::Uuid& binding) const;
  void rebuild(const std::vector<core::Uuid>& bindings);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  QVBoxLayout* rows_layout_{};
  std::vector<Row> rows_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
                       [this](const core::ActionResult& result) {
                         if (!result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
                         changed_();
                         refresh();
                       }};
};

}  // namespace vecto::ui::windows
