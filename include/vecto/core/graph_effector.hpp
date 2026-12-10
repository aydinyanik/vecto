#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/node_graph.hpp"

namespace vecto::core {
// Immutable native Effectors, in order, in the graph's private evaluation
// workspace with their Field layers. A graph Cloner applies them through the
// native effector evaluator; nothing is baked into the Effectors or Fields.
struct GraphEffector final {
  std::shared_ptr<const Document> document;
  std::vector<EffectorAssignment> effectors;
  Uuid identity{}; // The constructing node.
};
} // namespace vecto::core
