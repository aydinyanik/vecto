#include "vecto/core/noise_tiling.hpp"

#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

// Keeps the eighth octave's doubled lattice inside 32-bit cell indices.
constexpr double kMaximumCycles = 1 << 20;

int whole_cycles(double edge, double frequency) noexcept {
  return static_cast<int>(std::clamp(std::round(edge * frequency / kScalarNoiseObjectUnit),
                                     1.0, kMaximumCycles));
}

int round_even(double value) noexcept {
  return static_cast<int>(2.0 * std::round(value * 0.5));
}

}  // namespace

std::optional<ScalarNoiseTiling> scalar_noise_tiling(
    const ScalarNoiseSettings& noise, const PatternLatticeBasis& basis, NoiseTileAxes axes) noexcept {
  if (!noise.seamless || !(noise.frequency > 0.0) || !std::isfinite(noise.frequency) ||
      (!axes.horizontal && !axes.vertical)) {
    return std::nullopt;
  }
  const Point a = basis.a;
  const Point b = basis.b;
  const double determinant = a.x * b.y - b.x * a.y;
  if (!(a.x > 0.0) || !(b.y > 0.0) || !(determinant > 0.0)) return std::nullopt;
  const bool both = axes.horizontal && axes.vertical;
  if (!both && (b.x != 0.0 || a.y != 0.0)) return std::nullopt;

  // The row lattice of seamless Simplex repeats only after an even number of rows.
  const bool rows_even = noise.family == ScalarNoiseFamily::simplex;
  // Scale X/Y stretch the cells along each axis; Rotation does not apply to a tiled noise.
  const double frequency_x = noise.frequency * 100.0 / noise.scale_x;
  const double frequency_y = noise.frequency * 100.0 / noise.scale_y;
  const int columns = whole_cycles(a.x, frequency_x);
  int rows = whole_cycles(b.y, frequency_y);
  if (rows_even) rows = std::max(2, round_even(rows));

  // Whole cells the Brick row shift (b.x) and the Half-drop column shift (a.y) span.
  const int row_shift = static_cast<int>(std::round(b.x * columns / a.x));
  int column_shift = static_cast<int>(std::round(a.y * rows / b.y));
  if (rows_even) column_shift = round_even(a.y * rows / b.y);

  // Lattice cells of the tile's edges a and b, Y flipped into the Y-up domain:
  // a -> (columns, -column_shift), b -> (row_shift, -rows). Solve M * [a b] = C.
  // An axis that does not repeat keeps the authored cell count across its edge.
  const double c00 = axes.horizontal ? double(columns) : a.x * frequency_x / kScalarNoiseObjectUnit;
  const double c01 = row_shift;
  const double c10 = -column_shift;
  const double c11 = axes.vertical ? -double(rows) : -b.y * frequency_y / kScalarNoiseObjectUnit;
  const double i00 = b.y / determinant, i01 = -b.x / determinant;
  const double i10 = -a.y / determinant, i11 = a.x / determinant;
  const double scale = 1.0 / noise.frequency;

  ScalarNoiseTiling tiling;
  // The sampler divides by Scale X/Y (scalar_noise_shape), so the map multiplies by it.
  const double stretch_x = noise.scale_x / 100.0, stretch_y = noise.scale_y / 100.0;
  tiling.pattern_to_domain.a = (c00 * i00 + c01 * i10) * scale * stretch_x;
  tiling.pattern_to_domain.c = (c00 * i01 + c01 * i11) * scale * stretch_x;
  tiling.pattern_to_domain.b = (c10 * i00 + c11 * i10) * scale * stretch_y;
  tiling.pattern_to_domain.d = (c10 * i01 + c11 * i11) * scale * stretch_y;
  // (columns, -column_shift) and (row_shift, -rows) span the same lattice as
  // (columns, -column_shift) and (-row_shift, rows).
  tiling.lattice = {axes.horizontal ? columns : 0, axes.vertical ? rows : 0, -row_shift, -column_shift};
  tiling.axes = axes;
  return tiling;
}

}  // namespace vecto::core
