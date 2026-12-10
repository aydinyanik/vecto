#pragma once
// A Path Field curve-data layer evaluated per pixel on the GPU. Renderer-independent: the
// flattened curve with exact tangents and arc length at each piece's ends, in world units. The
// renderer floods it once into a retained nearest-point image, so a static curve costs two
// texture reads per pixel and the flood itself reaches only as far as Radius. It runs as a
// source of the FX Field program (evaluated_field_pass.hpp), under any layers above it.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/path_field_settings.hpp"

#include <memory>
#include <vector>

namespace vecto::core {

struct EvaluatedPathFieldPiece final {
  Point start, end;                  // world units
  Point start_tangent, end_tangent;  // unit
  double start_length{}, end_length{};  // arc length along all contours
  friend bool operator==(const EvaluatedPathFieldPiece&, const EvaluatedPathFieldPiece&) = default;
};

struct EvaluatedPathFieldProgram final {
  std::vector<EvaluatedPathFieldPiece> pieces;
  // Signed Inside/Outside only: the closed polygons and their fill rule.
  std::vector<std::vector<Point>> regions;
  FillRule fill_rule{FillRule::non_zero};
  PathFieldData data;
  AffineTransform owner_to_world{};
  double radius{50.0};
  double total_length{};
  // Trim: only arc lengths in [along_low, along_high] exist; Progress runs across them.
  double along_low{}, along_high{};
  friend bool operator==(const EvaluatedPathFieldProgram&, const EvaluatedPathFieldProgram&) = default;
};

}  // namespace vecto::core
