#pragma once
#include "vecto/core/node_graph.hpp"

#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <optional>
#include <string_view>

namespace vecto::core { struct EditorServices; }
namespace vecto_desktop::automation {
// API-020: the node catalog (`graph_catalog`), graph describe (`graph_describe`, read) and graph edits
// (`graph_edit`) on the editor thread (docs/slices/API-020-graphs.md).
[[nodiscard]] QJsonObject graph_catalog(const QJsonObject& params);
[[nodiscard]] QJsonObject describe_graphs(vecto::core::EditorServices&, const QJsonObject& params);
[[nodiscard]] bool graph_method(const QString& method);
[[nodiscard]] QJsonObject graph_mutation(const QJsonObject& params, vecto::core::EditorServices&);

// The graph canvas's socket types of a node (its painted card's rule); `inspected` is the node's latest
// evaluated value, which refines polymorphic outputs as on the canvas.
[[nodiscard]] QString graph_port_input_type(const vecto::core::Document&, const vecto::core::Uuid& owner,
                                            const vecto::core::PropertyGraphNode&, std::size_t port);
[[nodiscard]] QString graph_port_output_type(const vecto::core::Document&, const vecto::core::Uuid& owner,
                                             const vecto::core::PropertyGraphNode&, std::string_view socket,
                                             const std::optional<vecto::core::GraphValue>& inspected = {});
}  // namespace vecto_desktop::automation
