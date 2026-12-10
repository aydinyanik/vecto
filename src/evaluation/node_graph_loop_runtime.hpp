#pragma once
// Private to the shared node-graph engine: Loop Begin/End zones, Geometry Property and Set Point
// Position, loop Viewers and inspections. Iteration-local memo tables are discarded each iteration;
// retained operation caches keep only their last typed input tuple, never an iteration history.
#include "node_graph_context.hpp"
#include "vecto/core/node_graph_loops.hpp"

#include <cstddef>
#include <deque>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::core::graph_engine {
struct GraphPass;

struct GraphLoopRuntime final {
  struct Frame final {
    std::uint32_t begin{};  // context of the zone's Loop Begin
    GraphGeometryPtr original, previous;
    std::size_t index{};
    const std::vector<GraphLoopPoint>* points{};
    bool preview{};
  };
  std::deque<Frame> frames;
  std::size_t work{};
  std::unordered_map<std::uint32_t, std::optional<GraphValue>> previews;  // by Viewer context
  // Last-iteration inspections by context and socket.
  std::unordered_map<std::uint32_t, std::vector<std::pair<std::string, std::optional<GraphValue>>>> inspections;
  GraphGeometryPtr property_geometry;
  std::vector<GraphLoopPoint> property_points;
};

// Charges one evaluation to the shared loop budget inside a loop iteration; true when the budget is
// exhausted or the pass is cancelled (the evaluation is then abandoned).
[[nodiscard]] bool loop_exhausted(GraphPass&);
[[nodiscard]] bool in_loop(const GraphPass&) noexcept;
[[nodiscard]] std::optional<GraphValue> loop_begin_value(GraphPass&, const Context&, std::string_view socket);
[[nodiscard]] std::optional<GraphValue> loop_operation(GraphPass&, const Context&, std::string_view socket);
[[nodiscard]] std::optional<GraphValue> loop_viewer(GraphPass&, const Context&);
// Evaluates `socket` of `ctx` for an inspection request (its last loop iteration inside a zone) and
// records it in the pass's order once.
void inspect_value(GraphPass&, const Context&, std::string_view socket);
[[nodiscard]] bool loop_previewed(const GraphPass&, const Context& viewer);
}  // namespace vecto::core::graph_engine
