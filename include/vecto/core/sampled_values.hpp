#pragma once

#include "vecto/core/animation.hpp"
#include "vecto/core/blend_profiles.hpp"

#include <cstddef>
#include <functional>
#include <string_view>
#include <unordered_map>

namespace vecto::core {

// One sampled value's identity: its source (an animation track, or the graph
// node that writes it) and its compiled binding. A graph write without a
// descriptor (text content) binds to nothing and is keyed by its source alone.
struct SampleKey final {
  Uuid source;
  PropertyBinding binding;
  friend bool operator==(const SampleKey& left, const SampleKey& right) noexcept {
    return left.source == right.source && left.binding.property == right.binding.property &&
        left.binding.color == right.binding.color && left.binding.ids == right.binding.ids &&
        left.binding.index == right.binding.index;
  }
};

struct SampleKeyHash final {
  [[nodiscard]] std::size_t operator()(const SampleKey& key) const noexcept {
    std::size_t seed = std::hash<Uuid>{}(key.source);
    const auto mix = [&seed](std::size_t value) { seed ^= value + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2); };
    mix(std::hash<const void*>{}(key.binding.property));
    mix(std::hash<const void*>{}(key.binding.color));
    for (const auto& id : key.binding.ids) mix(std::hash<Uuid>{}(id));
    mix(key.binding.index);
    return seed;
  }
};

struct SampledValue final {
  Uuid owner;
  AnimationValue value{0.0};
  // Classified once from the address, so diffs need no string work.
  bool graph_parameter{};  // a node-graph parameter (graph.*)
  bool paint{};            // an appearance value (appearance.*)
  bool blend_paint{};      // a Blend value that leaves its geometry unchanged
};

// The overlay of one frame's sampled track and graph-written values over
// authored intent, keyed by compiled binding. The evaluator materializes it into
// the frame snapshot and diffs it against the previous frame's overlay to find
// the owners a frame invalidates.
using SampledValues = std::unordered_map<SampleKey, SampledValue, SampleKeyHash>;

[[nodiscard]] inline SampleKey sample_key(const AnimationSample& sample) noexcept {
  return {sample.track, sample.binding};
}
[[nodiscard]] inline SampledValue sampled_value(const AnimationSample& sample) {
  constexpr std::string_view graph_prefix = "graph.", paint_prefix = "appearance.";
  return {sample.owner, sample.value, sample.property.starts_with(graph_prefix),
          sample.property.starts_with(paint_prefix), blend_paint_property(sample.property)};
}

}  // namespace vecto::core
