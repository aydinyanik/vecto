#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/graph_effects.hpp"
#include <algorithm>
#include <span>
#include <utility>
#include <vector>

namespace vecto::core {
// Only construct over an evaluator-owned sampled Document, never authored
// intent. Restore flags even if evaluation throws; inspector/export data cannot
// retain the preview. Curves has no bounds expansion and alpha is unchanged.
class ScopedEffectCompare final {
 public:
  // any_type also bypasses stages that only feed truncated history captures.
  ScopedEffectCompare(Document& sampled, std::span<const EffectSelection> targets, bool mask_preview = false,
      bool any_type = false) {
    if (mask_preview) return;
    originals_.reserve(targets.size());
    for (const auto& target : targets) {
      auto* entries = sampled.effects.mutable_effect_entries(target.definition);
      // An FX node of an object's graph (graph_effects.hpp).
      if (!entries) entries = mutable_effect_list_of(sampled, target.definition, target.effect);
      if (!entries) continue;
      const auto found = std::ranges::find(*entries, target.effect, &EffectEntry::id);
      if (found == entries->end() || (!any_type && found->type != EffectType::curves &&
          found->type != EffectType::hsv_curves && found->type != EffectType::mask)) continue;
      auto* effect = &*found;
      if (std::ranges::any_of(originals_, [effect](const auto& entry) { return entry.first == effect; })) continue;
      originals_.emplace_back(effect, effect->enabled);
      effect->enabled = false;
    }
  }
  ~ScopedEffectCompare() {
    for (const auto& [effect, enabled] : originals_) effect->enabled = enabled;
  }
  ScopedEffectCompare(const ScopedEffectCompare&) = delete;
  ScopedEffectCompare& operator=(const ScopedEffectCompare&) = delete;
 private:
  std::vector<std::pair<EffectEntry*, bool>> originals_;
};
}  // namespace vecto::core
