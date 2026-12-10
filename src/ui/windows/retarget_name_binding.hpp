#pragma once
// The Retarget window when either character has no Character Definition (plan section 10.4): the
// clip's parts bind to the target's objects by name, then parent name, with a pick where a row needs
// one, as Apply Clip's binding preview did; Root Motion replaces Keep Root Placement.
#include "vecto/core/animation_clip_binding.hpp"
#include "vecto/core/retarget_map.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {

class RetargetNameBinding final : public QWidget {
 public:
  // `picked` runs after a row's pick changed the plan.
  RetargetNameBinding(core::EditorServices& editor, std::function<void()> picked, QWidget* parent);

  // Rebuilds the rows for playing the clip source `clip` on `target`; picks made for the same clip
  // and target stay.
  void show_binding(const core::Uuid& clip, const core::Uuid& target);
  [[nodiscard]] const core::AnimationClipBindingPlan& plan() const noexcept { return plan_; }
  [[nodiscard]] const std::vector<core::AnimationClipBinding>& chosen() const noexcept { return chosen_; }
  // The placed clip's Root Motion; empty when the clip does not move the character itself.
  [[nodiscard]] std::optional<core::RootMotion> root_motion() const;

 private:
  struct Row final {
    core::Uuid slot;
    QComboBox* target{};
    QLabel* status{};
  };

  void update_plan();

  core::EditorServices& editor_;
  std::function<void()> picked_;
  core::Uuid clip_;
  core::Uuid target_;
  core::AnimationClipBindingPlan plan_;
  std::vector<core::AnimationClipBinding> chosen_;
  std::vector<Row> rows_;
  QGridLayout* grid_{};
  QWidget* table_{};
  QLabel* same_{};
  QLabel* title_{};
  QWidget* root_row_{};
  QComboBox* root_motion_{};
  QLabel* issues_{};
};

}  // namespace vecto::ui::windows
