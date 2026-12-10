#pragma once
// A 3-D placement as transform channels, for commands that place an object exactly where a matrix
// says (Dense Point Cloud, Point Cloud > Mesh).
#include "vecto/core/spatial.hpp"

#include <optional>

namespace vecto::core {

// The transform (position, rotation and uniform scale about pivot 0, 3-D enabled) whose spatial
// matrix is `local`. None when `local` is no such similarity: a sheared, mirrored or unevenly
// scaled placement has no exact channels.
[[nodiscard]] std::optional<TransformIntent> spatial_similarity_transform(const SpatialMatrix& local);

// Whether two placements are the same within rounding.
[[nodiscard]] bool same_spatial_matrix(const SpatialMatrix& a, const SpatialMatrix& b) noexcept;

}  // namespace vecto::core
