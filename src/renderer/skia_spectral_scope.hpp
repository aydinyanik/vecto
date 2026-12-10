#pragma once

#include <cstddef>
#include <memory>

class SkPath;
namespace vecto::core { struct EvaluatedScene; }
namespace vecto::renderer {
// An exact world-space coverage boundary for an unfiltered, opaque vector scope.
// Null means the scope needs its actual composited raster coverage instead.
[[nodiscard]] std::shared_ptr<const SkPath> spectral_scope_boundary(
    const core::EvaluatedScene&, std::size_t scope_index);
}
