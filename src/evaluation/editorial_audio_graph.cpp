#include "editorial_audio_graph.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::editorial_audio_detail {
namespace {
constexpr std::size_t byte_limit = 64U * 1024U * 1024U;
constexpr std::uint64_t frame_limit = 262144;
void cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Editorial audio preparation cancelled");
}
void append(GraphControlChannel& channel, std::int32_t frame, double value, std::size_t& bytes) {
  if (!channel.runs.empty() && channel.runs.back().end == frame && channel.runs.back().value == value) {
    channel.runs.back().end = frame + 1; return;
  }
  if (channel.runs.size() == channel.runs.capacity()) {
    const auto capacity = std::max<std::size_t>(8, channel.runs.capacity() * 2);
    const auto extra = (capacity - channel.runs.capacity()) * sizeof(GraphControlRun);
    if (extra > byte_limit - bytes) throw std::runtime_error("Editorial audio graph controls exceed the 64 MiB budget");
    channel.runs.reserve(capacity); bytes += extra;
  }
  channel.runs.push_back({frame, frame + 1, value});
}
}
std::optional<double> GraphControlChannel::sample(double frame) const noexcept {
  const auto integral = std::round(frame);
  if (std::abs(frame - integral) < 1e-9) frame = integral;
  const auto at = std::upper_bound(runs.begin(), runs.end(), frame,
      [](double value, const GraphControlRun& run) { return value < run.begin; });
  if (at == runs.begin()) return {};
  const auto& run = *std::prev(at);
  return frame < run.end ? std::optional{run.value} : std::nullopt;
}
const GraphControlChannel* GraphControls::find(const Uuid& owner, std::string_view property) const noexcept {
  const auto at = std::ranges::find_if(channels, [&](const auto& channel) {
    return channel.target.owner == owner && channel.target.property == property;
  });
  return at == channels.end() ? nullptr : &*at;
}
GraphControls graph_control_channels(const Document& document, std::span<const GraphControlTarget> targets) {
  GraphControls result;
  // References and socket destinations are structural. Include a currently
  // disabled graph when its Enabled track can turn it on later in the clip.
  if (document.has_node_graphs())
  for (const auto& owner : graph_objects(document)) for (const auto& authored : document.object_of(owner)->node_graphs) {
    const auto* enabled = document.find_raw_only_animation_track(owner, graph_enabled_property(authored.id));
    if (!authored.enabled && (!enabled || !enabled->enabled)) continue;
    const auto graph = resolved_graph_settings(authored);
    for (const auto& node : graph.nodes) {
      if (node.kind != PropertyGraphNodeKind::write_property) continue;
      const auto target = resolve_graph_reference(document, owner, node.reference);
      if (!target) continue;
      for (std::size_t port = 0; port < std::min(node.inputs.size(), node.input_properties.size()); ++port) {
        const auto& property = node.input_properties[port];
        if (!node.inputs[port] || result.find(*target, property)) continue;
        const GraphControlTarget address{*target, property};
        if (std::ranges::find(targets, address) != targets.end()) result.channels.push_back({address, {}});
      }
    }
  }
  return result;
}
GraphControls prepare_graph_controls(const Document& document, std::span<const GraphControlTarget> targets,
    std::vector<std::pair<std::int32_t, std::int32_t>> ranges, std::stop_token stop) {
  cancelled(stop);
  auto result = graph_control_channels(document, targets);
  if (result.channels.empty()) return result;
  std::ranges::sort(ranges);
  std::vector<std::pair<std::int32_t, std::int32_t>> merged;
  std::uint64_t count{};
  for (const auto& range : ranges) {
    if (range.second <= range.first) continue;
    if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
    else merged.push_back(range);
  }
  for (const auto& [begin, end] : merged) count += std::uint64_t(std::int64_t(end) - begin);
  if (count > frame_limit) throw std::runtime_error("Editorial audio graph preparation exceeds 262144 occupied scene frames");
  GraphEvaluationCache cache;
  std::size_t bytes{};
  for (const auto& [begin, end] : merged) for (auto frame = begin; frame < end; ++frame) {
    cancelled(stop);
    auto sampled = sampled_document_at_frame(document, frame, document.mutation_revision(), {}, true);
    const auto evaluation = evaluate_node_graphs(sampled, frame, &document, &cache);
    for (auto& channel : result.channels) {
      const auto write = std::ranges::find_if(evaluation.writes, [&](const AnimationSample& value) {
        return value.owner == channel.target.owner && value.property == channel.target.property;
      });
      if (write == evaluation.writes.end()) {
        const bool expected = std::ranges::any_of(cache.writers, [&](const auto& writer) {
          const auto& node = cache.program[writer.node];
          return node.target == channel.target.owner && graph_property_first(writer.property) == channel.target.property;
        });
        if (expected) throw std::runtime_error("Editorial audio graph cannot evaluate " + channel.target.property +
            " at frame " + std::to_string(frame) + (evaluation.diagnostics.empty() ? "" : ": " + evaluation.diagnostics.front().message));
        continue; // A disabled graph falls back to the ordinary authored/keyed value.
      }
      if (const auto* number = std::get_if<double>(&write->value)) append(channel, frame, *number, bytes);
      else if (const auto* boolean = std::get_if<bool>(&write->value)) append(channel, frame, *boolean ? 1. : 0., bytes);
      else if (const auto* integer = std::get_if<std::int64_t>(&write->value)) append(channel, frame, double(*integer), bytes);
    }
  }
  cancelled(stop);
  return result;
}
} // namespace vecto::core::editorial_audio_detail
