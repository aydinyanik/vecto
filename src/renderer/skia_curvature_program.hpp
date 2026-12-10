#pragma once

#include "include/effects/SkRuntimeEffect.h"
#include <cstddef>
#include <memory>

namespace vecto::renderer::detail {

// Shared across objects and renderer contexts. Geometry counts use capacity
// buckets; coordinates and every authored parameter remain uniforms/data.
struct CurvaturePrograms final {
  std::size_t edges{}, nodes{};
  bool uniform_geometry{};
  sk_sp<SkRuntimeEffect> shade, endpoints, intervals;
};
[[nodiscard]] std::shared_ptr<const CurvaturePrograms> curvature_programs(std::size_t edges, std::size_t nodes);
inline constexpr int kCurvatureDataWidth = 4096;

}  // namespace vecto::renderer::detail
