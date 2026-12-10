#pragma once
// A compiled FX Graph (docs/features/fx-graph.md, section 3): the order its filters run in
// and where each result is kept. Compiled in core during evaluation and shared by every
// owner whose graph has the same wiring and member states; the renderer only follows it.

#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <iterator>
#include <vector>

namespace vecto::core {

// One filter or Merge. Slots hold images: kFxSlotInput and kFxSlotOriginal are the
// container's input and the object's original; step k writes slot kFxSlotFirstStep + k.
inline constexpr std::int32_t kFxSlotTransparent = -1;
inline constexpr std::int32_t kFxSlotInput = 0;
inline constexpr std::int32_t kFxSlotOriginal = 1;
inline constexpr std::int32_t kFxSlotFirstStep = 2;

struct FxGraphStep final {
  Uuid member;
  // The member's position in the Style's evaluated effect list.
  std::uint32_t effect{};
  // One slot per image input: a filter's primary input, then its side inputs in
  // fx_graph_side_inputs order; Merge reads Back (0) and Front (1). The last input is the
  // node's Mask input.
  std::vector<std::int32_t> inputs;
  // Bit p: input p is wired (a wired input can still read a transparent slot).
  std::uint32_t connected{};
  std::int32_t output{};
  bool merge{};
  // Repeat zones (docs/features/fx-graph.md, section 17) are unrolled: a step inside a zone
  // runs pass `pass` of `passes`; `path` keys its per-pass data (fx_pass_view.hpp, zero
  // outside zones).
  std::uint64_t path{};
  std::uint32_t pass{};
  std::uint32_t passes{1};
  // Collect Passes: draws Front (input 1) over Back (input 0), no settings. `member` is the
  // Repeat End.
  bool collect{};
  // Switch: passes one of its inputs on (fx_graph_chosen_port).
  bool choose{};
  // Combine Channels (procedural-materials.md 4.1): its result covers the union of its image
  // inputs (section 4.4), not only its primary input's.
  bool packs{};
  // Data images (docs/features/procedural-materials.md, section 14): the result holds numbers,
  // not working color. A source set to Data (`data_source`) turns what it draws into those
  // numbers; every other step inherits Data from its primary input (Merge: Back).
  bool data{};
  bool data_source{};
  [[nodiscard]] std::int32_t input(std::size_t port) const noexcept {
    return port < inputs.size() ? inputs[port] : kFxSlotTransparent;
  }
  // Whether the Mask input (the last input) is wired.
  [[nodiscard]] bool masked() const noexcept {
    return inputs.size() > 1 && ((connected >> (inputs.size() - 1)) & 1U) != 0;
  }
  friend bool operator==(const FxGraphStep&, const FxGraphStep&) = default;
};

struct EvaluatedFxGraph final {
  // Depth-first from Output, the deeper branch first. Bypassed and unreachable members
  // have no step.
  std::vector<FxGraphStep> steps;
  // The slot Output shows; transparent when Output is not connected.
  std::int32_t output{kFxSlotTransparent};
  // Output's Mask input, read after the last step with the container's input (the
  // image a Contribution mask mixes back to).
  bool output_masked{};
  std::int32_t output_mask{kFxSlotTransparent};
  // Per slot: how many reads (steps and Output) it has, and the index of its last reader
  // (steps.size() for Output).
  std::vector<std::uint32_t> consumers;
  std::vector<std::uint32_t> last_use;
  // The most step results held at once when each is released after its last use.
  std::uint32_t peak_retained{};
  // An object graph's Image Output set to Data (procedural-materials.md 14.2-14.3): a Color
  // image reaching it converts through its encoded luminance, and its kept result is stored at
  // 8 bits when `output_eight_bit` (Precision 8-bit), else at 16. `output_shows_data`: the
  // result is a Data image, shown as encoded grey so that what you see is the number.
  bool output_data{};
  bool output_eight_bit{};
  bool output_shows_data{};
  // A Data RGB output (MAT-005e): three numbers, no luminance conversion; a Color image reaching
  // it reads through its encoded channels, and the result Output reads is kept in four channels.
  bool output_rgb{};
  // Set only by channel renders (procedural-materials.md 11): a Data output draws its stored
  // numbers into the working channels instead of showing them as encoded grey or color, so the
  // file is written with no color transform.
  bool output_values{};
  friend bool operator==(const EvaluatedFxGraph&, const EvaluatedFxGraph&) = default;
};

// The bits step `step`'s kept result is stored at (procedural-materials.md 14.3): 0 for a Color
// result (four working channels); a Data result as one channel at 16 bits, or at 8 for a Data
// output set to 8-bit that nothing else reads.
[[nodiscard]] inline int fx_graph_kept_bits(const EvaluatedFxGraph& graph, const FxGraphStep& step) noexcept {
  if (!step.data) return 0;
  // A Data RGB output keeps its result's three numbers in the working channels.
  if (graph.output_rgb && step.output == graph.output) return 0;
  const auto slot = static_cast<std::size_t>(step.output);
  const bool eight_bit = graph.output_data && graph.output_eight_bit && step.output == graph.output &&
                         slot < graph.consumers.size() && graph.consumers[slot] == 1;
  return eight_bit ? 8 : 16;
}

// The evaluated member a step runs, or null when the list no longer holds it (a filtered copy).
template <class Effects>
[[nodiscard]] auto* fx_graph_step_effect(Effects& effects, const FxGraphStep& step) noexcept {
  using Pointer = decltype(&*std::begin(effects));
  if (step.effect < std::size(effects) && effects[step.effect].effect == step.member) return &effects[step.effect];
  for (auto& effect : effects)
    if (effect.effect == step.member) return &effect;
  return Pointer{};
}

// The input a Switch step passes on: its Index wraps over the inputs up to the last
// connected one (input A when none is).
[[nodiscard]] inline std::size_t fx_graph_chosen_port(const FxGraphStep& step, std::uint32_t index) noexcept {
  std::size_t count{};
  for (std::size_t port = 0; port < step.inputs.size() && port < 32; ++port)
    if ((step.connected >> port) & 1U) count = port + 1;
  return count ? index % count : 0;
}

// Whether an input schedule (fx_graph_input_schedule) passes the graph's input or the
// object's original through unchanged, so no filter in the graph feeds the member.
[[nodiscard]] inline bool fx_graph_input_unfiltered(const EvaluatedFxGraph& input) noexcept {
  return input.steps.empty() && (input.output == kFxSlotInput || input.output == kFxSlotOriginal);
}

// Runs values (bounds, regions) through the schedule: `stage(step, input)` for a filter,
// `merge(step, back, front)` for Merge, `choose(step)` for the input a Switch passes on.
// Collect Passes unites its inputs; Combine Channels' stage reads the union of its image inputs. Unconnected inputs read `transparent`. Mask inputs are
// not walked: callers widen a masked node's result by its input themselves.
template <class Value, class Stage, class Merge, class Choose>
[[nodiscard]] Value walk_fx_graph(const EvaluatedFxGraph& graph, const Value& input, const Value& original,
                                  const Value& transparent, Stage&& stage, Merge&& merge, Choose&& choose) {
  std::vector<Value> values(static_cast<std::size_t>(kFxSlotFirstStep) + graph.steps.size(), transparent);
  values[kFxSlotInput] = input;
  values[kFxSlotOriginal] = original;
  const auto read = [&](std::int32_t slot) -> const Value& {
    return slot < 0 ? transparent : values[static_cast<std::size_t>(slot)];
  };
  for (const auto& step : graph.steps) {
    auto& output = values[static_cast<std::size_t>(step.output)];
    if (step.collect) output = united(read(step.input(0)), read(step.input(1)));
    else if (step.choose) output = read(step.input(choose(step)));
    else if (step.merge) output = merge(step, read(step.input(0)), read(step.input(1)));
    else if (step.packs) {
      // Every image input but the Mask input (the last one).
      auto covered = read(step.input(0));
      for (std::size_t port = 1; port + 1 < step.inputs.size(); ++port) covered = united(covered, read(step.input(port)));
      output = stage(step, covered);
    } else {
      output = stage(step, read(step.input(0)));
    }
  }
  return read(graph.output);
}

}  // namespace vecto::core
