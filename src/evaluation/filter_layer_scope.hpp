#pragma once

#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
struct EvalContext;
struct EvaluatedScene;
struct EvaluationWarning;
class EffectFieldMapCache;

// Smaller ranks are outer scopes, including equal-range FX/isolation ties.
[[nodiscard]] std::unordered_map<Uuid, std::size_t> paint_scope_ranks(const Document& document);

// Disposable, sampled-document scope programs. The document outlives this plan.
class FilterLayerScopePlan final {
 public:
  FilterLayerScopePlan(const Document& document, std::optional<EvaluationWarning>& warning);
  ~FilterLayerScopePlan();
  [[nodiscard]] std::vector<Uuid> roots(const Uuid& owner) const;

 private:
  struct State;
  std::unique_ptr<State> state_;
  friend void build_filter_layer_scopes(const EvalContext&, const Document&, EvaluatedScene&,
      std::optional<EvaluationWarning>&, const EvaluatedScene*, EffectFieldMapCache*, FilterLayerScopePlan*);
};

void build_filter_layer_scopes(const EvalContext& eval, const Document& document, EvaluatedScene& scene,
    std::optional<EvaluationWarning>& warning, const EvaluatedScene* previous = nullptr,
    EffectFieldMapCache* field_maps = nullptr, FilterLayerScopePlan* prepared = nullptr);
}  // namespace vecto::core
