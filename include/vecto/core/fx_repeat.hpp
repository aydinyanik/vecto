#pragma once

#include "vecto/core/appearance.hpp"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <optional>
#include <vector>

// FX Group Repeat (docs/features/fx-groups-and-masking-plan.md, "FX Group Repeat"):
// a repeating group runs its direct children once per pass. Steps among a scope's
// children take turns: with N Steps, Step k runs passes k, k + N, ... of the nearest
// repeating group. These helpers are shared by every walker of an FX tree (bounds,
// coordinate spaces, Fields, renderer) so that all of them see the same passes.
namespace vecto::core {

// Stage executions of one Style stack across every pass, nested loops included.
inline constexpr std::uint32_t kMaximumFxRepeatStages = 1024;

// The nearest repeating group's pass. `path` identifies the pass of every enclosing
// repeating group (zero outside any loop) and keys per-pass evaluated data.
struct FxPass final {
  std::uint32_t index{};  // zero-based
  std::uint32_t count{1};
  std::uint64_t path{};
  friend bool operator==(const FxPass&, const FxPass&) = default;
};
[[nodiscard]] constexpr FxPass enter_fx_pass(const FxPass& outer, std::uint32_t index, std::uint32_t count) noexcept {
  return {index, count, outer.path * (kMaximumRepeatIterations + 1) + index + 1};
}

template <class Effect> [[nodiscard]] const Uuid& fx_identity(const Effect& effect) noexcept {
  if constexpr (requires { effect.effect; }) return effect.effect; else return effect.id;
}
template <class Effect> [[nodiscard]] bool fx_group_repeats(const Effect& effect) noexcept {
  return effect.type == EffectType::group && effect.enabled && effect.repeat.iterations > 1;
}
template <class Effect> [[nodiscard]] std::uint32_t fx_repeat_passes(const Effect& effect) noexcept {
  return fx_group_repeats(effect) ? std::min(effect.repeat.iterations, kMaximumRepeatIterations) : 1U;
}
// FX that keep history across frames or sample other frames cannot run once per pass:
// a loop would feed one history several inputs per frame. Inside a repeating group they
// are bypassed (and struck through in the FX lists).
template <class Effect> [[nodiscard]] bool fx_keeps_frame_history(const Effect& effect) noexcept {
  switch (effect.type) {
    case EffectType::echo: case EffectType::motion_blur: case EffectType::temporal_shift:
    case EffectType::datamosh: case EffectType::organic_flow: case EffectType::ink_bleed:
    case EffectType::reaction_diffusion: case EffectType::lenia: return true;
    case EffectType::auto_gain: return effect.auto_gain.use_reference_frame;
    case EffectType::color_simplify: return effect.color_simplify.temporal_stability > 0.0;
    case EffectType::edge_smoothing: return effect.edge_smoothing.temporal_stability > 0.0;
    case EffectType::ink_lines: return effect.ink_lines.temporal_stability > 0.0;
    case EffectType::deflicker: return true;
    case EffectType::nan_cleanup: return effect.nan_cleanup.method == NanCleanupMethod::frames;
    default: return false;
  }
}
template <class Effects, class Effect>
[[nodiscard]] const auto* fx_parent_of(const Effects& effects, const Effect& effect) noexcept {
  const auto found = effect.group ? std::ranges::find_if(effects, [&](const auto& candidate) {
    return fx_identity(candidate) == *effect.group;
  }) : effects.end();
  return found == effects.end() ? nullptr : &*found;
}
// Whether an enclosing group repeats (more than one pass).
template <class Effects, class Effect> [[nodiscard]] bool fx_inside_repeat(const Effects& effects, const Effect& effect) noexcept {
  std::size_t depth{};
  for (const auto* parent = fx_parent_of(effects, effect); parent && depth < effects.size(); parent = fx_parent_of(effects, *parent), ++depth)
    if (fx_group_repeats(*parent)) return true;
  return false;
}
template <class Effects, class Effect> [[nodiscard]] bool fx_bypassed_by_repeat(const Effects& effects, const Effect& effect) noexcept {
  return fx_keeps_frame_history(effect) && fx_inside_repeat(effects, effect);
}

// A scope's children for one pass, in stack order. A Step expands inline at its
// position on its turn; a disabled Step keeps its turn but contributes nothing.
template <class Effects> [[nodiscard]] auto fx_scope_children(Effects& effects, const std::optional<Uuid>& parent, const FxPass& pass) {
  using Pointer = decltype(&*std::ranges::begin(effects));
  std::vector<Pointer> result;
  std::uint32_t steps{};
  for (auto& effect : effects) if (effect.group == parent && effect.type == EffectType::step) ++steps;
  std::uint32_t turn{};
  for (auto& effect : effects) {
    if (effect.group != parent) continue;
    if (effect.type != EffectType::step) { result.push_back(&effect); continue; }
    if (turn++ != pass.index % steps || !effect.enabled) continue;
    for (auto& child : effects)
      if (child.group == fx_identity(effect) && child.type != EffectType::step) result.push_back(&child);
  }
  return result;
}
// Steps of one scope repeat their pattern after the least common multiple of the
// Step counts of every scope counting this group's passes.
template <class Effects> [[nodiscard]] std::uint32_t fx_step_period(const Effects& effects, const Uuid& group) noexcept {
  std::uint32_t period = 1;
  const auto visit = [&](auto&& self, const Uuid& scope, std::size_t depth) -> void {
    std::uint32_t steps{};
    for (const auto& effect : effects) {
      if (effect.group != scope) continue;
      if (effect.type == EffectType::step) ++steps;
      // Nested repeating groups count their own passes.
      if (depth < effects.size() && effect_container(effect.type) && !fx_group_repeats(effect))
        self(self, fx_identity(effect), depth + 1);
    }
    if (steps > 1) period = std::min<std::uint32_t>(kMaximumRepeatIterations, std::lcm(period, steps));
  };
  visit(visit, group, 0);
  return period;
}
} // namespace vecto::core
