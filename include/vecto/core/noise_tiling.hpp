#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/pattern_intent.hpp"

#include <array>
#include <optional>

namespace vecto::core {

// How a Seamless noise repeats with the Pattern tile that contains it.
//
// The tile edges span whole noise cells: each axis gets
// max(1, round(edge * frequency / kScalarNoiseObjectUnit)) cycles, so the
// authored Scale snaps to the nearest whole count. Brick and Half-drop offsets
// round to whole cells too; the remainder becomes a shear of at most half a
// cell across the tile. Simplex needs an even row count on its row lattice.
// The axes a Seamless noise repeats on: both inside a Pattern, the repeating axes of
// a seamless artboard. Along an axis that does not repeat, the noise keeps its
// authored Scale and its cells do not wrap.
struct NoiseTileAxes final {
  bool horizontal{true};
  bool vertical{true};
  friend bool operator==(const NoiseTileAxes&, const NoiseTileAxes&) = default;
};

struct ScalarNoiseTiling final {
  // Linear map from Pattern-local units to the mapped noise domain. Sampling
  // then uses the unturned Scale X/Y, Frequency and Offset, as for unsnapped noise.
  AffineTransform pattern_to_domain{};
  // Period lattice of the first octave's integer cells, in Hermite form:
  // {Px, Py, Sx, Sy} spans (Px, Sy) and (Sx, Py) with Sx or Sy zero. Each
  // octave doubles every component. Along an axis that does not repeat, its
  // period is zero (Px or Py) and so are both shifts.
  std::array<int, 4> lattice{};
  NoiseTileAxes axes{};
  friend bool operator==(const ScalarNoiseTiling&, const ScalarNoiseTiling&) = default;
};

// Nullopt when the noise is not Seamless, the tile is degenerate or no axis repeats.
// A single repeating axis needs a rectangular basis (no Brick or Half-drop shift).
[[nodiscard]] std::optional<ScalarNoiseTiling> scalar_noise_tiling(
    const ScalarNoiseSettings& noise, const PatternLatticeBasis& basis, NoiseTileAxes axes = {}) noexcept;

}  // namespace vecto::core
