#pragma once
// Compositing Precision in the renderer (vecto/core/compositing_precision.hpp): the
// target format of canvas/output surfaces and the per-item working-surface scope.

#include "skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkImageInfo.h"
#include "include/gpu/ganesh/GrRecordingContext.h"

#include <optional>
#include <unordered_map>

namespace vecto::renderer {

// Raster canvases always can; Ganesh only with the patched RGBA_F32 formats
// (Linux Vulkan; tools/patches/skia), which also require blendable attachments.
[[nodiscard]] inline bool supports_full_precision(GrRecordingContext* context) {
  return !context || context->colorTypeSupportedAsSurface(kRGBA_F32_SkColorType);
}
// Scene targets (canvas working surface, output frames): the document's precision
// where supported; F16 otherwise and for scenes without one.
[[nodiscard]] inline SkColorType target_color_type(const core::EvaluatedScene& scene,
                                                   GrRecordingContext* context) {
  return scene.compositing_precision == core::CompositingPrecision::full &&
      supports_full_precision(context) ? kRGBA_F32_SkColorType : kRGBA_F16_SkColorType;
}

namespace detail {
struct PrecisionState final {
  core::CompositingPrecision document{core::CompositingPrecision::half};
  const std::unordered_map<core::Uuid, core::CompositingPrecision>* objects{};
  bool supported{};
};
// Installed by ScenePrecisionScope; nested filter/mask scenes keep the outer one.
inline thread_local PrecisionState precision_state;
}  // namespace detail

// Installs a top-level scene's document precision and object overrides.
class ScenePrecisionScope final {
 public:
  ScenePrecisionScope(const core::EvaluatedScene& scene, GrRecordingContext* context)
      : previous_(detail::precision_state) {
    detail::precision_state = {scene.compositing_precision.value_or(core::CompositingPrecision::half),
                               scene.object_precision.get(), supports_full_precision(context)};
    surfaces_.emplace(detail::precision_state.supported &&
                      detail::precision_state.document == core::CompositingPrecision::full);
  }
  ~ScenePrecisionScope() { surfaces_.reset(); detail::precision_state = previous_; }
  ScenePrecisionScope(const ScenePrecisionScope&) = delete;
  ScenePrecisionScope& operator=(const ScenePrecisionScope&) = delete;
 private:
  detail::PrecisionState previous_;
  std::optional<FullPrecisionScope> surfaces_;
};

// One item's offscreen work at its effective precision (its branch override, or the document's).
class ItemPrecisionScope final {
 public:
  explicit ItemPrecisionScope(const core::DrawItem& item) {
    const auto& state = detail::precision_state;
    if (!state.objects) return;  // every item uses the document's, already installed
    const auto found = state.objects->find(item.owner);
    const auto precision = found != state.objects->end() ? found->second : state.document;
    surfaces_.emplace(state.supported && precision == core::CompositingPrecision::full);
  }
  ItemPrecisionScope(const ItemPrecisionScope&) = delete;
  ItemPrecisionScope& operator=(const ItemPrecisionScope&) = delete;
 private:
  std::optional<FullPrecisionScope> surfaces_;
};

}  // namespace vecto::renderer
