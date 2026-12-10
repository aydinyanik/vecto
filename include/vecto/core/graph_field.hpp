#pragma once
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/node_graph.hpp"

namespace vecto::core {
// Immutable native Field in a sampled document. Its references, painted data,
// layers and transforms retain their native meaning; no weights are baked.
struct GraphField final {
  std::shared_ptr<const Document> document;
  Uuid target;
  Uuid identity{}; // Stable node/resource identity for retained viewport previews.
  // A Field List samples these layers as one stack instead of `target` alone.
  std::vector<FieldAssignment> layers{};
};
} // namespace vecto::core
