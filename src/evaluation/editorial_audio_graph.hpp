#pragma once
#include "vecto/core/document_primitives.hpp"
#include <optional>
#include <span>
#include <stop_token>
#include <utility>

namespace vecto::core {
class Document;
namespace editorial_audio_detail {
struct GraphControlTarget {
  Uuid owner;
  std::string property;
  friend bool operator==(const GraphControlTarget&, const GraphControlTarget&) = default;
};
struct GraphControlRun { std::int32_t begin{}, end{}; double value{}; };
struct GraphControlChannel {
  GraphControlTarget target;
  std::vector<GraphControlRun> runs;
  [[nodiscard]] std::optional<double> sample(double frame) const noexcept;
};
struct GraphControls {
  std::vector<GraphControlChannel> channels;
  [[nodiscard]] const GraphControlChannel* find(const Uuid&, std::string_view) const noexcept;
};
// The targets an enabled (or Enabled-animated) graph writes, with empty runs. Structural
// only: no frame is sampled or evaluated.
[[nodiscard]] GraphControls graph_control_channels(const Document&, std::span<const GraphControlTarget>);
// Scene-frame sample-and-hold. Preparation may allocate/evaluate scene graphs;
// the returned channels are immutable, allocation-free PCM callback inputs.
[[nodiscard]] GraphControls prepare_graph_controls(const Document&,
    std::span<const GraphControlTarget>, std::vector<std::pair<std::int32_t, std::int32_t>> ranges,
    std::stop_token);
} // namespace editorial_audio_detail
} // namespace vecto::core
