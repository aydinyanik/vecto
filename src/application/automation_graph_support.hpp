#pragma once
// API-020: resolution of protocol graph refs, objects and graph parameter addresses against existing document
// identities only (untrusted text is never interned as a Uuid).
#include "vecto/core/automation_graphs.hpp"
#include "vecto/core/document.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace vecto::core::automation_graph {
// An existing hierarchy object.
[[nodiscard]] std::optional<Uuid> object(const Document&, std::string_view id);
// A Material that owns a graph (shader-graph.md 12).
[[nodiscard]] std::optional<Uuid> material(const Document&, std::string_view id);
// The ref of an existing graph tag on an existing object, entering existing group nodes; `code` names the failure.
[[nodiscard]] std::optional<NodeGraphRef> resolve(const Document&, const GraphRefSpec&, std::string& code);
// A node of `graph` by its ID text.
[[nodiscard]] const PropertyGraphNode* node(const NodeGraphTag& graph, std::string_view id);
// A graph parameter or graph-enabled address naming an existing graph tag (and node) of `owner`'s graph scopes.
[[nodiscard]] bool known_address(const Document&, const Uuid& owner, std::string_view property);
}  // namespace vecto::core::automation_graph
