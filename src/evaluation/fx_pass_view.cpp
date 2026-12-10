#include "vecto/core/fx_pass_view.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

void bind_stage_input_domain(EvaluatedEffect& effect, Rect source, Rect reference) noexcept {
  switch (effect.type) {
    case EffectType::projected_shadow: case EffectType::light_rays: case EffectType::streaks:
      effect.projected_source_bounds = source; break;
    case EffectType::st_map: effect.st_map_source_bounds = source; break;
    case EffectType::slope_blur:
    case EffectType::texture_blend:
      effect.texture_source_bounds = source;
      break;
    case EffectType::channel_shuffle: effect.channel_shuffle_source_bounds = source; break;
    case EffectType::invert_colors: effect.invert_colors_source_bounds = source; break;
    case EffectType::fragment_shift: effect.fragment_shift_source_bounds = source; break;
    case EffectType::databend: effect.databend_source_bounds = source; break;
    case EffectType::pixel_sort: effect.pixel_sort_source_bounds = source; break;
    case EffectType::transform: effect.transform_source_bounds = source; break;
    case EffectType::corner_pin: effect.corner_pin_source_bounds = source; break;
    case EffectType::swirl: effect.swirl_source_bounds = source; break;
    case EffectType::lens_distortion:
      effect.lens_source_bounds = source; effect.lens_reference_bounds = reference; break;
    default: break;
  }
}

void bind_stage_output_domain(EvaluatedEffect& effect, Rect output) noexcept {
  if (effect.type == EffectType::transform) effect.transform_output_bounds = output;
  if (effect.type == EffectType::lens_distortion) effect.lens_output_bounds = output;
}

bool reads_stage_domains(EffectType type) noexcept {
  switch (type) {
    case EffectType::projected_shadow: case EffectType::light_rays: case EffectType::streaks:
    case EffectType::slope_blur: case EffectType::texture_blend:
    case EffectType::st_map:
    case EffectType::channel_shuffle: case EffectType::fragment_shift: case EffectType::databend:
    case EffectType::ocio_color_space: case EffectType::ocio_file: case EffectType::ocio_look:
    case EffectType::ocio_display: case EffectType::ocio_cdl:
    case EffectType::invert_colors:
    case EffectType::pixel_sort: case EffectType::transform: case EffectType::corner_pin:
    case EffectType::swirl: case EffectType::lens_distortion: case EffectType::coordinate_space: return true;
    default: return false;
  }
}

const EvaluatedEffect::PassSlot* find_pass_slot(const EvaluatedEffect& effect, std::uint64_t path) noexcept {
  if (effect.pass_slots.empty()) return nullptr;
  const auto& slots = *effect.pass_slots.entries;
  const auto found = std::ranges::find(slots, path, &EvaluatedEffect::PassSlot::path);
  return found == slots.end() ? nullptr : &*found;
}

EvaluatedEffect::PassSlot& pass_slot(EvaluatedEffect& effect, std::uint64_t path) {
  auto& shared = effect.pass_slots.entries;
  // Copy on write: evaluated scenes may share the slots of an earlier copy.
  if (!shared) shared = std::make_shared<std::vector<EvaluatedEffect::PassSlot>>();
  else if (shared.use_count() > 1) shared = std::make_shared<std::vector<EvaluatedEffect::PassSlot>>(*shared);
  const auto found = std::ranges::find(*shared, path, &EvaluatedEffect::PassSlot::path);
  if (found != shared->end()) return *found;
  auto& slot = shared->emplace_back();
  slot.path = path;
  return slot;
}

const EvaluatedEffect& pass_view(const EvaluatedEffect& effect, std::uint64_t path, EvaluatedEffect& scratch) {
  const auto* slot = path ? find_pass_slot(effect, path) : nullptr;
  if (!slot) return effect;
  scratch = effect;
  if (reads_stage_domains(effect.type)) {
    bind_stage_input_domain(scratch, slot->source, slot->reference);
    bind_stage_output_domain(scratch, slot->output);
    if (effect.type == EffectType::coordinate_space) scratch.coordinate_mesh = slot->coordinate_mesh;
  }
  if (slot->has_parameter_maps) scratch.parameter_maps = slot->parameter_maps;
  if (slot->settings) {
    // The pass's settings; evaluation state (enabled, bound palettes) stays the shared FX's.
    copy_effect_settings(scratch, *slot->settings);
    scratch.enabled = effect.enabled;
    scratch.palette = effect.palette;
  }
  return scratch;
}
bool fx_group_pass_dependent(const std::vector<EvaluatedEffect>& effects, const Uuid& group) noexcept {
  return std::ranges::any_of(effects, [&](const EvaluatedEffect& effect) {
    if (effect.pass_slots.empty() || std::ranges::none_of(*effect.pass_slots.entries, &EvaluatedEffect::PassSlot::has_parameter_maps))
      return false;
    std::size_t depth{};
    for (const auto* parent = fx_parent_of(effects, effect); parent && depth < effects.size(); parent = fx_parent_of(effects, *parent), ++depth)
      if (parent->effect == group) return true;
    return false;
  });
}

std::vector<FxOccurrence> fx_occurrences(const std::vector<EvaluatedEffect>& effects, const Uuid& effect) {
  std::vector<FxOccurrence> result;
  const auto scope = [&](auto&& self, const std::optional<Uuid>& parent, const FxPass& pass, std::size_t depth) -> void {
    if (depth > effects.size() || result.size() > kMaximumFxRepeatStages) return;
    for (const auto* child : fx_scope_children(effects, parent, pass)) {
      if (child->effect == effect && child->type != EffectType::group) result.push_back({pass.path, pass.index, pass.count});
      // FX Graph members run where the graph's schedule runs them: once per pass inside a
      // Repeat zone (docs/features/fx-graph.md, section 17).
      if (child->type == EffectType::fx_graph && child->fx_graph)
        for (const auto& step : child->fx_graph->steps)
          if (step.member == effect && !step.collect)
            result.push_back(step.path ? FxOccurrence{step.path, step.pass, step.passes}
                                       : FxOccurrence{pass.path, pass.index, pass.count});
      if (child->type != EffectType::group) continue;
      const auto passes = fx_repeat_passes(*child);
      if (passes <= 1) { self(self, child->effect, pass, depth + 1); continue; }
      for (std::uint32_t index = 0; index < passes; ++index)
        self(self, child->effect, enter_fx_pass(pass, index, passes), depth + 1);
    }
  };
  scope(scope, std::nullopt, FxPass{}, 0);
  return result;
}

namespace {
// Stage executions of a scope, stopping early once `cap` is exceeded.
std::uint64_t fx_stage_count(const std::vector<EvaluatedEffect>& effects, const std::optional<Uuid>& parent,
                             const FxPass& pass, std::uint64_t cap, std::size_t depth = 0) {
  std::uint64_t total{};
  for (const auto* effect : fx_scope_children(effects, parent, pass)) {
    if (total > cap) break;
    if (effect->type == EffectType::mask) continue;
    if (effect->type != EffectType::group) { total += effect->enabled ? 1 : 0; continue; }
    if (!effect->enabled || effect->group_opacity <= 0.0 || depth > effects.size()) continue;
    const auto passes = fx_repeat_passes(*effect);
    for (std::uint32_t index = 0; index < passes && total <= cap; ++index)
      total += fx_stage_count(effects, effect->effect, passes > 1 ? enter_fx_pass(pass, index, passes) : pass,
                              cap - std::min(cap, total), depth + 1);
  }
  return total;
}
} // namespace

std::optional<std::string> prepare_fx_repeat_passes(std::vector<EvaluatedEffect>& effects) {
  if (std::ranges::none_of(effects, [](const auto& effect) { return fx_group_repeats(effect); })) return std::nullopt;
  for (auto& effect : effects)
    if (effect.enabled && fx_bypassed_by_repeat(effects, effect)) effect.enabled = false;
  // Counting stops far above the budget, so even deep nesting counts quickly.
  constexpr std::uint64_t kCountCap = std::uint64_t{kMaximumFxRepeatStages} * 4096;
  auto total = fx_stage_count(effects, std::nullopt, {}, kCountCap);
  if (total <= kMaximumFxRepeatStages) return std::nullopt;
  // Nested loops multiply: scale every loop by the depth-th root of the overshoot,
  // repeating until the stack fits (an unrepeated stack is bounded by its entries).
  std::size_t depth = 1;
  for (const auto& effect : effects) {
    if (!fx_group_repeats(effect)) continue;
    std::size_t level = 1;
    for (const auto* parent = fx_parent_of(effects, effect); parent && level <= effects.size(); parent = fx_parent_of(effects, *parent))
      if (fx_group_repeats(*parent)) ++level;
    depth = std::max(depth, level);
  }
  for (int attempt = 0; attempt < 32 && total > kMaximumFxRepeatStages; ++attempt) {
    const double scale = std::min(0.99, std::pow(double(kMaximumFxRepeatStages) / double(total), 1.0 / double(depth)));
    for (auto& effect : effects)
      if (fx_group_repeats(effect))
        effect.repeat.iterations = std::max<std::uint32_t>(1, std::uint32_t(std::floor(effect.repeat.iterations * scale)));
    total = fx_stage_count(effects, std::nullopt, {}, kCountCap);
  }
  return "FX Repeat reduced its passes: one Style stack runs at most " +
      std::to_string(kMaximumFxRepeatStages) + " FX stages";
}
} // namespace vecto::core
