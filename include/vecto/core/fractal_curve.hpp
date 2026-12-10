#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vecto::core {

enum class FractalCurveAlgorithm : std::uint8_t {
  hilbert, peano, gosper, moore, sierpinski_square, sierpinski_arrowhead,
  dragon, twin_dragon, terdragon, levy_c, koch, koch_snowflake, minkowski
};

struct FractalCurveDefinition final {
  std::string_view name;
  std::uint32_t max_order;
  bool closed;
};

// Each complete traversal fits in 65,536 segments before corner rounding.
// The authored order is independent of the algorithm; only evaluation caps it.
inline constexpr std::uint32_t kFractalCurveMaxOrder = 16;
inline constexpr std::size_t kFractalCurveMaxSegments = 65536;
inline constexpr std::array kFractalCurveDefinitions{
    FractalCurveDefinition{"Hilbert", 8, false},
    FractalCurveDefinition{"Peano", 5, false},
    FractalCurveDefinition{"Gosper", 5, false},
    FractalCurveDefinition{"Moore", 8, true},
    FractalCurveDefinition{"Sierpiński Square", 7, true},
    FractalCurveDefinition{"Sierpiński Arrowhead", 10, false},
    FractalCurveDefinition{"Dragon", 16, false},
    FractalCurveDefinition{"Twin Dragon", 15, true},
    FractalCurveDefinition{"Terdragon", 10, false},
    FractalCurveDefinition{"Lévy C", 16, false},
    FractalCurveDefinition{"Koch", 8, false},
    FractalCurveDefinition{"Koch Snowflake", 7, true},
    FractalCurveDefinition{"Minkowski", 5, false}};

inline constexpr bool valid_fractal_curve_algorithm(FractalCurveAlgorithm algorithm) noexcept {
  return static_cast<std::size_t>(algorithm) < kFractalCurveDefinitions.size();
}

}  // namespace vecto::core
