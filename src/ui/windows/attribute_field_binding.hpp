#pragma once
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtWidgets/QAbstractButton>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class QEnterEvent;
class QEvent;
class QMenu;
class QPaintEvent;

namespace vecto::core {
struct ActionResult;
struct AnimationPropertyAddress;
struct EditorServices;
struct Uuid;
enum class FieldKind : std::uint8_t;
struct FieldAssignment;
struct NodeGraphRef;
struct NodeGraphTag;
}  // namespace vecto::core

namespace vecto::ui {
class NumericLineEdit;
class ScrubbableDoubleSpinBox;
}  // namespace vecto::ui

namespace vecto::ui::windows {
// Paint only the glyph: no button background, border, hover fill or focus frame.
class AttributeFieldButton final : public QAbstractButton {
 public:
  explicit AttributeFieldButton(QWidget* parent);
 protected:
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void paintEvent(QPaintEvent*) override;
};

class AttributeFieldBinding final : public QObject {
 public:
  AttributeFieldBinding(core::EditorServices& editor, ui::ScrubbableDoubleSpinBox* field,
      std::function<void()> changed, std::function<void(QString)> failed);
  ~AttributeFieldBinding() override;

  void refresh(const std::vector<core::AnimationPropertyAddress>& addresses);

  void addContextActions(QMenu& menu);

 protected:
  bool eventFilter(QObject*, QEvent* event) override;

 private:
  struct BoundLayer;
  bool accepts(core::FieldKind kind) const;
  std::vector<BoundLayer> boundLayers() const;
  std::vector<core::Uuid> boundFields() const;
  void addPointActions(QMenu& menu, const std::vector<BoundLayer>& layers);
  void editLayers(const std::vector<BoundLayer>& layers, const std::function<void(core::FieldAssignment&)>& edit);
  void revealInFieldList();
  // An object graph FX node's parameter (procedural-materials.md, MAT-012): its Field lives
  // in the graph, wired into the parameter's Field socket. The graph holding `target`'s FX.
  std::optional<core::NodeGraphRef> graphFxGraph(const core::AnimationPropertyAddress& target) const;
  bool graphFxTargets() const;
  // Applies `edit` to each target's graph as one graph edit per graph.
  void editGraphFxTargets(const std::function<std::string(core::NodeGraphTag&, const core::AnimationPropertyAddress&)>& edit);
  void updateState();
  void activate();
  void disconnectTargets(const std::vector<core::AnimationPropertyAddress>& targets);
  void finish(const core::ActionResult& result);
  core::EditorServices& editor_;
  QPointer<ui::ScrubbableDoubleSpinBox> field_;
  QPointer<ui::NumericLineEdit> line_;
  bool original_field_drops_{}, original_line_drops_{};
  QPointer<AttributeFieldButton> button_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<core::AnimationPropertyAddress> targets_;
};
} // namespace vecto::ui::windows
