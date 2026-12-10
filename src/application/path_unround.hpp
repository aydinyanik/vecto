#pragma once

#include "vecto/core/document_value_types.hpp"

#include <span>
#include <utility>

namespace vecto::core {
struct PathIntent;

// Collapse selected adjacent arc endpoints at their tangent intersection in path-local space.
// Preserve adjoining control points in place; only the arc and its second anchor are removed.
// Restoring a live radius requires a circular arc and keeps its inferred radius as authored intent.
[[nodiscard]] bool unround_path_corners(PathIntent& path,
    std::span<const std::pair<Uuid, Uuid>> selected_nodes, bool restore_live_radius);

}  // namespace vecto::core
