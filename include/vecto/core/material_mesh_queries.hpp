#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
// Query the same piecewise-linear map used by the renderer. Inverse lookup
// rejects folded or uncovered meshes rather than choosing an arbitrary branch.
[[nodiscard]] std::optional<Point> material_mesh_point(
    const MaterialParameterMesh&, Point, bool inverse = false) noexcept;
}
