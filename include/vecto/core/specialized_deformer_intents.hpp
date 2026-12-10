#pragma once
#include "vecto/core/document_primitives.hpp"
#include <array>
#include <optional>

namespace vecto::core {
struct FitCurveIntent final {
  std::optional<Uuid> boundary;
  double strength{100.0};
  double preservation{50.0};
  double smoothing{0.5};
  double offset{}; // Boundary seam, in turns around the target's perimeter.
  bool auto_cage{true};
  friend bool operator==(const FitCurveIntent&, const FitCurveIntent&) = default;
};

struct MobiusIntent final {
  // Complex a, b, c, d for w=(az+b)/(cz+d); Point stores real/imaginary parts.
  std::array<Point, 4> coefficients{{{1.0, 0.0}, {}, {}, {1.0, 0.0}}};
  double strength{1.0};
  double pole_limit{0.05};
  friend bool operator==(const MobiusIntent&, const MobiusIntent&) = default;
};

struct JuliaIntent final {
  Point constant{-0.8, 0.156};
  double strength{0.35};
  double falloff{0.75};
  double scale{1.0};
  // Continuous smoothing/detail control; the evaluator's iteration cap is fixed.
  double detail{3.0};
  friend bool operator==(const JuliaIntent&, const JuliaIntent&) = default;
};

struct InflateIntent final {
  double strength{100.0};          // Output blend in percent; 0 is the original path.
  double amount{24.0};             // Local outward/inward drive, in modifier units.
  double area{1.0};                // Compliant pressure target relative to input area.
  double tension{0.5};             // Elastic skin coupling and roundness.
  friend bool operator==(const InflateIntent&, const InflateIntent&) = default;
};
} // namespace vecto::core
