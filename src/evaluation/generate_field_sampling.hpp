#pragma once
// The Field sampling of a Generate modifier over its input curves. The hierarchy Generate
// evaluator (apply_generate) and the graph Generate nodes (MAT-012,
// docs/features/procedural-materials.md) share it, so a Field varies a graph node exactly as it
// varies the scene modifier with the same settings.
#include "effector_field_evaluator.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/geometry/generate.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

class Document;
struct EvalContext;

class GenerateFieldSampling final {
 public:
  // `generate` carries the Fields list, `paths` are the generate-local input curves and
  // `members` their Field member numbering (field_sample_index), one per path. Whole Object
  // layers read once at `whole_object`, the centre of the whole input. All three are referenced
  // and must outlive this object and any context it binds.
  GenerateFieldSampling(const GenerateModifierIntent& generate, const std::vector<CanonicalPath>& paths,
                        std::vector<FieldSampleIndex> members, Point whole_object);
  GenerateFieldSampling(const GenerateFieldSampling&) = delete;
  GenerateFieldSampling& operator=(const GenerateFieldSampling&) = delete;

  // Prepares one sampler per targeted parameter (generate_field_targets) in `document`, whose
  // world `world_to_local` maps into the generate-local frame, and binds them to `context`.
  // False when a Field stack cannot be prepared; `context` is then left without samplers.
  // The member identity is bound by the input curve evaluation, never by a contour or a
  // geometry algorithm's sample key.
  [[nodiscard]] bool bind(const EvalContext& eval, const Document& document, const AffineTransform& world_to_local,
                          geometry::GenerateEvaluationContext& context);

  // The intent with the parameters a kind reads once sampled at `point`; the others sample
  // locally through the bound context. Unchanged without bound Fields.
  [[nodiscard]] GenerateModifierIntent sampled_intent(Point point) const;

  // Whether an Index, Time or Sound Field makes each input curve evaluate on its own: whole
  // elements are independent, while aggregate operations keep their collective input.
  [[nodiscard]] bool per_curve() const noexcept;

  // Scopes the sampling to input curve `index` alone, held in `paths`, and returns its intent
  // sampled at that curve's centre; unscope() restores the whole input.
  [[nodiscard]] GenerateModifierIntent scope(std::size_t index, const std::vector<CanonicalPath>& paths);
  void unscope() noexcept;

  // Evaluates each input curve on its own (per_curve), each with its member's Fields and its own
  // Extend samples, sharing one segment budget.
  [[nodiscard]] geometry::GenerateResult evaluate_per_curve(std::span<const geometry::ExtendCurveSample> extend_samples,
                                                            std::size_t budget);

 private:
  using TargetSampler = std::pair<std::string, FieldStackSampler>;

  [[nodiscard]] FieldSampleIndex member_at(std::uint32_t index) const noexcept;
  [[nodiscard]] SelectionSample site(const CanonicalPath* path = nullptr, std::size_t element = 0) const noexcept;
  [[nodiscard]] bool has_target(std::string_view property) const;
  void bind_trim(geometry::GenerateEvaluationContext& context);

  const GenerateModifierIntent& generate_;
  const std::vector<CanonicalPath>& inputs_;
  // The curves Trim numbers its contours over: the whole input, or one curve while scoped.
  const std::vector<CanonicalPath>* paths_;
  std::vector<FieldSampleIndex> members_;
  FieldSampleIndex member_{};
  Point whole_object_{};
  bool index_fields_{};
  std::shared_ptr<std::vector<TargetSampler>> samplers_ = std::make_shared<std::vector<TargetSampler>>();
  geometry::GenerateEvaluationContext* context_{};
};

}  // namespace vecto::core
