#pragma once
#include "vecto/core/document_value_types.hpp"
#include "include/core/SkRefCnt.h"
#include <cstddef>
#include <functional>
#include <memory>
#include <vector>
class SkCanvas;
class SkImage;
class SkPath;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; }
namespace vecto::renderer { struct SceneDrawMetrics;
namespace detail {
// The logical objects of one FX Layer or Group scope, drawn one at a time.
// Borrowed for a single synchronous effect draw.
struct EffectScopeSources final {
  std::vector<core::Rect> bounds;                     // Visual bounds per object, in the effect input space.
  std::function<void(SkCanvas&, std::size_t)> draw;   // Draws one object in the effect input space.
  std::shared_ptr<const SkPath> spectral_boundary;  // Exact opaque vector coverage, when available.
};
// Smooth-unions the scope's objects and their colors into `next`. With fewer than
// two objects the stage input passes through unchanged. Returns false on a GPU failure.
[[nodiscard]] bool draw_sdf_blend_effect(SkSurface& next, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input,
    const EffectScopeSources*, SceneDrawMetrics&);
}
}
