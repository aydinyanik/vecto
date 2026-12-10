#pragma once
// An Object Field layer evaluated per pixel on the GPU (docs/features/object-field.md
// section 7). Renderer-independent: each object's outline and its attribute as an affine
// function of the FX owner-local point; the renderer draws the outlines with the shared
// soft edge and composites them in stacking order. Only flat single-layer Topmost stacks
// use it; any other stack keeps the CPU parameter maps.
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <memory>
#include <vector>

namespace vecto::core {

enum class ObjectFieldScalar : std::uint8_t { constant, x, y, length, angle };

struct EvaluatedObjectFieldShape final {
  std::shared_ptr<const CanonicalPath> outline;  // FX owner-local units
  // The attribute's native vector at owner-local p: (a·x + c·y + tx, b·x + d·y + ty).
  AffineTransform value{0, 0, 0, 0, 0, 0};
  double constant{};  // native scalar of per-object scalar attributes
  friend bool operator==(const EvaluatedObjectFieldShape& a, const EvaluatedObjectFieldShape& b) {
    return a.value == b.value && a.constant == b.constant &&
        (a.outline == b.outline || (a.outline && b.outline && *a.outline == *b.outline));
  }
};

struct EvaluatedObjectFieldProgram final {
  std::vector<EvaluatedObjectFieldShape> shapes;  // stacking order, bottom first
  ObjectFieldScalar scalar{ObjectFieldScalar::constant};
  bool whole{};     // X/Y channels carry the whole vector; otherwise both carry the scalar
  bool coverage{};  // Coverage: the scalar is the soft weight itself
  double input_low{}, input_high{1};
  bool invert{};
  // Spread's soft edge in owner-local units (object_field_softness): the outline grows by
  // `grow` under a Gaussian of `spread_sigma`; Blur smooths the composite by `blur_sigma`.
  double grow{}, spread_sigma{}, blur_sigma{};
  friend bool operator==(const EvaluatedObjectFieldProgram&, const EvaluatedObjectFieldProgram&) = default;
};

// One FX parameter driven by the program.
struct EvaluatedObjectFieldParameter final {
  std::shared_ptr<const EvaluatedObjectFieldProgram> program;
  int channel{2};  // 0 X, 1 Y, 2 scalar
  bool value{};    // a Value layer; otherwise a Mask
  FieldBlendMode blend{FieldBlendMode::replace};
  double strength{1}, low{}, high{1};
  double base{}, neutral{}, minimum{}, maximum{};
  friend bool operator==(const EvaluatedObjectFieldParameter& a, const EvaluatedObjectFieldParameter& b) {
    return a.channel == b.channel && a.value == b.value && a.blend == b.blend && a.strength == b.strength &&
        a.low == b.low && a.high == b.high && a.base == b.base && a.neutral == b.neutral &&
        a.minimum == b.minimum && a.maximum == b.maximum &&
        (a.program == b.program || (a.program && b.program && *a.program == *b.program));
  }
};

}  // namespace vecto::core
