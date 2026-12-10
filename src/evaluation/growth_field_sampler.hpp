#pragma once
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluated_growth.hpp"
#include <memory>

namespace vecto::core {
class Document;
struct FieldIntent;

// A Growth Field prepared for one owner on one frame. The arrival map itself is solved
// and retained by the renderer, on the GPU; this holds its inputs and the frame's clock.
struct PreparedGrowthField final {
  std::shared_ptr<const GrowthSolveInput> input;
  GrowthFieldSettings settings;  // Sampled at this frame: the Time and Look values.
  double clock{};
  AffineTransform owner_to_solve;

  [[nodiscard]] static std::shared_ptr<const PreparedGrowthField> prepare(const EvalContext& eval,
      const Document& document, const FieldIntent& field, AffineTransform owner_to_world);
};
}  // namespace vecto::core
