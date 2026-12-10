#pragma once

// GAME-013: conformance of pose-driven corrections (docs/plans/game-character-runtime.md
// section 9: "corrections mode against the drift stored in the file"). A corrected mesh's
// render vertices may differ from the reference by the drift its CORR record states
// (drift_max) plus the position tolerance; beyond that each value is a failure. A mesh that
// also has Live Mesh data (export mode both) is compared exactly in the default pose and,
// posed again with corrections, against its drift.

#include "vecto_runtime/instance.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime::tools::corrections_reference {

// When `instance` drew mesh `mesh` with corrections, compares its vertices with `expected`
// (x0, y0, ...) against the stated drift and returns true; otherwise returns false and
// compares nothing.
bool compare_mesh(const Character& character, const Instance& instance, std::uint32_t mesh,
                  std::span<const Vertex> vertices, const std::vector<double>& expected, const std::string& pose,
                  std::string_view slot, ConformResult& result);

// Export mode both: poses `instance` again with corrections and compares the meshes it then
// corrects but did not before. `instance` is left in its own mode.
void compare_both(const Character& character, Instance& instance, const std::vector<std::uint32_t>& mesh_slots,
                  const std::vector<std::optional<std::vector<double>>>& expected, const std::string& pose,
                  ConformResult& result);

}  // namespace vecto_runtime::tools::corrections_reference
