#pragma once
#include "vecto/core/appearance_probe.hpp"
#include <functional>
#include <memory>

namespace vecto::renderer {
struct OffscreenGpu;
// Refine Matte Scribbles: renders the owner's input and its hints at most 1024 px
// on the private context, reads them back and segments them on the CPU
// (application::segment_matte). Without a completion callback, requests wait for
// their exact mask (output); desktop callers receive the effect's previous mask
// as pending and an owner invalidation once the new one is ready.
[[nodiscard]] std::function<core::RefineMatteSegmentationResult(const core::RefineMatteSegmentationRequest&)>
make_refine_matte_segmentation(std::shared_ptr<OffscreenGpu>, std::function<void(const core::Uuid&)> ready);
} // namespace vecto::renderer
