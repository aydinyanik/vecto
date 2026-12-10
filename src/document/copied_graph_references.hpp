#pragma once
// The copy remap of node-graph references (Document::copy_hierarchy_into): a copied object's graphs
// address its components by id, so after the copy renews those ids every graph follows them.
// Absolute object references follow copied objects (`mapped`), constraint-tag sockets follow the
// renewed tags, and FX parameter scopes and sockets follow the component map selected by
// `renewed` for their effective object reference. Connected output sockets use the source
// node's reference, which can address a different copy with independently renewed Style IDs.
#include "vecto/core/document_value_types.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
struct NodeGraphTag;
struct GraphObjectReference;
void remap_copied_graph_references(std::vector<NodeGraphTag>& graphs, const std::function<Uuid(const Uuid&)>& mapped,
                                   const std::vector<std::pair<std::string, Uuid>>& tag_renames,
                                    const std::function<const std::unordered_map<std::string, Uuid>&(
                                        const GraphObjectReference&)>& renewed,
                                    const std::unordered_map<std::string, Uuid>* bindings = nullptr);
}  // namespace vecto::core
