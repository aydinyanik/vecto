#pragma once
#include "../numeric_field_factory.hpp"
#include "edit_gesture.hpp"
#include "component_animation_controls.hpp"
#include "vecto/core/node_graph.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
inline constexpr int kGraphVectorLabelWidth = 64, kGraphVectorRowSpacing = 4;
QRectF node_graph_vector_component_rect(QRectF row, bool scalar, std::size_t axis);
// Allocate all defaults once; sampled mode changes only alter row visibility.
class NodeGraphVectorControls final : public QWidget {
 public:
  using Addresses = std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)>;
  NodeGraphVectorControls(core::EditorServices& editor, Addresses addresses,
      std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent);
  std::function<void()> geometryChanged;
  std::optional<QRectF> inputRect(std::size_t port) const;
  void refresh(const core::PropertyGraphNode& node);
 private:
  void finish(bool cancel);
  struct Row {
    QWidget* widget{}; QLabel* label{};
    std::array<ui::NumericField*, 2> controls{};
    std::array<ui::ScrubbableDoubleSpinBox*, 2> fields{};
    std::array<AnimationKeyButton*, 2> keys{};
  };
  core::EditorServices& editor_;
  Addresses addresses_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::array<Row, 4> rows_{};
  QPointer<QWidget> active_;
  bool refreshing_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }, [this] { active_.clear(); }};
};
} // namespace vecto::ui::windows
