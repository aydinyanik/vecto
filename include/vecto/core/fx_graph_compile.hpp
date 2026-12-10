#pragma once
// Compiling FX Graphs during evaluation (docs/features/fx-graph.md, section 3).

#include "vecto/core/animation.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

struct StyleDefinitionIntent;

// Attaches every FX Graph's schedule to its evaluated entry in `effects` (the Style's list,
// one entry per authored effect in the same order). Members without a step (bypassed,
// unreachable or inside a disabled graph) are marked inactive so item-wide scans ignore
// them, and a palette-mode Dither takes its colors from the nearest Color Palette upstream.
// Schedules are cached by wiring and member states.
void compile_fx_graphs(const StyleDefinitionIntent& definition, std::vector<EvaluatedEffect>& effects);

// Values a Repeat zone's Iteration drives (docs/features/fx-graph.md, section 17): each pass
// of a member with per-pass values gets its own settings in that pass's slot. `overrides` are
// the object's FX Graph values (Document::fx_graph_overrides); run after compile_fx_graphs.
void bind_fx_graph_pass_values(const StyleDefinitionIntent& definition, std::span<const AnimationSample> overrides,
                               std::vector<EvaluatedEffect>& effects);

// Schedules built since start-up (the FX Graph compile counter). Playback and parameter
// edits reuse cached schedules, so it stays flat.
[[nodiscard]] std::uint64_t fx_graph_compile_count() noexcept;

// The part of `graph` that produces the image entering `member`'s primary input, with that
// image as its Output (docs/features/fx-graph.md, section 16). Frame-history filters render
// their input at other frames through it. Null when `member` has no filter step. Cached per
// schedule and member.
[[nodiscard]] std::shared_ptr<const EvaluatedFxGraph> fx_graph_input_schedule(
    const std::shared_ptr<const EvaluatedFxGraph>& graph, const Uuid& member);

// Truncates `effects` at `at` (`member`'s entry). An FX Graph member's input is the part of
// its graph that feeds it (docs/features/fx-graph.md, section 16): the graph stays, with that
// part as its schedule and Output (enabled, Replace, Normal, 100 %), and only what follows the
// graph is removed. Returns the graph's id; when `member` is not a graph node, everything from `at`
// on is removed and the result is nullopt.
std::optional<Uuid> cut_fx_graph_at_input(std::vector<EvaluatedEffect>& effects,
                                          std::vector<EvaluatedEffect>::iterator at, const EvaluatedEffect& member);

}  // namespace vecto::core
