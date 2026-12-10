#pragma once
#include "automata_population.hpp"
#include "node_graph_context.hpp"
#include "node_graph_pass.hpp"

#include <map>
#include <memory>
#include <string>

namespace vecto::core {
// Graph-owned Automata populations, held by a GraphEvaluationCache and released with it;
// never part of the document. A main cache keeps one replay per artboard: a nested history
// cache that re-evaluates the authored document's graphs at every fixed 120 Hz clock tick
// from zero, exactly like the hierarchy Automata generator's history. Inside that nested
// cache (`replaying`) each Automata node advances its population by node key at `time`.
struct GraphAutomataState final {
  struct Replay {
    Uuid document;
    std::uint64_t revision{};
    std::optional<std::uint64_t> clock;
    GeometryEvaluationContext context;
    std::unique_ptr<GraphEvaluationCache> history;
  };
  bool replaying{};
  double time{};
  std::map<std::string, AutomataPopulation> populations;
  std::map<std::string, std::string> warnings;
  std::map<std::string, Replay> replays;
};
}  // namespace vecto::core

namespace vecto::core::graph_engine {
// The Automata node: a Cloner whose Effector List can read the population through Automata
// Data Fields. Without an Effector List it clones like the graph Cloner.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_automata(GraphPass&, const Context&,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds);
}  // namespace vecto::core::graph_engine
