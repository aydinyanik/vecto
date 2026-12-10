#pragma once
// Rig Binding Attributes: the Bones the selected binding follows, in their hierarchy
// (indented, each with the color it shows on the canvas). Each row shows a Bone's
// influence (rig_binding.bone.<bone>.influence, keyable, applied by Weighted and Mesh
// bindings), selects the Bone and removes it. Bones dragged in from the Object Manager
// join with every Bone below them; Add Selected Bones adds the selected ones; Rebind
// recaptures (DrawingLayerCommands::set_rig_binding_bones, rebind_rig).
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"

#include <QtWidgets/QVBoxLayout>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QPushButton;
namespace vecto::ui { class NumericField; }

namespace vecto::ui::windows {

class RigBindingBoneControls final : public QWidget {
 public:
  RigBindingBoneControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                         std::function<void(QString)> failed, QWidget* parent = nullptr);
  // Rebuilds the rows when the inspected binding or its Bones change; hidden without one.
  void refresh();

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void paintEvent(QPaintEvent* event) override;

 private:
  struct Row final {
    core::Uuid bone;
    QString name;
    int depth{};
    QWidget* line{};
    ui::NumericField* field{};
    AnimationKeyButton* key{};
  };
  [[nodiscard]] std::optional<core::Uuid> binding() const;
  // The bound Bones in hierarchy order, each with its depth below the topmost of them.
  [[nodiscard]] std::vector<std::pair<core::Uuid, int>> ordered_bones() const;
  // Bones `ids` name: Bones with every Bone below them, Groups with the Bones inside.
  [[nodiscard]] std::vector<core::Uuid> bones_of(const std::vector<core::Uuid>& ids) const;
  void add(const std::vector<core::Uuid>& bones);
  void rebuild(const std::vector<std::pair<core::Uuid, int>>& bones);
  void report(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  QVBoxLayout* rows_layout_{};
  QLabel* empty_{};
  QPushButton *add_{}, *rebind_{};
  std::optional<core::Uuid> shown_binding_;
  std::vector<Row> rows_;
  bool refreshing_{}, dropping_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
                       [this](const core::ActionResult& result) {
                         if (!result.ok && !result.message.empty()) failed_(QString::fromStdString(result.message));
                         changed_();
                         refresh();
                       }};
};

}  // namespace vecto::ui::windows
