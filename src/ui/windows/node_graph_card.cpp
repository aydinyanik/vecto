#include "vecto/core/graph_shader.hpp"
#include "node_graph_card.hpp"
#include "node_graph_port_types.hpp"
#include "vecto/core/property_graph_node_kind.hpp"
namespace vecto::ui::windows {
QGraphicsItem* NodeGraphCard::item() const { return painted ? static_cast<QGraphicsItem*>(painted) : widget ? widget->graphicsProxyWidget() : nullptr; }
const core::PropertyGraphNode& NodeGraphCard::node() const { return painted ? painted->node() : widget->node(); }
QRectF NodeGraphCard::sceneBodyRect() const { return painted ? painted->sceneBodyRect() : widget->sceneBodyRect(); }
bool NodeGraphCard::fieldAt(QPointF local) const { return painted ? painted->fieldAt(local) : widget->fieldAt(local); }
std::optional<QRectF> NodeGraphCard::inputFieldRect(std::size_t port) const { return painted ? painted->inputFieldRect(port) : widget->inputFieldRect(port); }
std::optional<QPointF> NodeGraphCard::inputPosition(std::size_t port) const { return painted ? painted->inputPosition(port) : widget->inputPosition(port); }
std::optional<QPointF> NodeGraphCard::wirePosition(std::size_t port) const { return painted ? painted->wirePosition(port) : widget->inputPosition(port); }
std::size_t NodeGraphCard::inputPortCount() const { return painted ? painted->inputPortCount() : core::graph_input_count(node()); }
std::optional<QPointF> NodeGraphCard::outputPosition(std::string_view socket) const { return painted ? painted->outputPosition(socket) : widget->outputPosition(socket); }
std::vector<std::string> NodeGraphCard::outputSockets() const { return painted ? painted->outputSockets() : widget->outputSockets(); }
QString NodeGraphCard::outputType(std::string_view socket) const { return painted ? painted->outputType(socket) : widget->outputType(socket); }
QString NodeGraphCard::inputType(std::size_t port) const { return painted ? painted->inputType(port) : widget->inputType(port); }
QString NodeGraphCard::inputSocketType(std::size_t port) const { return painted ? painted->inputSocketType(port) : widget->inputSocketType(port); }
QString NodeGraphCard::inputSocketHelp(std::size_t port) const { return painted ? painted->inputSocketHelp(port) : QString{}; }
QString NodeGraphCard::outputSocketHelp(std::string_view socket) const {
  return painted ? painted->outputSocketHelp(socket) : node_graph_shader_output_help(node(), socket);
}
bool NodeGraphCard::acceptsConnection(std::size_t port, const NodeGraphCard& source, std::string_view socket) const {
  if (widget && source.widget) return widget->acceptsConnection(port, *source.widget, socket);
  // A wire touching a Material graph node converts value types (shader-graph.md 5.1), as does one
  // into a Material Noise's Vector3 Position, Offset, Rotation or Scale socket.
  const bool material_noise = node().kind == core::PropertyGraphNodeKind::noise && inputType(port) == QStringLiteral("Vector3");
  if (core::graph_is_shader(node().kind) || core::graph_is_shader(source.node().kind) || material_noise)
    return graph_port_accepts_shader(inputType(port), source.outputType(socket));
  return graph_port_accepts(inputType(port), source.outputType(socket));
}
void NodeGraphCard::hoverConnection(std::optional<QPointF> point) { if (painted) painted->hoverConnection(point); else widget->hoverConnection(point); }
void NodeGraphCard::previewInput(std::optional<std::size_t> port) {
  if (painted) painted->previewInput(port);
  else if (widget && widget->previewInput) widget->previewInput(port);
}
bool NodeGraphCard::setConnectedInputTypes(std::vector<QString> types) { return painted ? painted->setConnectedInputTypes(std::move(types)) : widget->setConnectedInputTypes(std::move(types)); }
void NodeGraphCard::setConnectedOutputs(std::set<std::string> outputs) { if (painted) painted->setConnectedOutputs(std::move(outputs)); else widget->setConnectedOutputs(std::move(outputs)); }
void NodeGraphCard::setInspection(std::optional<core::GraphValue> value, std::string_view socket) { if (painted) painted->setInspection(std::move(value), socket); else widget->setInspection(std::move(value), socket); }
void NodeGraphCard::refresh(const core::PropertyGraphNode& node, bool selected, double frame, double fps, QString diagnostic) {
  if (painted) painted->refresh(node, selected, frame, fps, std::move(diagnostic)); else widget->refresh(node, selected, frame, fps, std::move(diagnostic));
}
}
