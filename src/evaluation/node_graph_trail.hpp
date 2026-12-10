#pragma once
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"
#include "trail_evaluator.hpp"

#include <map>
#include <memory>
#include <string>

namespace vecto::core {
// Graph-owned Trail history, held by a GraphEvaluationCache and released with it; never
// part of the document. A main cache keeps one replay per artboard: a nested history
// cache that re-evaluates the authored document's graphs at each integer frame from the
// timeline's playback start, exactly like the hierarchy's Trail replay evaluator. Inside
// that nested cache (`replaying`) each Trail node advances its strands by node key.
struct GraphTrailState final {
  struct Replay {
    Uuid document;
    std::uint64_t revision{};
    std::optional<double> frame;
    GeometryEvaluationContext context;
    std::unique_ptr<GraphEvaluationCache> history;
    std::string warning;
  };
  bool replaying{};
  std::map<std::string, TrailHistory> generators;
  std::map<std::string, Replay> replays;
};
}  // namespace vecto::core

namespace vecto::core::graph_engine {
// The Trail modifier node: draws the replayed history of its input geometry with the
// native Trail history and strand routines. Output is graph-owner-local centerlines.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_trail(GraphPass&, const Context&,
    const std::vector<GraphValue>& inputs, std::string& error, const GeometryEvaluationContext&);
}  // namespace vecto::core::graph_engine
