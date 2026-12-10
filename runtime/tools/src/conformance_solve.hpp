#pragma once

// GAME-011: the optional "solve" member of a conformance reference pose (see
// vecto_runtime_tools/conformance.hpp): the exporter's bone maps and solved solve-mesh
// vertices per Live Mesh binding, and their bit-for-bit comparison with runtime/solver.

#include "json_value.hpp"
#include "vecto_runtime/live_mesh.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <string>

namespace vecto_runtime::tools::solve_reference {

// A missing member (null pointer) reads as no entry.
bool read_solve(const json::Value* value, ReferencePose& pose, std::string& error);

// The pose's "solve" member with its leading separator, or nothing when it has no entry.
std::string solve_text(const ReferencePose& pose);

// Why the pose's entries do not fit the character (one per SOLV binding, one map per bone,
// one vertex row of the right length per solve mesh), or empty when they fit or are absent.
std::string shape_problem(const Character& character, const ReferencePose& pose);

// Solves each entry's maps with `solver` and compares every solve-mesh coordinate with the
// reference: on the same machine any differing bit is a failure, across platforms the
// position limit applies. `pose_name` names the pose in the first failure.
void compare(const Character& character, const ReferencePose& pose, const std::string& pose_name,
             LiveMeshSolver& solver, Tolerance tolerance, ConformResult& result);

}  // namespace vecto_runtime::tools::solve_reference
