#pragma once
#include "vecto/core/node_graph.hpp"
#include <QtGui/QColor>
#include <QtCore/QStringList>
#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {
QString graph_property_socket_type(std::span<const core::GraphWriteProperty> specs, std::string_view socket);
QString graph_output_type(const core::PropertyGraphNode& node,
    std::span<const core::GraphWriteProperty> specs = {}, std::string_view socket = {},
    const std::optional<core::GraphValue>& inspected = {});
QString graph_input_type(const core::PropertyGraphNode& node, std::size_t port,
    std::span<const core::GraphWriteProperty> specs = {});
bool graph_port_accepts(const QString& input, const QString& output);
// The wires a Material graph accepts (shader-graph.md 5.1): value types convert.
bool graph_port_accepts_shader(const QString& input, const QString& output);
QColor graph_socket_color(const QString& type);
// A Material node's output sockets (core::graph_shader_outputs) as card sockets, and the
// hover help of one of them; empty for other nodes.
std::vector<core::GraphSocketDefinition> node_graph_shader_output_sockets(core::PropertyGraphNodeKind kind);
QString node_graph_shader_output_help(const core::PropertyGraphNode& node, std::string_view socket);
} // namespace vecto::ui::windows
