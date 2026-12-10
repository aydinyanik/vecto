#pragma once
// Random Value node (docs/features/node-graphs.md "Curves, selections and sampling").
#include "vecto/core/graph_elements.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// A repeatable number in [0, 1) for one (seed, id, stream) triple. It is a fixed integer
// hash, so every platform, thread and frame returns the same number for the same inputs.
// `stream` separates the node's outputs so they do not repeat each other.
[[nodiscard]] double graph_random_unit(std::int64_t seed, std::int64_t id, std::uint64_t stream) noexcept;

// `args` are the node's Minimum, Maximum, Probability, ID and Seed inputs. Returns a plain
// value when every input is plain, and a per-element expression when any input is one.
[[nodiscard]] std::optional<GraphValue> evaluate_graph_random_value(const std::vector<GraphValue>& args,
    std::string_view socket, std::string& error);
} // namespace vecto::core
