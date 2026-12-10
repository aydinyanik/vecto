#pragma once
// Private to the shared node-graph engine: compiling a pass. The walk over the enabled graph tags
// (instances, linked settings, retained group expansions) yields the pass's slots and contexts and
// checks them against the retained program (GraphEvaluationCache::program) with the keys the engine
// always used. A changed program recompiles its writers and destinations and rebuilds the dense
// index below; an unchanged one reuses it, so the per-pass path builds no per-node string keys. It
// still builds one expansion key per grouped graph (`owner:tag#n`) and one operation key per
// evaluation without a dense slot (inspection requests, unwired sockets).
#include "node_graph_context.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core::graph_engine {
struct GraphPass;
// Port classification by node kind and port (pure functions of both). Each is computed with the
// predicates pass_input always asked, only when first needed, and memoized on the compiled edge.
// An unconnected port's default value.
enum class PortDefault : std::uint8_t { none, boolean, string, noise, number, vector };
// A connected value's conversion: none, to Vec2D, to Number, or decided by the node's own
// authored value (native properties, Noise parameter ports).
enum class PortConversion : std::uint8_t { none, vector, number, authored };
[[nodiscard]] PortDefault graph_port_default(PropertyGraphNodeKind, std::size_t port);
[[nodiscard]] PortConversion graph_port_conversion(PropertyGraphNodeKind, std::size_t port);
}  // namespace vecto::core::graph_engine

namespace vecto::core::detail {
// Valid exactly while the retained program it was built from is unchanged (same contexts, nodes,
// wires and targets); the per-pass contexts then line up with it index for index.
struct GraphProgramIndex final {
  // A context's input port: its source context (kNone unconnected, kMissing a dangling id) and the
  // source's dense socket slot.
  // `flags` memoize the port's classification for the consuming node's kind: bits 0-2 its default
  // (+1, 0 unknown) and bits 3-5 its conversion (+1, 0 unknown).
  struct Edge final {
    static constexpr std::int32_t kNone = -1, kMissing = -2;
    std::int32_t source{kNone};
    std::uint32_t slot{graph_engine::kNoSlot};
    std::uint8_t flags{};
  };
  // One edge per port up to max(inputs, graph_input_count) of each context.
  std::vector<std::uint32_t> edge_offset;  // per context into edges; one more entry than contexts
  std::vector<Edge> edges;
  std::vector<std::uint32_t> input_count;  // graph_input_count per context
  std::vector<std::uint8_t> dispatch;      // graph_dispatch per context
  // Retained expansions whose nodes the program was last checked against: generation and base.
  std::unordered_map<const GraphEvaluationCache::Expansion*, std::pair<std::uint64_t, std::uint32_t>> verified;
  // Dense socket slots: the sockets wired out of each context, in first-use order.
  std::vector<std::uint32_t> slot_offset;  // per context into slot_socket; one more entry than contexts
  std::vector<std::string_view> slot_socket;  // views of the program's input_outputs
  // The retained operation entry (GraphEvaluationCache::values) of each dense slot, found by its
  // string key on first use. `epoch` invalidates it when the operation cache is cleared; `source`
  // is the expansion generation whose node parameters the entry is known to match (0: compare).
  struct Operation final {
    GraphEvaluationCache::Value* value{};
    std::uint64_t epoch{}, source{};
  };
  std::vector<Operation> operations;
  std::uint64_t operations_epoch{1};
  // Per compiled writer (GraphEvaluationCache::writers): its first channel, and the destination
  // lists of its first and second channel (the second is null for a single channel).
  struct Writer final {
    std::string first;
    const std::vector<std::size_t>* first_writers{};
    const std::vector<std::size_t>* second_writers{};
  };
  std::vector<Writer> writers;
  // Destination lists by target and address (a color component addresses its color); the addresses
  // view GraphEvaluationCache::destinations' keys.
  std::unordered_map<Uuid, std::vector<std::pair<std::string_view, const std::vector<std::size_t>*>>> destinations;
  // Write nodes (program indices) by target: their program entries hold this pass's catalog lookup
  // of their connected ports.
  std::unordered_map<Uuid, std::vector<std::uint32_t>> write_targets;
  // A copy of the last pass's authored document (pass `authored_pass`), held only when that pass
  // recorded a shared expansion source; otherwise, and when a call finds no graphs, it is empty.
  // Holding its copy-on-write stores keeps every record the authored document had then alive and
  // unmodified (any writer detaches first), so a retained expansion whose `source` tag is still at
  // the same address in a document sharing that storage matches it without a comparison.
  std::optional<Document> authored;
  std::uint64_t authored_pass{};
  // Per write context with a target: its connected ports whose property is unavailable.
  std::vector<std::pair<std::uint32_t, std::size_t>> unavailable_ports;
  bool built{};

  [[nodiscard]] std::span<const Edge> inputs(std::uint32_t context) const noexcept {
    return {edges.data() + edge_offset[context], edges.data() + edge_offset[context + 1]};
  }
  // The dense slot of `socket` on `context`, or kNoSlot when no wire reads it.
  [[nodiscard]] std::uint32_t slot(std::uint32_t context, std::string_view socket) const noexcept {
    for (auto at = slot_offset[context]; at < slot_offset[context + 1]; ++at)
      if (slot_socket[at] == socket) return at;
    return graph_engine::kNoSlot;
  }
  [[nodiscard]] const std::vector<std::size_t>* destination(const Uuid& target, std::string_view address) const noexcept;
  // graph_port_default and graph_port_conversion of `context`'s port, memoized on its edge.
  [[nodiscard]] graph_engine::PortDefault port_default(std::uint32_t context, std::size_t port, PropertyGraphNodeKind kind);
  [[nodiscard]] graph_engine::PortConversion port_conversion(std::uint32_t context, std::size_t port, PropertyGraphNodeKind kind);
};
}  // namespace vecto::core::detail

namespace vecto::core::graph_engine {

// The evaluation family of a node kind (pass_evaluate's dispatch), compiled once per context.
enum class GraphDispatch : std::uint8_t { loop_controls, group_value, property_read, query, operation, constant };
[[nodiscard]] GraphDispatch graph_dispatch(PropertyGraphNodeKind) noexcept;
// The address a destination list is keyed by: a color component publishes on its color.
[[nodiscard]] std::string_view destination_address(std::string_view property) noexcept;
// Builds the pass's slots, contexts and writers (GraphPass::slots/contexts/writers), recompiling
// the retained program, writers, destinations and index when the walk differs from them, and
// reports the compile diagnostics (expansions, instances, unavailable write targets).
void compile_graph_pass(GraphPass&);
// Ends a pass: prunes retained expansions and definitions it did not use and bounds the program.
void finish_graph_program(GraphPass&);
}  // namespace vecto::core::graph_engine
