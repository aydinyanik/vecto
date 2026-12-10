#pragma once

#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/evaluated_path_field.hpp"
#include "vecto/core/field_parameter_targets.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {
// One FX parameter's Field stack as a GPU layer program: split at its Repeat Iteration
// sources (FX Group Repeat, fx_repeat.hpp), or a whole ordinary stack with procedural
// sources. Noise, Linear, Radial, Ellipse, Rectangle and Path curve data sources are procedural
// operands, computed per output pixel in the shader; other spatial sources are rasterized once per
// frame as operands. Each pass supplies only its iteration values. Without procedural
// operands the program is evaluated per map texel and filtered like a CPU map; with them
// it is evaluated per output pixel, interpolating the raster operands. Memory and CPU
// work do not grow with the number of passes.
struct EvaluatedFieldPassProgram final {
  struct Layer final {
    FieldLayerKind kind{FieldLayerKind::source};
    FieldLayerMode mode{FieldLayerMode::mask};
    FieldBlendMode blend{FieldBlendMode::replace};
    std::int32_t parent{-1};     // index of the enclosing group layer, -1 at top level
    std::int32_t operand{-1};    // source: rasterized operand index
    std::int32_t procedural{-1}; // source: index in `procedurals`
    std::int32_t iteration{-1};  // source: Repeat Iteration source index
    std::int32_t lut{-1};        // remap: row in `luts`
    float strength{1}, low{}, high{1}, input_low{}, input_high{1};
    friend bool operator==(const Layer&, const Layer&) = default;
  };
  // A source the shader computes: local_field and remap_field_source per pixel.
  struct Procedural final {
    FieldKind kind{FieldKind::noise};  // noise, linear, radial, ellipse, rectangle or path
    Point size;                        // shapes: the Field's size
    ScalarNoiseSettings noise;         // its signed Remap may carry the Field's Invert and Remap
    AffineTransform owner_to_field;    // Noise: to its noise domain
    bool invert{};                     // then `lut`, unless the noise Remap carries both
    std::int32_t lut{-1};              // the Field Remap: row in `luts`
    // Path: its curve data; a source with a contribution of its own, absent past Radius.
    std::shared_ptr<const EvaluatedPathFieldProgram> path{};
    int path_channel{2};               // 0 X, 1 Y, 2 scalar
    // Parameters this source's own Field layers drive: each is a program of its own, read per
    // pixel where the source reads the parameter.
    struct Parameter final {
      FieldParameterSlot slot{};
      double base{};
      std::shared_ptr<const EvaluatedFieldPassProgram> program;
      friend bool operator==(const Parameter& a, const Parameter& b) {
        return a.slot == b.slot && a.base == b.base && (a.program == b.program || (a.program && b.program && *a.program == *b.program));
      }
    };
    std::vector<Parameter> parameters{};
    friend bool operator==(const Procedural& a, const Procedural& b) {
      return a.kind == b.kind && a.size == b.size && a.noise == b.noise && a.owner_to_field == b.owner_to_field &&
          a.invert == b.invert && a.lut == b.lut && a.path_channel == b.path_channel &&
          (a.path == b.path || (a.path && b.path && *a.path == *b.path)) && a.parameters == b.parameters;
    }
  };
  static constexpr std::uint32_t kLutSize = 1024;
  static constexpr std::uint32_t kMaximumOperands = 16;
  static constexpr std::uint32_t kMaximumIterationSources = 8;
  static constexpr std::uint32_t kMaximumLayers = 32;
  std::vector<Layer> layers;  // scope order: a group precedes its children
  Rect bounds;                // owner-local raster bounds, as an FX parameter map
  std::uint32_t width{}, height{};
  // Per operand: interleaved (scalar, weight) per texel; a negative weight marks an
  // absent sample (the source contributes nothing there).
  std::vector<std::shared_ptr<const std::vector<float>>> operands;
  std::vector<Procedural> procedurals;
  std::vector<float> luts;    // kLutSize samples per remap row over [0, 1]
  std::uint32_t passes{1}, iteration_sources{};
  std::vector<float> iterations;  // per pass, per iteration source: (scalar, weight)
  double base{}, neutral{}, minimum{}, maximum{};
  bool logarithmic{}, mask_only{};
  std::string structure;      // the shader shape: kinds, modes, blends and nesting
  std::uint64_t content{};    // hash of operands, LUTs and numbers (equality without pixel compares)
  friend bool operator==(const EvaluatedFieldPassProgram& a, const EvaluatedFieldPassProgram& b) {
    return a.content == b.content && a.structure == b.structure && a.width == b.width &&
        a.height == b.height && a.bounds == b.bounds && a.passes == b.passes && a.procedurals == b.procedurals;
  }
};
} // namespace vecto::core
