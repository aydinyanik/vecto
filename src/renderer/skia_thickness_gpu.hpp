#pragma once
// Optional GPU compute backend of the Thickness Fill: the exact medial build and
// per-pixel query on the GPU device of the drawing context. A context owner with
// compute support installs one in its RenderCaches (ThicknessComputeSlot); draws
// without one use the CPU engine.
#include "../evaluation/thickness_query.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::renderer::detail {

class ThicknessCompute {
 public:
  virtual ~ThicknessCompute() = default;
  // A texture-backed kR16G16_float image of (hi, lo * 2048) halves of thickness / scale at
  // the grid's pixel centres, or null to fall back to the CPU.
  [[nodiscard]] virtual sk_sp<SkImage> image(const std::vector<core::thickness::Edge>& edges, double radius_limit,
                                             const core::thickness::Grid& grid, float scale) = 0;
  // Changes when earlier images may be incomplete (a capacity grew): drop them.
  [[nodiscard]] virtual std::uint64_t epoch() const noexcept = 0;
};

struct ThicknessComputeSlot final {
  std::shared_ptr<ThicknessCompute> compute;
};

}  // namespace vecto::renderer::detail
