#pragma once
#include "node_graph_native_row.hpp"
#include "node_graph_profile_controls.hpp"
#include "node_graph_reference_controls.hpp"
#include "node_graph_property_controls.hpp"
#include "track_constraint_controls.hpp"
#include <QtCore/QRectF>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsView>

namespace vecto::ui::windows {
// One host per canvas; bindings are copies, never document-node pointers.
class NodeGraphCardEditor final : public QObject {
 public:
  struct Binding {
    core::PropertyGraphNode node;
    core::NativeGraphProperty spec;
    std::string type_label;
    QRectF rect;
    NodeGraphNativeRow::Addresses addresses;
    bool profile{};
    NodeGraphProfileView profile_view;
    std::function<void(NodeGraphProfileView)> save_profile_view;
    std::function<void(int)> schema_changed;
    QString help;
    bool reference{}, outputs{};
    std::function<void(core::GraphObjectReference)> reference_changed;
    std::function<QString(const core::Uuid&)> reference_name;
    ObjectReferenceSample reference_sample;
    // An FX source row (MAT-010b): with `reference`, the reference editor in its FX source form,
    // showing `source_state` (read again on each node refresh) and sending picks to `source_changed`.
    struct SourceState {
      QString label;
      std::optional<core::Uuid> value;
      QString name, resolved;
    };
    std::function<std::optional<SourceState>()> source_state;
    std::function<core::ActionResult(std::optional<core::Uuid>)> source_changed;
    std::function<QWidget*()> track_factory, widget_factory;
    std::function<core::ActionResult(const core::AnimationValue&)> apply;
    // A text structure row (Rasterize Attribute's attribute name): the edited text.
    std::function<void(const std::string&)> structure_text;
    std::vector<core::GraphWriteProperty> property_specs;
    NodeGraphPropertyView property_view;
    std::set<std::string> connected_outputs;
    std::map<std::string, std::optional<core::GraphValue>> inspections;
    std::function<void(NodeGraphPropertyView)> save_property_view;
  };
  NodeGraphCardEditor(QGraphicsView& view, core::EditorServices& editor,
      std::function<void()> changed, std::function<void(QString)> failed);
  ~NodeGraphCardEditor() override;
  std::function<std::optional<Binding>(QPointF)> resolve;
  std::function<std::optional<Binding>(const core::Uuid&, std::string_view)> bindingFor;
  std::function<bool(bool)> tab;
  std::function<void()> presentationChanged;
  std::function<void(const core::Uuid&, std::string_view)> activeChanged;
  bool activate(const Binding& binding, bool focus = false);
  void refresh();
  void refreshNode(const core::PropertyGraphNode&);
  void setInspection(std::string_view, const std::optional<core::GraphValue>&);
  void setRect(QRectF rect);
  // Stacks the editor just above its card so cards dragged over it cover it.
  void setStackOrder(double z) { if (proxy_) proxy_->setZValue(z); }
  void clear(bool cancel = false);
  NodeGraphNativeRow* row() const { return row_; }
  bool compound() const { return references_ || outputs_ || track_ || custom_; }
  QWidget* control() const { return proxy_ ? proxy_->widget() : nullptr; }
  const core::Uuid& node() const { return node_; }
  const std::string& property() const { return property_; }
  bool pinned() const;
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
 private:
  void applyTheme();
  bool referenceDrag(QEvent*);
  void refreshSource();
  QGraphicsView& view_;
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QPointer<QGraphicsProxyWidget> proxy_;
  QPointer<NodeGraphNativeRow> row_;
  QPointer<NodeGraphProfileControls> profiles_;
  QPointer<NodeGraphReferenceControls> references_;
  QPointer<NodeGraphPropertyControls> outputs_;
  QPointer<TrackReferencePicker> track_;
  QPointer<QWidget> custom_;
  std::function<void(NodeGraphProfileView)> save_profile_view_;
  std::function<std::optional<Binding::SourceState>()> source_state_;
  core::Uuid node_;
  std::string property_;
  bool release_queued_{};
};
}
