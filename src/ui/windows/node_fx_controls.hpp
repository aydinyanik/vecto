#pragma once
#include "inspector_refresh.hpp"
#include "node_graph_group_controls.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/node_presets.hpp"
#include <QtCore/QTimer>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QFrame>

namespace vecto::ui::windows {
void paint_node_fx_indicator(QPainter& painter, QRect rect, const QWidget& theme, bool enabled, bool hovered);
// Desktop-owned navigation to a graph (and optionally one of its nodes).
// Unset in isolated widgets and tests.
std::function<void(core::NodeGraphRef, std::optional<core::Uuid>)>& node_graph_navigation();
// Desktop-owned: selects `node` in the Node Graph editor when it shows graph `ref`, without
// opening the editor or moving its view. Unset in isolated widgets and tests.
std::function<void(core::NodeGraphRef, core::Uuid)>& node_graph_selection();
// Desktop-owned: switches an open Node Graph editor to graph `ref` without changing the object
// selection (a single click on a Material, Material tag or FX Graph). A closed editor stays
// closed and keeps its graph. Unset in isolated widgets and tests.
std::function<void(core::NodeGraphRef)>& node_graph_show();
// The graph of a document Material or a Material object; empty for anything else.
std::optional<core::NodeGraphRef> material_graph_ref(const core::Document& document, const core::Uuid& material);

// Object-level presets (e.g. Text) for the selection: Node FX → category → preset.
void add_object_node_fx_menu(QMenu& menu, core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed);

// The ordered Node FX stack: one section per graph tag with the exposed inputs
// of its group placements. Shared by the property flyout and the Nodes tab.
// Instances edit their source; matching placements across a multi-selection
// are edited together.
class NodeFxStackControls final : public QWidget {
 public:
  NodeFxStackControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void(QString)> failed, bool reorderable, QWidget* parent = nullptr);
  // An empty property lists every graph on the owners (Nodes tab).
  void setTargets(std::vector<core::AnimationPropertyAddress> targets);
  [[nodiscard]] bool empty() const;
  void refresh();
 private:
  // Group placements expose interface controls; Curve Map nodes expose ranges and curve.
  // Query nodes (Sample Field, Raycast, Clip Timing) expose a target picker.
  struct Section final { core::NodeGraphRef graph, source; std::vector<core::Uuid> placements, curves, targets; bool link{}; };
  void pickTarget(const core::NodeGraphRef& source, const core::Uuid& node, std::optional<core::Uuid> target);
  [[nodiscard]] std::vector<Section> sections(const core::Uuid& owner, std::string_view property) const;
  // The links matching `link` (same driven property) across the targets, `link` first.
  [[nodiscard]] std::vector<core::NodeGraphRef> links(const core::NodeGraphRef& link) const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(const core::Uuid& definition, std::string_view field) const;
  void rebuild(const std::vector<Section>& stack);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  bool reorderable_{};
  std::vector<core::AnimationPropertyAddress> targets_;
  InspectorRefresh refresh_;
  std::size_t count_{};
};

// An overlay in the anchor's window, not a grabbing popup: its object pickers sample the
// canvas and the Object Manager, and rows drag into them. It sits in the canvas area beside
// the anchor's panel and closes on Escape or a press outside it, the anchor and dropdown
// popups. On the Object Manager rows a click closes it and a drag keeps it open.
class NodeFxFlyout final : public QFrame {
 public:
  NodeFxFlyout(core::EditorServices& editor, std::function<void()> changed, std::function<void(QString)> failed);
  void showFor(QWidget& anchor, std::vector<core::AnimationPropertyAddress> targets);
  void setAnchor(QWidget* anchor) { anchor_ = anchor; }
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
 private:
  NodeFxStackControls* stack_{};
  QPointer<QWidget> anchor_;
  std::optional<QPoint> row_press_;  // Global position of a press on the Object Manager rows.
};

// Glyph-only sparkles indicator in a numeric field's auxiliary slot.
class AttributeNodeButton final : public QAbstractButton {
 public:
  explicit AttributeNodeButton(QWidget* parent);
  std::function<void()> doubleClicked;
 protected:
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void paintEvent(QPaintEvent*) override;
};

// Shows the indicator on properties written by a node graph. A single click
// opens the stack flyout (after the double-click interval); a double click
// opens the Node Graph editor at the first graph's preset node.
class AttributeNodeBinding final : public QObject {
 public:
  AttributeNodeBinding(core::EditorServices& editor, ui::ScrubbableDoubleSpinBox* field,
      std::function<void()> changed, std::function<void(QString)> failed);
  ~AttributeNodeBinding() override;
  void refresh(const std::vector<core::AnimationPropertyAddress>& addresses);
  void addContextActions(QMenu& menu);
 private:
  void openGraph();
  core::EditorServices& editor_;
  QPointer<ui::ScrubbableDoubleSpinBox> field_;
  QPointer<AttributeNodeButton> button_;
  QPointer<NodeFxFlyout> flyout_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::vector<core::AnimationPropertyAddress> addresses_, targets_;
  std::vector<core::NodeGraphRef> graphs_;
};
} // namespace vecto::ui::windows
