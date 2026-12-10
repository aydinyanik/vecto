#pragma once
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
[[nodiscard]] std::shared_ptr<const CanonicalPath> resolve_fit_curve_boundary(
    const Document& document,const Uuid& source,AffineTransform world_to_modifier,
    const GeometryReferenceResolver& resolve);
}
