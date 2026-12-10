#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"

namespace vecto::core {
// Triangle-list positions and input texture coordinates, relative to origin.
// Float storage bounds large pixel-piece caches; authoritative positions remain
// doubles in the document and mapping evaluation.
struct CoordinateMeshVertex final {
  float x{}, y{}, u{}, v{};
  friend bool operator==(const CoordinateMeshVertex&, const CoordinateMeshVertex&) = default;
};
struct EvaluatedCoordinateSpace final {
  Point origin;
  Rect input_bounds, output_bounds;
  EvaluatedSharedVector<CoordinateMeshVertex> vertices;
  std::uint32_t piece_count{};
  friend bool operator==(const EvaluatedCoordinateSpace&, const EvaluatedCoordinateSpace&) = default;
};
} // namespace vecto::core
