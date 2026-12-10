#pragma once
#include "generate_field_sampling.hpp"
#include "node_graph_bend.hpp"

#include <memory>
#include <string>
#include <vector>

namespace vecto::core {

// A graph Generate node's wired Fields (MAT-012): the node's resolved Fields list sampled over
// its owner-local input curves exactly as its scene Generate modifier samples its own
// (GenerateFieldSampling). Without `fields` the node evaluates its own settings.
class GraphGenerateFields final {
 public:
  // `intent` is the node's Generate modifier and `paths` the owner-local curves of `input`'s
  // members, one per member in member order; both must outlive this object.
  GraphGenerateFields(const GenerateModifierIntent& intent, const std::vector<CanonicalPath>& paths,
                      const GraphGeometry& input, const GraphDeformerFields* fields);
  GraphGenerateFields(const GraphGenerateFields&) = delete;
  GraphGenerateFields& operator=(const GraphGenerateFields&) = delete;

  // Binds the Fields to `context`; false, with `error` set, when a Field stack cannot be read.
  [[nodiscard]] bool bind(geometry::GenerateEvaluationContext& context, std::string& error);

  // The intent to evaluate: the parameters read once sampled at the centre of the whole input.
  [[nodiscard]] const GenerateModifierIntent& intent() const noexcept { return sampling_ ? sampled_ : source_; }

  // The bound sampling, or null without Fields (per_curve, scope, evaluate_per_curve).
  [[nodiscard]] GenerateFieldSampling* sampling() noexcept { return sampling_.get(); }

 private:
  const GenerateModifierIntent& source_;
  // The intent carrying the node's layers, and its sampled copy; set only with Fields.
  GenerateModifierIntent intent_;
  GenerateModifierIntent sampled_;
  GraphFieldPlacement placement_;
  Point whole_object_{};
  std::unique_ptr<GenerateFieldSampling> sampling_;
};

}  // namespace vecto::core
