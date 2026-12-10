#pragma once
// Velocity node (docs/features/node-graphs.md "Curves, selections and sampling"): how fast
// each owner-local position travels with the graph owner's keyed motion.
#include "vecto/core/graph_elements.hpp"
#include "vecto/core/object_motion.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;

// Number of motion arguments the pass appends after the node's own inputs.
inline constexpr std::size_t kGraphVelocityMotionArguments = 4;

// Appends the motion as plain graph values, so the pass's operation cache compares it like any
// other input: the velocity at the owner-local origin, its change per unit of local X and of
// local Y (all in owner-local axes, units per second), and whether the motion is usable.
void append_graph_velocity_motion(const ObjectMotion& motion, std::vector<GraphValue>& args);

// Reads `owner`'s keyed and parented motion at `frame` and appends it. Returns false with
// `error` set when the motion is unavailable (no world transform, physics or constraints).
[[nodiscard]] bool append_graph_velocity_motion(const Document& authored, const Uuid& owner, double frame,
    std::vector<GraphValue>& args, std::string& error);

// `args` holds the node's Position input followed by the appended motion arguments.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_velocity(const std::vector<GraphValue>& args,
    std::string_view socket, std::string& error);
} // namespace vecto::core
