#pragma once
#include "vecto/core/node_graph.hpp"
#include <memory>

namespace vecto::core {
struct GraphRaycastResult final {
  std::unordered_map<std::string, GraphValue> outputs;
  std::string error;
};
// One disposable query context per graph evaluation. Targets are captured only
// on demand, shared across rays/sockets, and never include graph-write overlays.
struct EvalContext;
class GraphRaycastContext final {
 public:
  // `outer`, when given, is the evaluation this graph runs in; it outlives the context.
  GraphRaycastContext(const Document&, double frame, const EvalContext* outer = nullptr);
  ~GraphRaycastContext();
  [[nodiscard]] GraphRaycastResult cast(const Uuid& target, PropertyGraphNodeKind,
                                      const std::vector<GraphValue>& inputs);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace vecto::core
