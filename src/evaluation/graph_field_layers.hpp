#pragma once
// The Fields a graph evaluated for a node's Field sockets (procedural-materials.md, MAT-012):
// FX nodes and Primitive nodes resolve their source layers through them.
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/graph_field.hpp"

#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

struct EvalContext;
class Document;

// One Field socket's parameter and the Field the graph evaluated for it.
using GraphFieldSocketValue = std::pair<std::string, std::shared_ptr<const GraphField>>;

// Gives a node's source layers (field_id = the wired node) the Fields evaluated for its
// sockets: a layer reads the Field of a socket among its targets, and a Field List becomes a
// group of its layers. `source` receives the one document holding them all. False when
// nothing is wired, or (with a warning) when the Fields come from different documents.
[[nodiscard]] bool resolve_graph_field_layers(const EvalContext& eval, std::span<const GraphFieldSocketValue> wired,
                                              std::vector<FieldAssignment>& layers, std::shared_ptr<const Document>& source);

}  // namespace vecto::core
