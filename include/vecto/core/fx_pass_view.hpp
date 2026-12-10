#pragma once

#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/fx_repeat.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Per-pass views of effects inside repeating FX Groups (fx_repeat.hpp). Every pass
// of a loop sees its own incoming/outgoing stage domains, Coordinate Space mesh and
// Field maps. They are stored as slots on the shared evaluated effect and applied to
// a scratch copy only for the stages that read them, so the loop body is evaluated
// once while each pass still matches a hand-duplicated FX stack exactly.
namespace vecto::core {

// Records the incoming stage domain the effect type reads (Transform, Lens, Swirl, ...).
void bind_stage_input_domain(EvaluatedEffect& effect, Rect source, Rect reference) noexcept;
// Records the outgoing domain the effect type reads (Transform, Lens).
void bind_stage_output_domain(EvaluatedEffect& effect, Rect output) noexcept;
// Whether this effect type reads per-stage domains or meshes that differ per pass.
[[nodiscard]] bool reads_stage_domains(EffectType type) noexcept;

// Copies an authored entry's settings onto an evaluated FX (resolve_style_effects); per-pass
// views apply a pass's own settings with it.
void copy_effect_settings(EvaluatedEffect& evaluated, const EffectEntry& effect);

[[nodiscard]] const EvaluatedEffect::PassSlot* find_pass_slot(const EvaluatedEffect& effect, std::uint64_t path) noexcept;
EvaluatedEffect::PassSlot& pass_slot(EvaluatedEffect& effect, std::uint64_t path);

// The effect as one pass sees it: the shared effect itself outside loops or when it has
// no slot for the pass; otherwise `scratch`, a copy with the slot applied.
// The result borrows from `effect` or `scratch`; both must outlive its use.
[[nodiscard]] const EvaluatedEffect& pass_view(const EvaluatedEffect& effect, std::uint64_t path,
                                               EvaluatedEffect& scratch);

// The input an FX Graph Switch step passes on, with the Index its pass sees.
template <class Effects>
[[nodiscard]] std::size_t fx_graph_switch_port(const Effects& effects, const FxGraphStep& step) {
  const auto* found = fx_graph_step_effect(effects, step);
  if (!found) return 0;
  EvaluatedEffect scratch;
  return fx_graph_chosen_port(step, pass_view(*found, step.path, scratch).switch_index);
}

// Where an effect runs: every pass of its enclosing repeating groups (a single entry
// with path zero outside loops), with the nearest group's pass.
struct FxOccurrence final { std::uint64_t path{}; std::uint32_t index{}, count{1}; };
[[nodiscard]] std::vector<FxOccurrence> fx_occurrences(const std::vector<EvaluatedEffect>& effects, const Uuid& effect);

// Whether passes of the group differ beyond their Step turns: Fields reading the
// Repeat Iteration give some descendant per-pass parameter maps.
[[nodiscard]] bool fx_group_pass_dependent(const std::vector<EvaluatedEffect>& effects, const Uuid& group) noexcept;

// Bypasses FX that keep frame history inside repeating groups and reduces pass counts
// so that one Style stack runs at most kMaximumFxRepeatStages stages. Returns a
// warning when passes were reduced.
[[nodiscard]] std::optional<std::string> prepare_fx_repeat_passes(std::vector<EvaluatedEffect>& effects);

// Bounds of a group's processed result. A repeating group chains its passes
// (Accumulate) or restarts each from the group input (From Source); Keep All unites
// every pass, plus the input when it includes the source. `Bounds` is a Rect or a
// walker's richer stage bounds with a `united` overload.
template <class Bounds, class Pass>
[[nodiscard]] Bounds fx_repeat_bounds(const RepeatIntent& repeat, std::uint32_t passes, Bounds input, Pass&& pass) {
  const bool all = repeat.output == RepeatOutput::all;
  Bounds kept = all && repeat.include_source ? input : Bounds{};
  Bounds previous = input;
  for (std::uint32_t index = 0; index < passes; ++index) {
    previous = pass(index, repeat.mode == RepeatMode::accumulate ? previous : input);
    if (all) kept = united(kept, previous);
  }
  return all ? kept : previous;
}
} // namespace vecto::core
