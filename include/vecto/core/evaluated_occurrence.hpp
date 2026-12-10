#pragma once

#include "vecto/core/layer_3d_scene.hpp"

#include <variant>

namespace vecto::core {
// Source intent and placement are independent of paint items. In particular a
// light or empty layer has a record even when its branch has no drawable output.
struct EvaluatedOccurrenceContext final {
  Uuid artboard, intent_owner, source_root;
  SolidFrameOccurrence occurrence;
  SpatialMatrix artboard_from_local;
};
struct EvaluatedLayerBoundary final {
  EvaluatedOccurrenceContext context;
  Layer3DIntent settings;
  std::size_t paint_scope{kLayer3DNoIndex};
  Rect source_bounds;
};
struct EvaluatedLayerEnd final {};
struct EvaluatedParticipant final {
  EvaluatedOccurrenceContext context;
  Layer3DParticipantKind kind{Layer3DParticipantKind::artwork};
  std::vector<std::size_t> items; // Branch-local until joined into a publication.
};
// Ordered events; equal item offsets never collapse or reorder empty boundaries.
using EvaluatedOccurrence = std::variant<EvaluatedLayerBoundary, EvaluatedLayerEnd,
    EvaluatedParticipant, Layer3DPaintCommand>;
using EvaluatedOccurrences = std::vector<EvaluatedOccurrence>;
}  // namespace vecto::core
