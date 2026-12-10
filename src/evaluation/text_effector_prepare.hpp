#pragma once
#include "vecto/core/text_effector.hpp"
#include "effector_field_evaluator.hpp"

namespace vecto::core {

struct TextEffectorReveal final {
  Uuid effector;
  std::vector<TextSourceRange> hidden{};
  std::optional<std::size_t> caret{};
  bool complete{};
};

struct TextEffectorPreparation final {
  TextIntent text;
  std::vector<std::size_t> starts, ends;
  std::vector<TextEffectorReveal> reveals;
  bool keep_slots{};
};

[[nodiscard]] TextEffectorPreparation prepare_text_effectors(const EvalContext& eval, const Document&, const TextIntent&,
    const EvaluatedTextLayout&, AffineTransform world_inverse, double seconds);
[[nodiscard]] std::shared_ptr<const EvaluatedTextLayout> map_text_effector_layout(
    const TextEffectorPreparation&, const EvaluatedTextLayout& source, const EvaluatedTextLayout& result);

} // namespace vecto::core
