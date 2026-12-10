#pragma once

// GAME-012: the optional "order" member of a conformance reference pose (see
// vecto_runtime_tools/conformance.hpp): per mesh slot, the order in which the exporter
// stacks the mesh's triangles in that pose, and its exact comparison with the runtime's
// index output.

#include "json_value.hpp"
#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <cstdint>
#include <string>

namespace vecto_runtime::tools::order_reference {

// A missing member (null pointer) reads as no rows.
bool read_order(const json::Value* value, ReferencePose& pose, std::string& error);

// The pose's "order" member with its leading separator, or nothing when it has no rows.
std::string order_text(const ReferencePose& pose);

// Why the pose's rows do not fit the reference (one per mesh slot), or empty.
std::string shape_problem(const Reference& reference, const ReferencePose& pose);

// Compares the triangles of `drawn` (mesh slot row `row`, its vertices from `first`) with the
// row's order, triangle by triangle and exactly, on every tolerance: a triangle order has no
// tolerance. A null row compares nothing.
void compare(const Character& character, const ReferencePose& expected, std::size_t row, const Pose& pose,
             const DrawItem& drawn, std::uint32_t first, const std::string& pose_name, ConformResult& result);

}  // namespace vecto_runtime::tools::order_reference
