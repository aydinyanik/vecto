#pragma once
#include "vecto/core/rig_binding_weights.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>

namespace vecto::core {
class Document;
class RectangleEvaluator;

struct RigWeightCapture final {
  std::shared_ptr<const RigBindingWeights> weights;
  std::string problem;
};

struct RigCageCapture final {
  std::shared_ptr<const RigBindingCage> cage;
  std::string problem;
};

// The rest coverage of every part under `host`, in the space of `binding` (when it
// exists) or else the host's, for a Mesh binding: evaluated at `frame` with `binding`
// shown at rest. Images use
// the pixels `live` (the app's evaluator) has decoded, so their alpha shapes the mesh.
[[nodiscard]] RigCageCapture capture_rig_cage(const Document& document, const RectangleEvaluator& live, double frame,
                                              const Uuid& host, const std::optional<Uuid>& binding = std::nullopt);

// Automatic weights of every part under `host` for a binding with these bind
// frames (in the space of `binding` when it exists, else the host's). The artwork is
// evaluated at `frame` with `binding` shown at rest, so the weights fit the rest shape.
[[nodiscard]] RigWeightCapture capture_rig_weights(const Document& document, const RectangleEvaluator& live,
                                                   double frame, const Uuid& host,
                                                   std::span<const RigBindingBone> bones,
                                                   const std::optional<Uuid>& binding = std::nullopt);
}  // namespace vecto::core
