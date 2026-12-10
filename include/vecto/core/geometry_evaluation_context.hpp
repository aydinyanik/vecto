#pragma once
#include "vecto/core/document_value_types.hpp"

namespace vecto::core {
enum class EvaluationQuality : std::uint8_t { interactive, preview, final };

// Maps the operation's local space into the error-measurement spaces.
struct GeometryEvaluationContext final {
  EvaluationQuality quality{EvaluationQuality::preview};
  AffineTransform local_to_view{}, local_to_document{};
  double fps{}; // Timeline frame rate for frame-quantized modifiers (Speed Lines Boil); 0 when unused.
  friend bool operator==(const GeometryEvaluationContext&, const GeometryEvaluationContext&) = default;
};
}
