#include "video_denoise_pending.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
namespace vecto::core {
namespace {
bool pending_scene(const EvaluatedScene& scene, unsigned depth);

// A captured source still showing a provisional decoder frame.
bool pending_item(const DrawItem& item, unsigned depth) {
  return item.image_pending || (item.filter_input && pending_scene(*item.filter_input, depth + 1));
}

bool pending_scene(const EvaluatedScene& scene, unsigned depth) {
  if (depth > 32) return true;
  const auto pending = [depth](const auto& styles) {
    return std::ranges::any_of(styles, [depth](const auto& style) {
      return std::ranges::any_of(style.effects, [depth](const auto& effect) {
        if (!effect.enabled || effect.baked_bypass) return false;
        if (effect.type == EffectType::video_denoise) return effect.denoise_pending;
        // Temporal Shift samples decoded in the background: exact frames replace them.
        return effect.type == EffectType::temporal_shift &&
            std::ranges::any_of(effect.temporal_samples, [depth](const auto& sample) {
              return sample.source.item && pending_item(*sample.source.item, depth);
            });
      });
    });
  };
  return std::ranges::any_of(scene.items, [&](const auto& item) {
      return pending(item.style_program) || (item.filter_input && pending_scene(*item.filter_input, depth + 1));
    }) ||
      std::ranges::any_of(scene.paint_scopes, [&](const auto& scope) {return pending(scope.filters);});
}
}
bool pending_temporal_sources(const EvaluatedScene& scene) { return pending_scene(scene, 0); }
}
