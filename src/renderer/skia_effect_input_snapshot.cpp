#include "skia_effect_input_snapshot.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <memory>

namespace vecto::renderer {
namespace {
thread_local const std::vector<core::EffectSelection>* sampled_effects{};
struct SamplingScope {
  const std::vector<core::EffectSelection>* previous{sampled_effects};
  explicit SamplingScope(const std::vector<core::EffectSelection>& effects) { sampled_effects = &effects; }
  ~SamplingScope() { sampled_effects = previous; }
};
bool prepare(std::vector<core::EvaluatedStyleProgram>& styles) {
  for (std::size_t i = 0; i < styles.size(); ++i) {
    auto& style = styles[i];
    for (auto& effect : style.effects) if (detail::sampling_effect_input(style.definition, effect.effect)) {
      // Enter even a bypassed group to inspect its input. Ancestor output blending
      // is skipped by the renderer once it reaches the requested stage.
      effect.enabled = true; effect.opacity = 1;
      auto parent = effect.group;
      while (parent) {
        const auto group = std::ranges::find(style.effects, *parent, &core::EvaluatedEffect::effect);
        if (group == style.effects.end()) break;
        group->enabled = true; group->opacity = group->group_opacity = 1; parent = group->group;
      }
      styles.resize(i + 1);
      return true;
    }
  }
  return false;
}
bool prepare(core::EvaluatedScene& scene) {
  std::vector<std::size_t> affected;
  auto& items = scene.items.edit();
  for (std::size_t i = 0; i < items.size(); ++i) {
    auto& item = items[i];
    bool found = prepare(item.style_program.edit());
    if (item.filter_input) {
      auto input = std::make_shared<core::EvaluatedScene>(*item.filter_input);
      if (prepare(*input)) {
        item.filter_input = std::move(input);
        // A composition or combined input's own filters run after its nested
        // artwork. Keep the same pre-effect boundary through that outer stack.
        if (!found) item.style_program.edit().clear();
        found = true;
      }
    }
    if (found) affected.push_back(i);
  }
  std::vector<std::size_t> affected_scopes;
  for (std::size_t i = 0; i < scene.paint_scopes.size(); ++i)
    if (prepare(scene.paint_scopes[i].filters)) affected_scopes.push_back(i);
  const bool found = !affected.empty() || !affected_scopes.empty();
  for (std::size_t i = 0; i < scene.paint_scopes.size(); ++i) {
    if (std::ranges::find(affected_scopes, i) != affected_scopes.end()) continue;
    auto& scope = scene.paint_scopes[i];
    const bool ancestor = std::ranges::any_of(affected_scopes, [&](auto child) {
      const auto& nested = scene.paint_scopes[child];
      return i < child && scope.begin <= nested.begin && scope.end >= nested.end;
    });
    if (ancestor || std::ranges::any_of(affected, [&](auto item) { return item >= scope.begin && item < scope.end; }))
      scope.filters.clear(); // Ancestor filters process the selected stage's output.
  }
  return found;
}
}
namespace detail {
bool effect_input_sampling() noexcept { return sampled_effects != nullptr; }
bool sampling_effect_input(const core::Uuid& definition, const core::Uuid& effect) noexcept {
  return sampled_effects && std::ranges::find(*sampled_effects, core::EffectSelection{definition,effect}) != sampled_effects->end();
}
}
sk_sp<SkImage> effect_input_snapshot(SkSurface& prototype, const sk_sp<SkImage>& visible,
    const core::EvaluatedScene& source, const std::vector<core::EffectSelection>& effects,
    core::CanvasCamera camera, double logical_width, double logical_height, double device_scale,
    const CanvasOverlay* overlay, const core::CanvasProjection* projection) {
  if (effects.empty()) return visible;
  const SamplingScope sampling(effects);
  auto scene = source;
  if (!prepare(scene)) return visible;
  const int width = visible ? visible->width() : prototype.width();
  const int height = visible ? visible->height() : prototype.height();
  auto surface = prototype.makeSurface(working_surface_info(width,height));
  if (!surface) return {};
  SceneDrawOverrides overrides; overrides.full_redraw = true; overrides.same_frame = true;
  const auto metrics = draw_evaluated_scene(*surface->getCanvas(),scene,width,height,camera,
      logical_width,logical_height,device_scale,nullptr,nullptr,overlay,true,projection,&overrides);
  return metrics.effect_surface_failures ? nullptr : surface->makeImageSnapshot();
}
}
