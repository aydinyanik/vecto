#pragma once

#include "vecto/core/evaluator.hpp"

namespace vecto::core {

struct ExtendStabilizationState final {
  // Borrowed only for the enclosing evaluate_frame call; history uses evaluate,
  // so upstream temporal windows never recursively multiply one another.
  const Document* authored{};
  std::optional<double> frame;
  std::uint64_t revision{};
  Uuid document;
  std::shared_ptr<RectangleEvaluator> history;
  std::optional<Uuid> capture_modifier;
  Uuid capture_owner;
  AffineTransform capture_matrix;
  std::vector<DrawItem> captured;
};

struct ExtendFrameScope final {
  std::shared_ptr<ExtendStabilizationState> state;
  ~ExtendFrameScope() { if (state) state->authored = nullptr; }
};

}  // namespace vecto::core
