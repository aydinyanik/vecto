#pragma once
#include "skia_render_caches.hpp"
#include "vecto/core/resource_budget.hpp"
#include "include/core/SkRefCnt.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <mutex>
#include <optional>

namespace vecto::renderer {
// A private GPU context for off-thread jobs: processed images and Refine Matte
// segmentation inputs. Hold `mutex` while using `context` or `caches`.
struct OffscreenGpu final {
  explicit OffscreenGpu(const core::ResourceBudget* budget = nullptr)
      : memory(budget ? std::optional(*budget) : std::nullopt) {}
  std::optional<core::ResourceBudget> memory;
  std::mutex mutex;
  sk_sp<GrDirectContext> context;
  RenderCaches caches;
};
} // namespace vecto::renderer
