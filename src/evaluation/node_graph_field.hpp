#pragma once
#include "vecto/core/node_graph.hpp"
#include "vecto/core/graph_field.hpp"
#include "effector_field_evaluator.hpp"
#include <unordered_set>

namespace vecto::core {
// Prepared native Field snapshots live for one pre-write graph evaluation only.
// Media resolvers read the evaluator's published CPU resources; no decoding here.
class GraphFieldContext final {
 public:
  GraphFieldContext(const Document& sampled, const Document& authored, double frame,
      ImagePixelResolver images, SoundAudioResolver audio)
      : sampled_(sampled), authored_(authored), frame_(frame), images_(std::move(images)), audio_(std::move(audio)) {}
  [[nodiscard]] std::optional<double> sample(const Uuid& field, const Uuid& owner,
      std::span<const GraphValue> inputs, std::string& error);
  [[nodiscard]] std::optional<double> sample(const GraphFieldPtr&, const Uuid& owner,
      std::span<const GraphValue> inputs, std::string& error);
 private:
  [[nodiscard]] std::optional<double> sample(const std::string& key, std::span<const FieldAssignment> layers,
      const Uuid& owner, std::span<const GraphValue> inputs, std::string& error);
  const Document& sampled_;
  const Document& authored_;
  double frame_;
  ImagePixelResolver images_;
  SoundAudioResolver audio_;
  std::unordered_map<std::string, FieldStackSampler> samplers_;
  std::unordered_set<std::string> queried_fields_;
};
} // namespace vecto::core
