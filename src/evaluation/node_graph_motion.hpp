#pragma once
// Object Properties Read › Motion (docs/features/object-field.md "Node graph Motion reads").
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_motion.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {
class Document;

// `target`'s keyed and parented motion at `frame`, or the stationary record when `frame` is
// nullopt. Physics- and constraint-driven objects move only after graphs run, so their
// motion is unavailable with `error` set.
[[nodiscard]] std::optional<ObjectMotion> graph_object_motion(const Document& authored, const Uuid& target,
                                                              std::optional<double> frame, std::string& error);

// The Motion socket's value for `target`: keyed and parented motion at `frame`, or the
// stationary record when `frame` is nullopt (Authored). Physics- and constraint-driven
// objects move only after graphs run, so their motion is unavailable with `error` set.
[[nodiscard]] std::optional<GraphValue> graph_motion_value(const Document& authored, const Uuid& target,
                                                           std::string_view socket, std::optional<double> frame,
                                                           std::string& error);
}  // namespace vecto::core
