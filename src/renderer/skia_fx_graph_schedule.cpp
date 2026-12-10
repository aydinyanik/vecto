#include "skia_fx_graph_schedule.hpp"

#include "skia_data_image.hpp"
#include "skia_fx_branch_cache.hpp"
#include "skia_graph_side_image.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_stage_surfaces.hpp"

#include "vecto/core/blend_mode.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/fx_pass_view.hpp"
#include "vecto/core/object_image_effect.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <optional>

namespace vecto::renderer::detail {

namespace {

// How a Data source's drawing becomes numbers (procedural-materials.md 14.2): Object Image's
// Alpha and Rasterize Attribute (which draws its raw values) already hold the value; everything
// else reads through its encoded luminance.
DataConversion data_conversion(const core::EvaluatedEffect& source) {
  const bool raw = source.type == core::EffectType::rasterize_attribute ||
                   (source.type == core::EffectType::object_image &&
                    source.object_image.channel == core::ObjectImageChannel::alpha);
  return raw ? DataConversion::value : DataConversion::encoded_luminance;
}

}  // namespace

GraphSideImage graph_side_image(const core::EvaluatedEffect& effect, GraphSideImages images, std::string_view property) {
  const auto index = core::fx_graph_side_input(effect.type, property);
  if (!index || ((effect.fx_graph_side_inputs >> *index) & 1U) == 0) return {};
  return {true, *index < images.size() ? images[*index] : nullptr};
}

bool run_fx_graph(const core::EvaluatedEffect& container, const core::EvaluatedFxGraph& graph,
                  const std::vector<core::EvaluatedEffect>& effects,
                  sk_sp<SkSurface>& current, const sk_sp<SkImage>& original, StageSurfaces& surfaces,
                  int width, int height, SceneDrawMetrics& metrics, const FxGraphStages& stages,
                  FxBranchReuse* reuse) {
  const auto slot_count = static_cast<std::size_t>(core::kFxSlotFirstStep) + graph.steps.size();
  if (graph.consumers.size() != slot_count || graph.last_use.size() != slot_count) return false;
  // Kept only so that `current` is never left empty after an allocation failure.
  const auto fallback = current;
  std::vector<sk_sp<SkSurface>> held(slot_count);
  if (graph.consumers[core::kFxSlotInput]) held[core::kFxSlotInput] = std::move(current);
  const auto count_held = [&] {
    const auto count = static_cast<std::uint64_t>(std::ranges::count_if(held, [](const auto& surface) { return bool(surface); }));
    metrics.fx_graph_retained_peak = std::max(metrics.fx_graph_retained_peak, count);
  };
  count_held();
  // A writable surface holding `image` (cleared when there is none).
  const auto copy_of = [&](const sk_sp<SkImage>& image) -> sk_sp<SkSurface> {
    auto surface = surfaces.acquire(width, height);
    if (!surface) {
      ++metrics.effect_surface_failures;
      return nullptr;
    }
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    if (image) {
      surface->getCanvas()->drawImage(image, 0, 0);
      ++metrics.fx_graph_explicit_copies;
    }
    return surface;
  };
  const auto image_of = [&](std::int32_t slot) -> sk_sp<SkImage> {
    if (slot == core::kFxSlotOriginal) return original;
    if (slot < 0 || !held[static_cast<std::size_t>(slot)]) return nullptr;
    return held[static_cast<std::size_t>(slot)]->makeImageSnapshot();
  };
  // The surface a step writes: its input in place at the input's last read (and not read
  // again by the same step), otherwise a copy.
  const auto take = [&](std::int32_t slot, std::uint32_t at, bool read_again) -> sk_sp<SkSurface> {
    if (slot < 0) return copy_of(nullptr);
    if (slot == core::kFxSlotOriginal) return copy_of(original);
    auto& surface = held[static_cast<std::size_t>(slot)];
    if (!surface) return copy_of(nullptr);
    if (graph.last_use[static_cast<std::size_t>(slot)] == at && !read_again) return std::move(surface);
    return copy_of(surface->makeImageSnapshot());
  };
  bool ran{};
  // What a step keeps for later draws: Data results as one channel (section 14.3).
  const auto kept_result = [&](const core::FxGraphStep& step, SkSurface& surface) {
    auto image = surface.makeImageSnapshot();
    const auto bits = core::fx_graph_kept_bits(graph, step);
    return bits ? narrow_data_image(surface, image, bits, metrics) : image;
  };
  // Whether a held slot (the container's input or a step result) is read for the last time at `at`.
  const auto last_read = [&](std::int32_t slot, std::uint32_t at) {
    return (slot == core::kFxSlotInput || slot >= core::kFxSlotFirstStep) &&
           graph.last_use[static_cast<std::size_t>(slot)] == at;
  };
  // Steps whose result reaches Output this frame: a Switch reads only the input it passes on
  // and a baked FX Baker none, so the branches they leave out run no stages.
  std::vector<bool> needed(slot_count);
  const auto need = [&](std::int32_t slot) {
    if (slot >= 0) needed[static_cast<std::size_t>(slot)] = true;
  };
  need(graph.output);
  if (graph.output_masked) {
    need(graph.output_mask);
    need(core::kFxSlotInput);
  }
  std::vector<std::size_t> chosen(graph.steps.size());
  for (auto at = graph.steps.size(); at-- > 0;) {
    const auto& step = graph.steps[at];
    if (!needed[static_cast<std::size_t>(step.output)]) continue;
    const auto* effect = core::fx_graph_step_effect(effects, step);
    // A kept result stands in for the step and everything it reads.
    if (reuse && !step.choose && reuse->reused(at)) continue;
    if (step.choose) {
      chosen[at] = core::fx_graph_switch_port(effects, step);
      need(step.input(chosen[at]));
    } else if (!(effect && effect->type == core::EffectType::fx_baker && effect_is_active(*effect))) {
      for (const auto slot : step.inputs) need(slot);
    }
  }
  // Whether a step reads Data numbers: a Data source draws Color and converts its result after.
  const auto reads_data = [](const core::FxGraphStep& step) { return step.data && !step.data_source; };
  // `image` from `slot` as `step` reads it: an image of the other interpretation converts once
  // (section 14.4). The container's input and the original are Color.
  const auto read_as = [&](const core::FxGraphStep& step, const sk_sp<SkImage>& image,
                           std::int32_t slot) -> sk_sp<SkImage> {
    const bool data =
        slot >= core::kFxSlotFirstStep && graph.steps[static_cast<std::size_t>(slot - core::kFxSlotFirstStep)].data;
    if (!image || data == reads_data(step)) return image;
    auto converted = reinterpret_image(image, surfaces, reads_data(step));
    if (!converted) ++metrics.effect_surface_failures;
    return converted ? converted : image;
  };
  // A step inside a Repeat zone runs with its pass's settings and domains; a Data step's linear view.
  core::EvaluatedEffect scratch;
  core::EvaluatedEffect data_scratch;
  for (std::uint32_t at = 0; at < graph.steps.size(); ++at) {
    const auto& step = graph.steps[at];
    const auto* shared = core::fx_graph_step_effect(effects, step);
    const auto* effect = shared ? &core::pass_view(*shared, step.path, scratch) : nullptr;
    if (reuse && needed[static_cast<std::size_t>(step.output)] && !step.choose)
      if (auto kept = reuse->reused(at)) {
        // Unchanged since it was kept: what it would have read last is released.
        for (const auto slot : step.inputs)
          if (last_read(slot, at)) held[static_cast<std::size_t>(slot)].reset();
        if (graph.consumers[static_cast<std::size_t>(step.output)]) {
          // Placed where its own frame lies in this one.
          auto surface = copy_of(nullptr);
          if (surface) {
            const auto [x, y] = reuse->offset(at);
            // Data images are opaque: what lies outside the kept frame reads 0.
            if (step.data) surface->getCanvas()->clear(SK_ColorBLACK);
            draw_kept_image(*surface->getCanvas(), kept, static_cast<float>(x), static_cast<float>(y));
            ++metrics.fx_graph_explicit_copies;
          }
          held[static_cast<std::size_t>(step.output)] = std::move(surface);
        }
        ++metrics.fx_graph_reused_steps;
        ran = true;
        count_held();
        continue;
      }
    if (!needed[static_cast<std::size_t>(step.output)] || step.choose) {
      // Skipped (or a Switch): what it would have read last is released; a Switch passes its
      // chosen input on, in place when that was its last read.
      std::int32_t passed = core::kFxSlotTransparent;
      if (step.choose && needed[static_cast<std::size_t>(step.output)]) passed = step.input(chosen[at]);
      sk_sp<SkSurface> surface;
      if (passed >= 0) {
        surface = take(passed, at, false);
      } else if (step.choose && needed[static_cast<std::size_t>(step.output)]) {
        surface = copy_of(nullptr);
      }
      for (const auto slot : step.inputs)
        if (last_read(slot, at)) held[static_cast<std::size_t>(slot)].reset();
      if (surface && graph.consumers[static_cast<std::size_t>(step.output)])
        held[static_cast<std::size_t>(step.output)] = std::move(surface);
      count_held();
      continue;
    }
    if (step.collect) {
      // Collect Passes: Front over Back, source-over.
      const auto front = read_as(step, image_of(step.input(1)), step.input(1));
      if (last_read(step.input(1), at) && step.input(1) != step.input(0)) held[static_cast<std::size_t>(step.input(1))].reset();
      auto surface = take(step.input(0), at, step.input(1) == step.input(0));
      if (step.input(1) == step.input(0) && last_read(step.input(0), at)) held[static_cast<std::size_t>(step.input(0))].reset();
      if (!surface) continue;
      if (front) surface->getCanvas()->drawImage(front, 0, 0);
      ++metrics.draw_calls;
      if (reuse && reuse->keeps(at)) reuse->keep(at, kept_result(step, *surface));
      if (graph.consumers[static_cast<std::size_t>(step.output)]) held[static_cast<std::size_t>(step.output)] = std::move(surface);
      count_held();
      continue;
    }
    const auto primary = step.input(0);
    // Side inputs (Merge: Front) and the Mask input are read as images. Each is released at
    // its last read unless the primary input reads the same result, which take() then copies.
    std::vector<sk_sp<SkImage>> sides;
    bool primary_read_again{};
    for (std::size_t port = 1; port < step.inputs.size(); ++port) {
      sides.push_back(image_of(step.inputs[port]));
      primary_read_again = primary_read_again || step.inputs[port] == primary;
    }
    // The last input is the Mask input.
    GraphSideImage mask;
    if (!sides.empty()) {
      mask = {step.masked(), std::move(sides.back())};
      sides.pop_back();
    }
    for (std::size_t port = 1; port < step.inputs.size(); ++port) {
      const auto slot = step.inputs[port];
      if (slot != primary && last_read(slot, at)) held[static_cast<std::size_t>(slot)].reset();
    }
    auto surface = take(primary, at, primary_read_again);
    if (primary_read_again && last_read(primary, at)) held[static_cast<std::size_t>(primary)].reset();
    if (!surface) continue;
    current = std::move(surface);
    if (effect && effect->enabled) {
      // Combine Channels reads each input as it is, Data or Color, in its one draw.
      if (effect->type != core::EffectType::combine_channels)
        for (std::size_t port = 0; port < sides.size(); ++port)
          sides[port] = read_as(step, sides[port], step.inputs[port + 1]);
      // FX compute on Data numbers, not light: their math uses its linear setting (section 14.4).
      std::optional<core::BlendModeSpaceScope> linear;
      const auto* run = effect;
      if (reads_data(step)) {
        linear.emplace(core::BlendModeSpace::linear);
        run = &data_effect_view(*effect, data_scratch);
      }
      if (step.merge) stages.merge(*run, sides.empty() ? nullptr : sides.front(), mask);
      else stages.filter(*run, sides, mask);
      ran = true;
      // A Data source stores the value you see (section 14.2).
      if (step.data_source && !convert_to_data(current, surfaces, data_conversion(*effect)))
        ++metrics.effect_surface_failures;
    }
    if (reuse && reuse->keeps(at)) reuse->keep(at, kept_result(step, *current));
    if (graph.consumers[static_cast<std::size_t>(step.output)]) held[static_cast<std::size_t>(step.output)] = std::move(current);
    count_held();
  }
  // Output's Mask input and the container's input, read before the result leaves `held`.
  const auto output_mask = graph.output_masked ? image_of(graph.output_mask) : nullptr;
  const auto graph_input = graph.output_masked ? image_of(core::kFxSlotInput) : nullptr;
  if (graph.output == core::kFxSlotOriginal) current = copy_of(original);
  else if (graph.output < 0 || !held[static_cast<std::size_t>(graph.output)]) current = copy_of(nullptr);
  else current = std::move(held[static_cast<std::size_t>(graph.output)]);
  const bool produced = static_cast<bool>(current);
  // A Data result shows as encoded grey; a Color image reaching a Data output converts through
  // its encoded luminance first (section 14.2).
  // A Data RGB output keeps three numbers; a channel render writes the numbers themselves
  // (MAT-005e, section 11).
  if (produced && graph.output_shows_data) {
    const bool data_slot = graph.output >= core::kFxSlotFirstStep &&
                           graph.steps[static_cast<std::size_t>(graph.output - core::kFxSlotFirstStep)].data;
    if (show_data(current, surfaces, !data_slot, graph.output_rgb, graph.output_values && graph.output_data)) ran = true;
    else ++metrics.effect_surface_failures;
  }
  if (!current) current = fallback;
  if (graph.output_masked && produced && stages.output) {
    stages.output(container, output_mask, graph_input);
    ran = true;
  }
  return ran || graph.output != core::kFxSlotInput;
}

}  // namespace vecto::renderer::detail
