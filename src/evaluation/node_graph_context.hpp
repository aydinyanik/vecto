#pragma once
// Private to the shared node-graph engine (evaluate_node_graphs): the identity of a node within one
// evaluation pass. A pass evaluates the enabled graph tags in Object Manager order; each tag's
// evaluated graph (resolved, instanced or group-expanded) is one GraphSlot whose nodes are the
// pass's contexts [base, base + nodes.size()). Every per-pass memo is keyed by a context index and
// a socket slot of the compiled index (detail::GraphProgramIndex), never by a string.
#include "vecto/core/node_graph.hpp"

#include <cstdint>
#include <optional>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::graph_engine {
using K = PropertyGraphNodeKind;
// No dense slot: the socket is not wired into the node (inspection, internal sockets).
inline constexpr std::uint32_t kNoSlot = ~std::uint32_t{};

struct GraphSlot final {
  NodeGraphRef ref;              // the published (owner, tag) of the graph's diagnostics and inspections
  const NodeGraphTag* graph{};   // the evaluated graph; storage outlives the pass (document, cache or pass)
  std::uint32_t base{};          // context index of graph->nodes.front()
  std::size_t stack{};           // position in its owner's stack of enabled graph tags
  // Per node of an expanded graph, the authored node (and socket) it stands for; null otherwise.
  const std::vector<std::optional<GraphNodeRef>>* origins{};
  // The retained expansion's generation (GraphEvaluationCache::Expansion); 0 when the graph's
  // storage is not retained across passes, so its node parameters are compared on each use.
  std::uint64_t generation{};
  const GraphEvaluationCache::Expansion* expansion{};  // the retained expansion, if any
  // An FX Graph's value part (fx_graph_value_graph) for the owner carrying its Style: its
  // writes are that owner's overrides (GraphEvaluation::fx_overrides), never published.
  bool fx{};
};

// A node of the pass. `slot` and `node` borrow the pass's storage (GraphPass::slots, the graph).
struct Context final {
  const GraphSlot* slot{};
  const PropertyGraphNode* node{};
  [[nodiscard]] const NodeGraphRef& graph() const noexcept { return slot->ref; }
  [[nodiscard]] const NodeGraphTag& tag() const noexcept { return *slot->graph; }
  [[nodiscard]] std::uint32_t index() const noexcept {
    return slot->base + static_cast<std::uint32_t>(node - slot->graph->nodes.data());
  }
  // Another node of the same graph (a pointer into tag().nodes).
  [[nodiscard]] Context sibling(const PropertyGraphNode* other) const noexcept { return {slot, other}; }
  [[nodiscard]] const GraphNodeRef* origin() const noexcept {
    if (!slot->origins) return nullptr;
    const auto& origin = (*slot->origins)[static_cast<std::size_t>(node - slot->graph->nodes.data())];
    return origin ? &*origin : nullptr;
  }
};

// One memoized socket value of a pass: state 0 absent, 1 in evaluation (a revisit is a cycle), 2 done.
struct MemoValue final {
  unsigned state{};
  std::optional<GraphValue> number;
};
}  // namespace vecto::core::graph_engine
