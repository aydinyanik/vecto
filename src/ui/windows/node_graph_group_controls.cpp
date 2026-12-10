#include "node_graph_group_controls.hpp"
#include "node_graph_socket_rows.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include <QtWidgets/QDoubleSpinBox>
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
NodeGraphGroupControls::NodeGraphGroupControls(core::EditorServices& editor, const core::PropertyGraphNode& node,
    NodeGraphNativeControls::Addresses addresses, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent, bool controls_only) : QWidget(parent) {
  setObjectName("nodeGraphGroupControls");
  auto* body = new QVBoxLayout(this); body->setContentsMargins(0, 0, 0, 0); body->setSpacing(6);
  if (node.kind == core::PropertyGraphNodeKind::geometry_property && !controls_only) {
    auto* property = new QComboBox(this); property->setObjectName("nodeGraphGeometryProperty");
    property->setAccessibleName("Geometry property"); property->setMinimumHeight(34);
    property->setToolTip("Choose the property to read. This changes the output socket schema.");
    for (const auto& spec : core::kGraphGeometryProperties) property->addItem(QString::fromUtf8(spec.label.data()));
    property->setCurrentIndex(int(node.integer)); bind_combo_default(property, 0); body->addWidget(property);
    // A schema change rebuilds this card; let the combo finish its signal/accessibility update first.
    connect(property, &QComboBox::currentIndexChanged, this,
        [this](int index) { const auto changed = propertyChanged; if (changed) changed(index); }, Qt::QueuedConnection);
  }
  const auto presentation = node_graph_socket_rows(editor.session.document(), node);
  // controls_only (Node FX flyout/tab): just the editable, unconnected inputs.
  const auto& sockets = presentation.inputs;
  for (std::size_t port = 0; port < sockets.size(); ++port) {
    const auto& socket = sockets[port];
    if (controls_only && core::graph_input(node, port)) continue;
    QWidget* row{};
    const auto properties = presentation.fields(port);
    if (properties.empty()) {
      row = new QLabel(QString::fromStdString(socket.name), this); row->setMinimumHeight(30);
    } else {
      auto fields = presentation.controls; fields.properties = properties;
      auto* controls = new NodeGraphNativeControls(editor, node, addresses, changed, failed, this, &fields);
      controls_.push_back(controls); named_.emplace_back(socket.name, controls); row = controls;
    }
    row->setToolTip(node_graph_socket_help(socket));
    body->addWidget(row); inputs_.push_back(row);
  }
  for (const auto& socket : presentation.outputs) {
    if (controls_only) break;
    auto* row = new QLabel(QString::fromStdString(socket.name), this);
    row->setAlignment(Qt::AlignRight | Qt::AlignVCenter); row->setMinimumHeight(30);
    row->setToolTip(QString::fromUtf8(core::graph_socket_type_name(socket.type).data()) + "\n" + QString::fromStdString(socket.description)); body->addWidget(row);
    outputs_.emplace_back(node.kind == core::PropertyGraphNodeKind::group_value ? "" : socket.id.text(), row);
  }
  if (inputs_.empty() && outputs_.empty() && !controls_only) body->addWidget(new QLabel("No interface sockets", this));
}
void NodeGraphGroupControls::refresh() { for (auto* controls : controls_) controls->refresh(); }
void NodeGraphGroupControls::setInputUnit(std::string_view name, const QString& unit, double step) {
  for (const auto& [socket, controls] : named_)
    if (socket == name)
      for (auto* spin : controls->findChildren<QDoubleSpinBox*>())
        if (auto* field = dynamic_cast<ui::ScrubbableDoubleSpinBox*>(spin)) {
          field->setSuffix(QStringLiteral(" ") + unit);
          field->setSingleStep(step); field->setScrubStep(step); field->setScrubModifierSteps(step * .1, step * 10);
        }
}
std::optional<QRectF> NodeGraphGroupControls::inputRect(std::size_t port) const {
  if (port >= inputs_.size()) return {};
  const auto* row = inputs_[port]; return QRectF(row->mapTo(this, QPoint{}), row->size());
}
std::optional<QRectF> NodeGraphGroupControls::outputRect(std::string_view socket) const {
  for (const auto& [id, row] : outputs_) if (id == socket) return QRectF(row->mapTo(this, QPoint{}), row->size());
  return {};
}
}
