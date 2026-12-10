#include "skia_appearance_probe.hpp"
#include "output_context.hpp"
#include "skia_render_caches.hpp"
#include "vecto/core/resource_budget.hpp"

namespace vecto::renderer {
core::AppearanceProbeResult sample_appearance_with_effects(const core::EvaluatedScene& scene,
    std::span<const core::Point> positions, const core::ResourceBudget* budget) {
  if (!budget) return sample_appearance_with_effects(scene, positions);
  sk_sp<GrDirectContext> context;
  RenderCaches caches;
  const RenderCacheScope scope(caches);
  auto result = sample_appearance_on_context(scene, positions, nullptr, budget);
  if (result.warning != "upstream appearance could not be sampled at probe quality") return result;
  // A budgeted request must not borrow the uncharged, thread-local probe device.
  context = make_output_context(8U * 1024 * 1024, budget);
  if (!context) return result;
  return sample_appearance_on_context(scene, positions, context.get(), budget);
}
core::AppearanceProbeResult sample_appearance_with_effects(const core::EvaluatedScene& scene,
    std::span<const core::Point> positions) {
  auto result = sample_appearance(scene, positions);
  if (result.warning != "upstream appearance could not be sampled at probe quality") return result;
  // Retain one small offscreen device per evaluation thread. It is only needed
  // for effects whose production renderer explicitly requires Ganesh. Its
  // render caches are destroyed before the context.
  struct ProbeDevice final {
    sk_sp<GrDirectContext> context = make_output_context();
    RenderCaches caches;
  };
  thread_local ProbeDevice device;
  if (!device.context) return result;
  const RenderCacheScope scope(device.caches);
  return sample_appearance_on_context(scene, positions, device.context.get());
}
}
